#include "../src/MotionLog.h"
#include <cassert>
#include <iostream>

using namespace daisho;

int main() {
    for (auto style:{CarryStyle::hip,CarryStyle::back,CarryStyle::rearBelt})
    for (auto item:{Item::one,Item::two}) for (bool draw:{false,true})
    for (bool automatic:{false,true}) for (bool ok:{false,true}) {
        MotionLog log;
        MovementSample m{};
        auto tick=[&](int ms,Pose pose,bool event=false){
            return log.observe(item,pose,ms+200,m,style,false,automatic,draw && event,!draw && event);
        };
        const Pose from=draw ? Pose::down : Pose::up;
        const Pose end=draw ? Pose::up : Pose::down;
        const Pose active=draw ? Pose::drawing : Pose::lowering;
        assert(!tick(-20,from));
        m.sneaking=true;
        assert(!tick(0,active));
        m.sneaking=false;
        m.moving=true;
        assert(!tick(125,active));
        m.sprinting=true;
        assert(!tick(150,active));
        assert(!tick(170,active));
        m.sprinting=false;
        m.backwards=true;
        assert(!tick(225,active,ok));
        m.sneaking=true;
        assert(!tick(300,active,ok));
        m.sneaking=false;
        const auto line=tick(ok ? 975 : 3045,ok ? end : from);
        assert(line && line->starts_with(style==CarryStyle::hip ? "Hip Glide" :
               style==CarryStyle::back ? (draw ? "R2 Catch" : "R2 Pauldron") : "W3 Glide"));
        assert(line->contains(item==Item::one ? "1H " : "2H "));
        assert(line->contains(draw ? " draw " : " sheathe "));
        assert(line->contains(automatic ? "switch=true" : "switch=false"));
        assert(line->contains("firstMoveMs=125 firstBackMs=225"));
        assert(line->contains(ok ? "ms=975 eventMs=225 result=confirmed" :
                                   "ms=3045 eventMs=-1 result=interrupted"));
        assert(line->contains("sneakStart=true sneakEnd=false sneakChanges=3 sneakAtMs=-125,+300,-"));
        assert(line->contains("sprintStart=false sprintEnd=false sprintChanges=2 sprintAtMs=+150,-225"));
        assert(!tick(3200,from));
        assert(!tick(3300,active));
        auto next=tick(3500,end,true);
        assert(next && next->contains("eventMs=200") && next->contains("sneakChanges=0 sneakAtMs=- "));
    }
    MotionLog trace;
    const MovementSample running{true,false,false,true};
    const MovementSample low{true,true,true,false};
    const auto at=[&](Item item,Pose p,int ms,const MovementSample& m) {
        return trace.observe(item,p,ms,m,CarryStyle::hip,true,false,false,false);
    };
    assert(!at(Item::one,Pose::lowering,0,running));
    assert(!at(Item::two,Pose::drawing,100,low));
    auto line=at(Item::two,Pose::lowering,200,low);
    assert(line && line->starts_with("Hip Flow 2H draw backwards=true ms=100"));
    assert(line->contains("sprintStart=false sprintEnd=false sprintChanges=0"));
    assert(line->contains("sneakStart=true sneakEnd=true sneakChanges=0"));
    assert(at(Item::two,Pose::down,275,low)->contains("sheathe backwards=true ms=75"));
    assert(!at(Item::one,Pose::drawing,500,running));
    trace={};
    assert(!at(Item::one,Pose::up,750,low));

    PostureLog wholeSwitch;
    wholeSwitch.observe(running,0);
    wholeSwitch.observe({},600);
    wholeSwitch.observe(low,1250);
    wholeSwitch.observe({},1650);
    const auto summary=wholeSwitch.summary();
    assert(summary.contains("sprintStart=true sprintEnd=false sprintChanges=1 sprintAtMs=-600"));
    assert(summary.contains("sneakStart=false sneakEnd=false sneakChanges=2 sneakAtMs=+1250,-1650"));
    PostureLog spam;
    for (int i=0;i<20;++i) spam.observe(i%2 ? low : running,25*i);
    assert(spam.summary().contains("sneakEnd=true sneakChanges=19 sneakAtMs=+25,-50,+75,-100,+125,-150,+175,-200,..."));
    std::cout<<"MotionLog: 48 transitions, state changes, interrupted 3045 ms, swap, reset, G and bounded history OK\n";
}
