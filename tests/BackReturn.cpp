#include "../src/BackCatch.h"
#include "../src/DrawSync.h"
#include "../src/Session.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <vector>

using namespace daisho;
using rear::Features;

struct Stats {
    int runs{}, wrong{}, missing{}, backwards{}, stuck{}, duplicate{}, early{}, errors{};
    float peak{}, flight{};
    void print(const char* name) const {
        std::cout<<name<<" runs="<<runs<<" wrong="<<wrong<<" missing="<<missing<<" backwards="<<backwards
            <<" stuck="<<stuck<<" duplicate="<<duplicate<<" early="<<early<<" errors="<<errors
            <<" peak="<<peak<<" flight="<<flight<<std::endl;
    }
};

Features at(std::span<const Features> poses, float k) {
    const int i=std::min(int(k),int(poses.size())-2);
    Features p{};
    for (int j=0;j<9;++j) p.v[j]=std::lerp(poses[i].v[j],poses[i+1].v[j],k-i);
    return p;
}

// Варіанти стану гри, втрати події і вимірів. Для другої моделі
// час кроку таблиці становить половину часу між двома ключами HKX.
void run(int n, std::span<const Features> seq, int fps, int offset, int mode, Stats& s) {
    const auto item=n%2 ? Item::two : Item::one;
    const auto& path=r2::returns[n];
    const auto rate=r2::frequency(2*n+1);
    const auto stride=seq.size()==145 ? 2.f : 1.f;
    const int seat=path.seat();
    glide::Tracker tracker;
    DrawSync sync;
    sync.step(item,Pose::up,Attachment::hand,{},0);
    bool held=true,event=false;
    int transfers=0;
    float prev=-1;
    constexpr int gaps[]={16,34,21,29,18,32,112,25,25};
    const auto end=int(path.poses.size()-1);
    for(int i=0,t=offset;t<(seq.size()-1)*stride*1000.f/rate+820;
        ++i,t=fps ? offset+int(std::round(1000.*i/fps)) : t+gaps[i%9]) {
        const auto key=rate*.001f*t;
        const auto k=std::min(float(end),key);
        auto p=at(seq,std::min(float(seq.size()-1),key/stride));
        if (mode==2 && ((k>79 && k<86) || (k>125 && k<130))) p.v[0]+=45;
        const auto marker=mode!=1 && !event && k>=seat;
        event|=marker;
        const auto pose=k<(mode==3 ? seat-22 : mode==4 ? end-3 : seat+3) ? Pose::lowering : Pose::down;
        const auto native=k>=seat ? Attachment::belt : Attachment::hand;
        auto f=tracker.step(item,pose,n>=2,t,&p,&p,marker,native,r2::set);
        auto vis=sync.step(item,pose,native,{},t,false,f.attachment);
        if ((vis.inHand==item)!=held) ++transfers;
        held=vis.inHand==item;
        if ((k>=seat+6 && held) || (k<seat-6 && !held)) ++s.wrong;
        if (pose==Pose::down && k<seat+7 && !tracker.blocks(item,pose)) ++s.early;
        if (k>28 && k<seat-4) {
            if (!f.matched()) {++s.missing;continue;}
            if (f.index+.05f<prev) ++s.backwards;
            const auto delta=std::abs(f.index-k);
            s.peak=std::max(delta,s.peak);
            if (k>=path.air-12 && k<=path.air+30) s.flight=std::max(s.flight,delta);
            if (delta>6.f) ++s.errors;
            prev=f.index;
        }
    }
    s.stuck+=tracker.blocks(item,Pose::down);
    s.duplicate+=transfers!=1;
    ++s.runs;
}

