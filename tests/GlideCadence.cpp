#include "../src/Glide.h"
#include "../src/DrawSync.h"
#include <cassert>
#include <iostream>

using namespace daisho;

// У 40 FPS між кадрами гри проходить 3 або 4,45 ключа HKX. Пропуск
// оновлення та кадр із накладеною сторонньою позою — різні випадки.
enum class Mode { steady, uneven, blend, endBlend };

static rear::Features poseAt(const rear::Clip& clip, float pos, int upper) {
    const int i = std::min(int(pos),int(clip.keys.size())-2);
    auto key=[&](int j) {return upper>=0 ? glide::armPoses[upper][j] : clip.keys[j].pose;};
    const auto a=key(i), b=key(i+1);
    rear::Features p{};
    for (int j=0;j<9;++j)
        p.v[j]=std::lerp(a.v[j],b.v[j],pos-i);
    return p;
}

struct Counts {
    int runs{}, fallback{}, lost{}, stall{}, wrong{}, repeated{};
};

static void run(Counts& totals, Mode mode, int n, int offset, bool upper) {
    const auto& clip=glide::tracks[n].clip;
    const bool draw=!(n&1);
    const auto item=(n&2) ? Item::two : Item::one;
    const auto before=draw ? Pose::down : Pose::up;
    const auto after=draw ? Pose::up : Pose::down;
    const auto motion=draw ? Pose::drawing : Pose::lowering;
    const float end=float(clip.keys.size()-1);
    glide::Tracker tracker;
    DrawSync sync;
    sync.step(item,before,Attachment::unknown,{},0);
    bool fallback=false,lost=false,wrong=false;
    int changes=0;
    bool inHand=!draw;
    int step=0;
    constexpr int intervals[]={16,34,21,29,18,32,112,25,25};
    for (int t=offset;t<=int(end*1000/glide::keysPerSecond(n))+350;) {
        const float pos=std::min(end,t*glide::keysPerSecond(n)/1000.f);
        auto p=poseAt(clip,pos,upper?n:-1);
        if (mode==Mode::blend && pos>=clip.contact-17 && pos<clip.contact-5)
            p.v[2]+=18.f;
        if (mode==Mode::endBlend && pos>end-6)
            p=poseAt(clip,end-6,upper?n:-1);
        const auto pose=step==0 ? motion : after;
        auto frame=tracker.step(item,pose,n>=4,t,&p,upper?&p:nullptr);
        auto visible=sync.step(item,pose,draw ? Attachment::hand : Attachment::belt,{},t,false,frame.attachment);
        fallback |= sync.fallback;
        lost |= pos>15 && pos<end-10 && !frame.matched();
        if (inHand!=(visible.inHand==item)) ++changes;
        inHand=visible.inHand==item;
        wrong |= inHand!=(draw==(pos+.001f>=clip.contact));
        t+=mode==Mode::uneven ? intervals[step%9] : 25;
        ++step;
    }
    ++totals.runs;
    totals.fallback+=fallback;
    totals.lost+=lost;
    totals.stall+=tracker.busy(item);
    totals.wrong+=wrong;
    totals.repeated+=changes!=1;
}

