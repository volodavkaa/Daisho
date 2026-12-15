#include "../src/BackCatch.h"
#include "../src/DrawSync.h"
#include <cassert>
#include <iostream>
#include <fstream>
#include <vector>

using namespace daisho;
using rear::Features;
struct Stats {
    int runs{}, wrong{}, missing{}, backs{}, stalls{}, doubles{}, errors{};
    float worst{}, late{};
    void print(const char* name) const {
        std::cout<<name<<" runs="<<runs<<" wrong="<<wrong<<" missing="<<missing
                 <<" backwards="<<backs<<" stalls="<<stalls<<" duplicate="<<doubles
                 <<" worst="<<worst<<" late="<<late<<" errors="<<errors<<'\n'<<std::flush;
    }
};

Features at(std::span<const Features> poses, float k) {
    const int j=std::min(int(k),int(poses.size())-2);
    Features p{};
    for(int i=0;i<9;++i) p.v[i]=std::lerp(poses[j].v[i],poses[j+1].v[i],k-j);
    return p;
}

void check(int n, std::span<const Features> poses, int fps, int offset, int mode, Stats& stats) {
    const auto item=n%2 ? Item::two : Item::one;
    auto& path=r2::paths[n];
    glide::Tracker tracker;
    DrawSync sync;
    sync.step(item,Pose::down,Attachment::belt,{},0);
    bool held=false, event=false;
    int changes=0;
    float prev=-1;
    constexpr int gaps[]{16,34,21,29,18,32,112,25,25};
    const int end=int(poses.size())-1;
    for (int i=0,t=offset;t<end*10+810;++i,t=fps ? offset+int(std::round(1000.*i/fps)) : t+gaps[i%9]) {
        const float k=std::min(float(end),t*.1f);
        auto p=at(poses,k);
        const bool marker=k>=r2::lift && !event && mode!=1;
        event|=marker;
        if (mode==2 && ((k>79 && k<86) || (k>125 && k<130))) p.v[0]+=45;
        const auto pose=(k<55 || (mode==3 && k<end-8)) ? Pose::drawing : Pose::up;
        auto f=tracker.step(item,pose,n>=2,t,&p,&p,marker,Attachment::hand,r2::set);
        const auto v=sync.step(item,pose,Attachment::hand,{},t,marker,f.attachment);
        if (held!=(v.inHand==item)) ++changes;
        held=v.inHand==item;
        if ((k>=55 && !held) || (k<=42 && held)) ++stats.wrong;
        if (k>54 && k<path.caught+34) {
            if (!f.matched()) ++stats.missing;
            if (f.index+.05f<prev) ++stats.backs;
            if (f.matched()) {
                stats.worst=std::max(stats.worst,std::abs(f.index-k));
                if (k>=path.caught-16 && k<=path.caught+20)
                    stats.late=std::max(stats.late,std::abs(f.index-k));
                if (std::abs(f.index-k)>6) ++stats.errors;
                prev=f.index;
            }
        }
    }
    stats.doubles+=changes!=1;
    stats.stalls+=tracker.blocks(item,Pose::up);
    ++stats.runs;
}

void interruption(int n) {
    const auto& path=r2::paths[n];
    const auto item=n%2 ? Item::two : Item::one;
    for(int k:{25,92,139,164}) {
        glide::Tracker tracker;
        auto step=[&](int t,int key,Pose state) {
            const auto& p=path.poses[key];
            return tracker.step(item,state,n>=2,t,&p,&p,key==49,Attachment::hand,r2::set);
        };
        for(int j=0;j<=k;++j) step(10*j,j,Pose::drawing);
        assert(tracker.blocks(item,Pose::drawing));
        auto held=step(10*k+75,k,Pose::up);
        assert(held.matched() && std::abs(held.index-k)<.01f);
        assert(tracker.blocks(item,Pose::up));
        // Скасування до та після початкової події й подальше вкладання.
        auto stop=step(10*k+100,k,Pose::lowering);
        assert(!stop.matched() && !tracker.blocks(item,Pose::lowering));
        assert(!step(10*k+125,0,Pose::down).matched());
        assert(!tracker.tracking());
        assert(!step(10*k+150,0,Pose::up).matched());
    }
}

void handoff(int n) {
    const auto& path=r2::paths[n];
    const int end=int(path.rail.size())-1;
    const float delta[]={3,-5,4};
    for (int i=0;i<=end;++i) {
        glide::SupportPose live{};
        auto& w=path.weapon[i];
        w.matrix(live.chest);
        for (int j=0;j<3;++j) live.palm[j]=w.position[j]+delta[j];
        const auto p=r2::place(path,float(i),live);
        assert(p.active==(i>=r2::lift && i<end));
        if (!p.active) continue;
        if (i<=path.caught-14) assert(!p.correction.moved());
        if (i>=path.caught) for (int j=0;j<3;++j) assert(std::abs(delta[j]-p.correction.position[j])<.001f);
    }
    assert(!r2::place(path,std::nanf(""),{}).active);
    assert(!r2::place(path,-1,{}).active);
}

int main(int argc,char** argv) {
    Stats normal{}, loss{}, walks[3]{};
    for(int n=0;n<4;++n) {
        handoff(n);
        interruption(n);
        for(int fps:{0,25,30,40,60,90,120})
            for(int offset=0;offset<(fps?1000/fps:25);offset+=3)
                for(int mode=0;mode<4;++mode)
                    check(n,r2::paths[n].poses,fps,offset,mode,mode==2?loss:normal);
    }
    normal.print("Catch");loss.print("Outliers");
    Stats mixed{};
    if(argc>1) {
        std::vector<Features> bank[4][2][3];
        std::ifstream in(argv[1]);
        int n,mode,weight,index,series=0;
        std::vector<Features> poses;
        while(in>>n>>mode>>weight>>index) {
            assert(n>=0 && n<4 && mode>=0 && mode<=1 && (weight==0 || weight==5 || weight==10));
            assert(index==poses.size());
            Features p{};
            for (float& x:p.v) in>>x;
            assert(in);
            poses.push_back(p);
            if(poses.size()==r2::paths[n].poses.size()) {
                for (int fps:{30,40,60}) for (int offset:{0,6,13})
                    check(n,poses,fps,offset,0,walks[weight/5]);
                bank[n][mode][weight/5]=poses;
                poses.clear();
                ++series;
            }
        }
        assert(in.eof() && poses.empty() && series==24);
        walks[0].print("Walk0");walks[1].print("Walk5");walks[2].print("Walk10");
        // Одночасна зміна напряму та внеску ходьби в різних точках переходу.
        for (int id=0;id<4;++id) for (int start:{5,41,58,87,119,142,161}) {
            auto sample=bank[id][0][0];
            for (int k=start;k<int(sample.size());++k) {
                const float w=std::min(1.f,(k-start)*.2f);
                auto p=bank[id][int(k>=start+30)][k>=start+60?1:2][k];
                for(int j=0;j<9;++j) sample[k].v[j]=std::lerp(sample[k].v[j],p.v[j],w);
            }
            for(int fps:{0,30,40,60}) for(int offset:{0,6,13}) for(int op:{0,1})
                check(id,sample,fps,offset,op,mixed);
        }
        mixed.print("Change");
    }
    assert(normal.late<.01f && loss.late<.1f && mixed.late<3.f);
    for(auto& s:{normal,loss,walks[0],walks[1],walks[2],mixed})
        assert(!(s.wrong || s.missing || s.stalls || s.doubles || s.backs || s.errors));
}