void seam(int n) {
    const auto& p=r2::returns[n];
    glide::SupportPose live{};
    for (int k=0;k<int(p.poses.size());++k) {
        const auto& ref=p.weapon[std::min(k,int(p.weapon.size()-1))];
        ref.matrix(live.chest);
        for (int j=0;j<3;++j) live.palm[j]=ref.position[j]+3.f;
        const auto x=r2::place(p,float(k),live);
        assert(x.active);
        if (k<=p.air) for (float v:x.correction.position) assert(std::abs(v-3.f)<.001f);
        if (k>=p.weapon.size()-1) assert(!x.correction.moved());
        if (k>=p.seat()) assert(!x.slide.moved());
        if (!k) for(int j=0;j<3;++j) assert(std::abs(x.slide.position[j]-ref.position[j])<.001f);
    }
    assert(!r2::place(p,-1.f,live).active && !r2::place(p,std::nanf(""),live).active);
    const auto item=n%2?Item::two:Item::one;
    for(int key:{35,93,145,p.seat()+2}) {
        glide::Tracker tracker;
        const auto& a=p.poses;
        for(int i=0;i<=key;++i)
            tracker.step(item,Pose::lowering,n>=2,i*7,&a[i],&a[i],i==p.seat(),Attachment::hand,r2::set);
        auto step=[&](int dt,Pose pose) {
            return tracker.step(item,pose,n>=2,key*7+dt,&a[key],&a[key],false,Attachment::hand,r2::set);
        };
        auto hold=step(35,Pose::up);
        assert(hold.matched() && hold.bridged);
        assert(!step(185,Pose::up).matched() && !tracker.tracking());
    }
}

struct Weapon {
    unsigned id;
    unsigned GetFormID() const { return id; }
    bool IsOneHandedSword() const { return id==1; }
    bool IsTwoHandedSword() const { return id==2; }
};

struct Switch {
    Weapon one{1},two{2};
    Session<Weapon> session;
    glide::Tracker tracker;
    DrawSync sync;
    Features poseData{};
    bool marker{}, female{};
    Attachment attached=Attachment::hand;
    void clear() {tracker={};sync={};}
    void failed(const Session<Weapon>::Pair&,std::int64_t) {assert(false);}
    bool waitingForGrip(Item item,Pose pose) const {
        return sync.waitingForGrip(item,pose) || tracker.blocks(item,pose);
    }
    Shown show(const Session<Weapon>::Pair&,Item item,Pose pose,std::int64_t ms,bool) {
        const auto f=tracker.step(item,pose,female,ms,&poseData,&poseData,marker,attached,r2::set);
        sync.step(item,pose,attached,{},ms,false,f.attachment);
        return Shown::ok;
    }
    void replay(int n,int dt,bool missed) {
        female=n>=2;
        assert(session.catalog.add(Patch{"ab",{},{},"",5},&one,&two));
        unsigned id=n%2+1;
        int ms=0;
        auto tick=[&](Pose pose,bool g=true) {
            Frame f{id,0,pose,ms,g};
            f.returningToBelt=tracker.returning(session.control.previous);
            auto a=session.step(f,*this,[](Weapon*){return true;});
            assert(!session.queued());
            ms+=dt;
            return a;
        };
        assert(tick(Pose::up,false)==Action::none);
        assert(tick(Pose::up)==Action::lower);
        auto& p=r2::returns[n];
        int begin=ms;
        bool sent=false;
        for (;;) {
            const float k=(ms-begin)*r2::frequency(2*n+1)/1000.f;
            assert(k<260);
            poseData=at(p.poses,std::min(k,float(p.poses.size()-1)));
            marker=!missed && k>=p.seat() && !sent;
            sent|=marker;
            attached=k>=p.seat()?Attachment::belt:Attachment::hand;
            const auto a=tick(k>=p.seat()-5 ? Pose::down : Pose::lowering);
            if(a==Action::equip) {
                assert(k>=p.seat()+10 && sync.onBelt(n%2?Item::two:Item::one));
                break;
            }
            assert(a==Action::none);
        }
        marker=false;
        id=3-id;
        assert(tick(Pose::down)==Action::none);
        int attempts=0;
        while(tick(Pose::down)!=Action::draw) assert(++attempts<8);
        auto& q=r2::paths[n^1];
        begin=ms;sent=false;
        int ready=0;
        for(;ms-begin<=int(q.poses.size())*10+32;) {
            const float k=(ms-begin)*.1f;
            marker=!missed && k>=r2::lift && !sent;
            sent|=marker;
            attached=k>=r2::lift?Attachment::hand:Attachment::belt;
            poseData=at(q.poses,std::min(k,float(q.poses.size()-1)));
            const auto a=tick(k<55?Pose::drawing:Pose::up,k<q.poses.size()-5);
            assert(a==Action::none || a==Action::ready);
            ready+=a==Action::ready;
        }
        assert(ready==1 && !sync.onBelt(session.control.selected));
        // Ідентичні останні пози Catch не розрізняються за кистю.
        // Дозволяємо наявне підтвердження спокою трекера (175 мс).
        const auto tail=ms;
        while(waitingForGrip(session.control.selected,Pose::up)) {
            assert(ms-tail<225);
            assert(tick(Pose::up,false)==Action::none);
        }
        assert(tick(Pose::up,false)==Action::none);
        assert(tick(Pose::up)==Action::lower);
    }
};