static void sheatheRecovery() {
    // Коротке повернення kDrawn біля контакту, втрата пози в кадрі
    // мітки, застигла кисть після kSheathed і справжнє скасування.
    int runs=0;
    for(int n : {1,3,5,7}) for (bool upper : {false,true})
    for (int dt : {16,25,34,50}) for(int mode=0;mode<5;++mode) {
        const auto& clip=glide::tracks[n].clip;
        const auto item=(n&2) ? Item::two : Item::one;
        glide::Tracker tracker;
        DrawSync sync;
        sync.step(item,Pose::up,Attachment::hand,{},0);
        const int first=(clip.contact*1000+glide::keysPerSecond(n)*dt-1)/(glide::keysPerSecond(n)*dt);
        bool wasHand=true;
        int changed=0;
        for(int step=0;step<=first+1000/dt;++step) {
            const auto ms=step*dt;
            const int delta=step-first;
            const float index=std::min(float(clip.keys.size()-1),ms*glide::keysPerMs(n));
            auto pose=delta<0 ? Pose::lowering : Pose::down;
            if (mode==0 && delta<0 && delta*dt>=-100) pose=Pose::up;
            if (mode==3 && delta>=-1) pose=Pose::up;
            if (mode==4 && delta>=0 && delta*dt<=75) pose=Pose::up;
            auto p=poseAt(clip,mode==2 ? std::min(index,clip.contact-4.f) : index,upper?n:-1);
            if (mode==1 && delta==0) p.v[0]+=500;
            const bool marker=(mode==1 || mode==4) && delta==0;
            if (mode==0 && delta==0) assert(tracker.returning(item));
            const auto frame=tracker.step(item,pose,n>=4,ms,&p,upper?&p:nullptr,marker);
            const auto model=sync.step(item,pose,Attachment::hand,{},ms,false,frame.attachment);
            const bool hand=model.inHand==item;
            if (hand!=wasHand) ++changed;
            wasHand=hand;
            if (mode==3 || delta<0) assert(hand);
            else if (mode!=2 || delta*dt>=175) assert(!hand);
        }
        assert(!tracker.busy(item) && changed==(mode==3 ? 0 : 1));
        ++runs;
    }
    std::cout<<"Glide sheathe recovery: "<<runs<<" replays OK\n";
}

// На старті та під час переривання руху сусідній кліп інколи показує
// позу, ідентичну кінцю нашого кліпу. Вимірюємо саме видиму модель.
static int interruptedClips() {
    int runs=0,bad=0,repeated=0;
    for(int n=0;n<8;++n) for(bool upper:{false,true})
    for(int dt:{16,21,25,32}) for(int mode=0;mode<9;++mode) {
        const auto& clip=glide::tracks[n].clip;
        const auto item=(n&2) ? Item::two : Item::one;
        const bool draw=!(n&1);
        const auto motion=draw ? Pose::drawing : Pose::lowering;
        const auto after=draw ? Pose::up : Pose::down;
        const auto target=draw ? Attachment::hand : Attachment::belt;
        const float end=float(clip.keys.size()-1);
        const float contact=float(clip.contact);
        glide::Tracker tracker;
        DrawSync sync;
        sync.step(item,draw?Pose::down:Pose::up,Attachment::unknown,{},0);
        bool wasHand=!draw,wrong=false;
        int changes=0;
        for(int i=0; ;++i) {
            const int ms=i*dt;
            const float key=std::min(end,ms*glide::keysPerMs(n));
            const bool firstContact=key+.001f>=contact && key-dt*glide::keysPerMs(n)+.001f<contact;
            auto p=poseAt(clip,key,upper?n:-1);
            if ((mode==0 && i==1) || (mode==1 && i==0) || (mode==2 && ms>=64 && ms<=100))
                p=poseAt(clip,end-1,upper?n:-1);
            if ((mode==3 && key>=contact-48 && key<contact-18) ||
                ((mode==4 || mode==8) && key>=contact-30 && key<contact+6) ||
                (mode==5 && ms<120)) p.v[0]+=500;
            if (mode==6 && key>=contact+7 && key<contact+15)
                p=poseAt(clip,3,upper?n:-1);
            if (mode==7 && ms<120) {
                if (ms<64) p.v[0]+=500;
                else p=poseAt(clip,contact,upper?n:-1);
            }
            const bool marker=mode!=2 && firstContact;
            const auto pose=mode==8 && i>0 ? after : key<contact+5 ? motion : after;
            const auto f=tracker.step(item,pose,n>=4,ms,&p,upper?&p:nullptr,marker);
            const auto v=sync.step(item,pose,target,{},ms,marker&&draw,f.attachment);
            const bool hand=v.inHand==item;
            changes+=hand!=wasHand;
            wasHand=hand;
            wrong |= hand!=(draw==(key+.001f>=contact));
            wrong |= f.matched() && (f.index>key+8 || (key>contact+5 && f.index<contact));
            if (key>=end) break;
        }
        bad+=wrong;
        repeated+=changes!=1;
        ++runs;
    }
    std::cout<<"Glide interrupted: "<<runs<<" wrong="<<bad<<" transfers!=1 "<<repeated<<'\n';
    return bad+repeated;
}

static int reversals() {
    int runs=0,bad=0;
    for(int n=0;n<8;++n) for(bool upper:{false,true})
    for(int dt:{16,21,25,32}) for (int mode=0;mode<3;++mode) {
        const auto item=(n&2) ? Item::two : Item::one;
        const bool draw=!(n&1);
        const auto motion=draw ? Pose::drawing : Pose::lowering;
        const auto from=draw ? Pose::down : Pose::up;
        const auto initial=draw ? Attachment::belt : Attachment::hand;
        const auto& clip=glide::tracks[n].clip;
        glide::Tracker tracker;
        DrawSync sync;
        sync.step(item,from,initial,{},0);
        bool wrong=false;
        auto feed=[&](int ms,Pose pose,rear::Features p,bool expect) {
            auto frame=tracker.step(item,pose,n>=4,ms,&p,upper?&p:nullptr);
            const auto visible=sync.step(item,pose,initial,{},ms,false,frame.attachment);
            wrong|=(visible.inHand==item)!=expect;
        };
        if (mode==2) {
            // Після тривалої паузи зовнішня сцена завершується без зміни
            // стану гри. Нова послідовність починається з першої пози.
            for(int t:{0,6013,80000}) feed(t,motion,{{500}},!draw);
            for(int t=0;t<1900;t+=dt) {
                const float k=std::min(float(clip.keys.size()-1),t*glide::keysPerMs(n));
                feed(80001+t,motion,poseAt(clip,k,upper?n:-1),draw==(k+.001f>=clip.contact));
            }
        } else {
            for(int t=0;t<415;t+=dt)
                feed(t,motion,poseAt(clip,t*glide::keysPerMs(n),upper?n:-1),!draw);
            if (mode==0) {
                // До передачі зворотний рух не має починатися з іншого кріплення.
                for(int t=0;t<425;t+=dt)
                    feed(425+t,draw?Pose::lowering:Pose::drawing,
                         poseAt(glide::tracks[n^1].clip,t*glide::keysPerMs(n^1),upper?(n^1):-1),!draw);
            } else {
                // Після сталого просування не можна перемотати піхви назад
                // одним виміром застарілої пози навіть після тривалої паузи.
                auto stale=poseAt(clip,1,upper?n:-1);
                auto f=tracker.step(item,motion,n>=4,620,&stale,upper?&stale:nullptr);
                wrong|=f.matched() && f.index<30;
            }
        }
        bad+=wrong;
        ++runs;
    }
    std::cout<<"Glide reversals and resume: "<<runs<<" wrong="<<bad<<'\n';
    return bad;
}