int main(int argc,char** argv) {
    Stats normal{},loss{},walks[3]{},mixed{};
    for(int n=0;n<4;++n) {
        seam(n);
        for(int dt:{8,16,25,33,40,50}) for(bool missed:{false,true}) Switch{}.replay(n,dt,missed);
        for(int fps:{0,25,30,40,60,90,120})
            for(int offset=0;offset<(fps?1000/fps:25);offset+=3)
                for(int mode=0;mode<5;++mode)
                    run(n,r2::returns[n].poses,fps,offset,mode,mode==2?loss:normal);
    }
    std::cout<<"R2 G: 48 switches with spam, both directions and marker loss OK"<<std::endl;
    normal.print("Pauldron");loss.print("Outliers");
    if(argc>1) {
        std::vector<Features> bank[4][2][3];
        std::ifstream in(argv[1]);
        int n,mode,weight,index,series=0;
        while(in>>n>>mode>>weight>>index) {
            assert(n>=0 && n<4 && mode>=0 && mode<=1 && (weight==0 || weight==5 || weight==10));
            auto& vec=bank[n][mode][weight/5];
            assert(index==vec.size());
            Features p{};
            for(float& x:p.v) in>>x;
            assert(in);
            vec.push_back(p);
            if(vec.size()==(n%2?145:234)) {
                for(int fps:{30,40,60}) for(int offset:{0,6,13}) for(int m:{0,1})
                    run(n,vec,fps,offset,m,walks[weight/5]);
                ++series;
            }
        }
        assert(in.eof() && series==24);
        walks[0].print("HKX");walks[1].print("Walk5");walks[2].print("Walk10");
        for(int id=0;id<4;++id) for(int start:{5,34,63,76,106,134,162,180}) {
            auto sample=bank[id][0][0];
            for(int i=0;i<int(sample.size());++i) {
                const int k=i*(id%2?2:1);
                if(k<start) continue;
                const auto& q=bank[id][int(k>=start+30)][k>=start+60?1:2][i];
                for(int j=0;j<9;++j)
                    sample[i].v[j]=std::lerp(sample[i].v[j],q.v[j],std::min(1.f,(k-start)*.2f));
            }
            for(int fps:{0,30,40,60}) for(int off:{0,6,13}) for(int op:{0,1})
                run(id,sample,fps,off,op,mixed);
        }
        mixed.print("Change");
    }
    for(auto& s:{normal,loss,walks[0],walks[1],walks[2],mixed})
        assert(!(s.wrong || s.missing || s.backwards || s.stuck || s.duplicate || s.early || s.errors));
}