static void switchTiming() {
    int runs=0, normalMin=10000, normalMax=0, stalledMax=0;
    for(int n:{1,3,5,7}) for(int dt:{16,21,25,32,50}) for(int mode=0;mode<4;++mode) {
        const auto& clip=glide::tracks[n].clip;
        const Item item=n&2 ? Item::two : Item::one;
        glide::Tracker tracker;
        DrawSync sync;
        sync.step(item,Pose::up,Attachment::hand,{},0);
        int transfer=-1, released=-1,changes=0;
        bool held=true;
        for (int t=0;t<3250;t+=dt) {
            const float key=std::min(mode==1 ? clip.contact+4.f : float(clip.keys.size()-1),
                                     t*glide::keysPerMs(n));
            const bool cancelled=mode==2;
            const bool down=!cancelled && key>=clip.contact+(mode==3?52:1);
            const auto pose=down ? Pose::down : cancelled && t>2850 ? Pose::up : Pose::lowering;
            const auto native=down ? Attachment::belt : Attachment::hand;
            const bool marker=!cancelled && key>=clip.contact && key-dt*glide::keysPerMs(n)<clip.contact;
            if (down && !tracker.blocks(item,pose) && released<0) released=t;
            auto p=poseAt(clip,key,n);
            auto frame=tracker.step(item,pose,n>=4,t,&p,&p,marker,native);
            auto v=sync.step(item,pose,native,{},t,false,frame.attachment);
            const bool hand=v.inHand==item;
            if (hand!=held) ++changes;
            held=hand;
            if (transfer<0 && !hand) transfer=t;
            if (cancelled) assert(hand);
        }
        if (mode==2) assert(changes==0 && transfer<0 && released<0);
        else {
            assert(transfer>=0 && changes==1 && released>=transfer);
            const int delay=released-transfer;
            if(mode==0) {
                // Затримка до звільнення лівої руки задається ключами, не мілісекундами.
                const float release=glide::releaseKeys/glide::keysPerMs(n);
                assert(delay>=release-dt && delay<=release+2*dt);
                normalMin=std::min(normalMin,delay);
                normalMax=std::max(normalMax,delay);
            }
            if(mode==1) { assert(delay<=350); stalledMax=std::max(stalledMax,delay); }
            if(mode==3) assert(delay>=52/glide::keysPerMs(n)-dt);
        }
        ++runs;
    }
    std::cout<<"Hip seat to unlock: "<<runs<<" cases, early down "<<normalMin<<".."<<normalMax
             <<" ms, frozen tail max "<<stalledMax<<" ms, no false transfer on cancelled sheathe\n";
}

int main() {
    switchTiming();
    sheatheRecovery();
    // Рання чужа мітка, пауза в реальній позі, короткий провал поблизу
    // контакту. Сам прогноз не має достроково переносити модель.
    for (int n=0;n<8;++n) {
        const auto& clip=glide::tracks[n].clip;
        const auto item=(n&2) ? Item::two : Item::one;
        const auto motion=(n&1) ? Pose::lowering : Pose::drawing;
        const auto from=(n&1) ? Attachment::hand : Attachment::belt;
        glide::Tracker tracker;
        auto feed=[&](int tick,int ms,bool marker=false) {
            return tracker.step(item,motion,n>=4,ms,&clip.keys[tick].pose,&glide::armPoses[n][tick],marker);
        };
        feed(2,0);
        assert(feed(5,50,true).attachment==from);
        tracker={};
        for(int t=-10;t<0;++t) assert(feed(clip.contact+t,(t+10)*17).attachment==from);
        rear::Features miss{{500,0,0,0,0,0,0,0,0}};
        for(int ms : {180,205,230,255,280}) {
            const auto p=tracker.step(item,motion,n>=4,ms,&miss,&miss);
            assert(p.bridged && p.attachment==from && p.index<clip.contact);
        }
        assert(feed(clip.contact,300,true).attachment!=from);
        tracker={};
        for(int ms=0;ms<=1400;ms+=25)
            assert(feed(clip.contact-4,ms).attachment==from);
        assert(feed(clip.contact,1425,true).attachment!=from);
    }
    int errors=interruptedClips()+reversals();
    for (bool upper : {false,true})
    for (auto mode : {Mode::steady,Mode::uneven,Mode::blend,Mode::endBlend}) {
        Counts c;
        for (int n=0;n<8;++n)
            for (int offset=0;offset<25;++offset) run(c,mode,n,offset,upper);
        const char* labels[]={"40 fps","uneven (16..112 ms)","100 ms blend","end pose held"};
        std::cout<<(upper?"chest ":"pelvis ")<<labels[int(mode)]<<" runs="<<c.runs<<" fallback="<<c.fallback<<" lost="<<c.lost
                 <<" stalled="<<c.stall<<" wrong="<<c.wrong<<" transfers!=1 "<<c.repeated<<'\n';
        errors+=c.fallback+c.lost+c.stall+c.wrong+c.repeated;
    }
    return errors ? 1 : 0;
}
