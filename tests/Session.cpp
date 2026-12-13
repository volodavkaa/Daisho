#include "../src/Session.h"
#include "../src/DrawSync.h"
#include "../src/Instances.h"
#include "../src/Diagnostics.h"
#include <cassert>
#include <iostream>
#include <set>

using namespace daisho;
struct Weapon {
    unsigned id;
    bool two = id != 1;
    unsigned GetFormID() const { return id; }
    bool IsOneHandedSword() const { return !two; }
    bool IsTwoHandedSword() const { return two; }
};
struct Run {
    Weapon a{1}, b{2}, c{3};
    Session<Weapon> session;
    using Pair = Session<Weapon>::Pair;
    std::set<unsigned> owned{1,2,3};
    Frame f{1,0,Pose::down,0};
    int fails{}, attempts{}, reads{}, clears{};
    Shown status{Shown::badModel};
    bool gripBusy{};
    std::optional<DrawSync> sync;
    bool waitingForGrip(Item right,Pose pose) const {
        return sync ? sync->waitingForGrip(right,pose) : gripBusy && pose==Pose::up;
    }
    void clear() { ++clears; if (sync) sync.emplace(); }
    void failed(const Pair&,std::int64_t delay) { assert(delay >= 500 && delay <= 30000); }
    Shown show(const Pair&, Item right, Pose pose, std::int64_t now, bool) {
        if (sync) sync->step(right,pose,Attachment::unknown,{},now);
        ++attempts;
        return attempts <= fails ? status : Shown::ok;
    }
    Run() {
        assert(session.catalog.add(Patch{"ab",{},{},"",5},&a,&b));
        assert(session.catalog.add(Patch{"ac",{},{},"",2},&a,&c));
    }
    void tick(Action expected = Action::none, bool key=false, bool menu=false, int dt=16) {
        f.pressed=key;
        f.closed=menu;
        f.ms+=dt;
        auto result = session.step(f, *this, [&](Weapon* w) { ++reads; return owned.contains(w->id); });
        assert(result == expected);
        f.dirty=false;
    }
    std::string active() const { return session.active ? session.active->file : "-"; }
    void begin() {
        f.right=2; f.left=2; f.pose=Pose::up;
        tick();
        tick(Action::lower,true);
        f.pose=Pose::lowering; tick();
    }
};

void onePress() {
    for (unsigned first : {1u,2u}) for (int dt : {7,16,33,67}) {
        Run r;
        r.f.right=first;
        r.tick();
        r.f.pose=Pose::drawing;
        r.tick(Action::none,true);
        assert(r.session.queued());
        r.f.pose=Pose::up; r.gripBusy=true;
        for (int ms=0;ms<1100;ms+=dt) r.tick(Action::none,false,false,dt);
        assert(r.session.queued());
        r.gripBusy=false;
        r.tick(Action::lower);
        assert(!r.session.queued());
        r.f.pose=Pose::lowering; r.tick(Action::none,true);
        r.f.pose=Pose::down; r.tick(Action::equip);
        r.f.right=3-first; r.tick(Action::draw,true);
        r.f.pose=Pose::drawing; r.tick(Action::none,true);
        r.f.pose=Pose::up; r.tick(Action::ready);
        r.tick();
        assert(!r.session.queued() && r.session.control.phase==Phase::idle);
        r.f.pose=Pose::lowering; r.tick(Action::none,true);
        r.tick(Action::none,true);
        r.f.pose=Pose::down; r.tick(Action::equip);
        r.f.right=first; r.tick(Action::ready);
        r.tick();
    }
    Run first; first.tick(Action::none,true); first.tick(Action::equip);
    Run menu; menu.tick(); menu.tick(Action::none,true,true); menu.tick(Action::equip);
    Run late; late.tick(); late.f.pose=Pose::up; late.gripBusy=true;
    late.tick(Action::none,true); late.gripBusy=false; late.tick(Action::lower);
    // Справжній DrawSync без сигналу контакту. Гра вже повертає kDrawn.
    for (int dt : {7,16,33,67}) {
        Run early; early.sync.emplace(); early.tick();
        early.f.pose=Pose::drawing; early.tick();
        early.f.pose=Pose::up; early.tick(Action::none,true,false,dt);
        assert(early.session.queued());
        for (int ms=dt;ms<1100;ms+=dt) early.tick(Action::none,false,false,dt);
        assert(early.sync->fallback && early.session.queued());
        early.tick(Action::lower);
        assert(!early.session.queued());
    }
    Run manual; manual.tick(); manual.f.right=2; manual.tick(Action::none,true);
    manual.tick(Action::equip);
    for (int reason=0;reason<7;++reason) {
        Run r;
        r.tick(); r.f.pose=Pose::drawing; r.tick(Action::none,true);
        assert(r.session.queued());
        r.f.pose=Pose::up;
        switch(reason) {
        case 0: r.f.right=2; break;
        case 1: r.owned.erase(2); break; // Залишилась A+C замість A+B.
        case 2: r.f.left=99; break;
        case 3: r.f.inputBlocked=true; break;
        case 4: r.session.load(r); break;
        case 5: r.f.ms+=2500; break;
        case 6: break; // Межа меню.
        }
        r.tick(Action::none,false,reason==6);
        assert(!r.session.queued());
        if (reason==1) assert(r.active()=="ac");
        r.f.left=0; r.f.inputBlocked=false;
        r.tick(); r.tick();
    }
    Run bad; bad.fails=1; bad.tick(Action::none,true); bad.tick();
    assert(bad.active()=="ac" && !bad.session.queued());
    std::cout << "G buffer OK: 1H + 2H, both directions, 4 rates, grip, manual draw/return, menu, cancellation\n";
}

void lostCommand() {
    Run r; r.f.pose=Pose::up; r.tick(); r.tick(Action::lower,true);
    auto retry = [&](Action expected) {
        const auto deadline=r.session.control.deadline;
        r.tick(Action::none,false,false,349);
        r.tick(expected,false,false,1);
        r.tick(Action::none,false,false,499);
        r.tick(expected,false,false,1);
        r.tick(Action::none,false,false,500);
        assert(r.session.control.retries==2 && r.session.control.deadline==deadline);
    };
    retry(Action::lower);
    r.f.pose=Pose::down; r.tick(Action::equip);
    retry(Action::equip);
    r.f.right=2; r.tick(Action::draw);
    retry(Action::draw);
    r.f.pose=Pose::up; r.tick(Action::ready);
    r.tick(); assert(!r.session.control.retries);

    Run progress; progress.begin();
    progress.tick(Action::none,false,false,600);
    progress.f.pose=Pose::down; progress.tick(Action::equip);
    progress.f.right=0; progress.tick();
    progress.f.right=2; progress.tick(Action::none,false,false,600);
    progress.f.right=1; progress.f.left=0; progress.tick(Action::draw);
    progress.f.pose=Pose::drawing; progress.tick(Action::none,false,false,600);
    progress.f.pose=Pose::up; progress.tick(Action::ready);
    Run lost; lost.tick(); lost.tick(Action::equip,true);
    lost.owned.erase(2); lost.tick(Action::none,false,false,350);
    assert(lost.active()=="ac" && lost.session.control.phase==Phase::idle);
    Run menu; menu.tick(); menu.tick(Action::equip,true);
    menu.tick(Action::none,false,true,350); menu.tick(Action::none,false,false,500);
    assert(menu.session.control.phase==Phase::idle);
    std::cout << "G retries OK: lower/equip/draw, bounded, no replay after progress, menu or inventory loss\n";
}

void manualSelection() {
    // Одна 1H входить до двох пар з різними 2H. G зберігає комплект,
    // а новий ручний вибір 1H перевіряє пріоритети знову.
    for (unsigned gap : {0u,unarmed,1u}) {
        Run r;
        r.f.right=r.f.left=3; r.tick();
        assert(r.active()=="ac");
        r.tick(Action::equip,true);
        r.f.right=1; r.f.left=0; r.tick(Action::ready);
        r.tick(Action::none,false,true); r.tick(Action::none,false,false,3500);
        assert(r.active()=="ac");
        r.f.menuEquip=1;
        r.tick(Action::none,false,true); r.f.menuEquip=0;
        assert(r.active()=="ab");
        r.f.right=r.f.left=3; r.tick(Action::none,false,true);
        assert(r.active()=="ac");
        r.f.right=gap; r.f.left=0; r.tick(Action::none,false,true);
        r.f.right=1; r.tick();
        assert(r.active()=="ab");
        r.owned.erase(2); r.f.dirty=true; r.tick();
        assert(r.active()=="ac");
        r.owned.erase(3); r.f.dirty=true; r.tick();
        assert(!r.session.active);
        r.owned.insert(2); r.f.dirty=true; r.tick();
        assert(r.active()=="ab");
    }
    // При переході на 2H ліва рука іноді оновлюється першою.
    Run r;
    r.tick(); r.tick(Action::equip,true);
    r.f.left=2; r.tick();
    r.f.right=2; r.tick(Action::ready);
    assert(r.active()=="ab");
    std::cout<<"Manual selection OK: 1H + 2H, G, menu, transient slots and fallback\n";
}

int main() {
    PendingRefresh refresh;
    assert(!refresh.take());
    refresh.request();
    refresh.request();
    assert(refresh.take() && !refresh.take());
    refresh.request();
    assert(refresh.take());
    refresh.request();
    assert(refresh.take() && !refresh.take());
    manualSelection();
    onePress();
    lostCommand();
    static_assert(animationSignal(Item::one)==1 && animationSignal(Item::two)==2);
    static_assert(animationSignal(Item::other)==0 && animationSignal(Item::none)==0);
    constexpr auto back = CarryStyle::back, hip = CarryStyle::hip;
    static_assert(requestedStyle(1.f)==back && requestedStyle(0.f)==hip);
    static_assert(requestedStyle(-1.f)==hip && requestedStyle(2.f)==hip);
    static_assert(animationSignal(Item::one,back)==3 && animationSignal(Item::two,back)==4);
    static_assert(animationSignal(Item::none,back)==0 && animationSignal(Item::other,back)==0);
    for (auto current : {hip,back}) {
        const auto target = current == hip ? back : hip;
        // Зміна налаштування в MCM під час G з оголеною катаною.
        for (unsigned start : {1u,2u}) {
            Run r;
            r.f.right=start; r.f.pose=Pose::up; r.tick();
            r.tick(Action::lower,true);
            auto chosen = [&] {
                return nextStyle(current,target,r.session.control.phase,r.f.pose,
                                 r.waitingForGrip(r.session.control.selected,r.f.pose));
            };
            r.f.pose=Pose::lowering; assert(chosen()==current); r.tick();
            r.f.pose=Pose::down; assert(chosen()==current); r.tick(Action::equip);
            r.f.right=3-start; assert(chosen()==current); r.tick(Action::draw);
            r.f.pose=Pose::drawing; assert(chosen()==current); r.tick();
            r.f.pose=Pose::up; r.gripBusy=true; r.tick(Action::ready);
            assert(chosen()==current);
            r.gripBusy=false; assert(chosen()==target);
            r.tick();
            assert(r.active()=="ab" && !r.session.queued());
            assert(animationSignal(r.session.control.selected,target)==int(3-start)+(target==back ? 2 : 0));
        }
        for (auto pose : {Pose::down,Pose::up,Pose::drawing,Pose::lowering}) {
            assert(nextStyle(current,target,Phase::off,pose,false)==target);
            const bool stable = pose==Pose::down || pose==Pose::up;
            assert(nextStyle(current,target,Phase::idle,pose,false)==(stable ? target : current));
            assert(nextStyle(current,target,Phase::idle,pose,true)==current);
            for (auto phase : {Phase::lowering,Phase::equipping,Phase::drawing,Phase::recovering,Phase::blocked})
                assert(nextStyle(current,target,phase,pose,false)==current);
        }
    }
    for (unsigned gap : {0u,unarmed,1u}) for (auto left : {0u,2u,99u}) {
        Run r;
        r.f.right=3; r.tick();
        r.tick(Action::equip,true);
        r.f.right=1; r.tick(Action::ready);
        assert(r.active()=="ac");
        r.f.right=gap; r.f.left=left;
        r.tick(Action::none,false,true);
        assert(r.active()=="ac" && r.clears==0);
        if (gap!=1 || left) assert(r.session.control.phase==Phase::recovering);
        r.f.right=1; r.f.left=0; r.tick();
        assert(r.active()=="ac" && r.session.control.phase==Phase::idle && !r.clears);
        r.tick(Action::equip,true);
        assert(r.session.control.selected==Item::two);
    }
    Run blocked;
    blocked.f.right=3; blocked.tick();
    blocked.tick(Action::equip,true);
    blocked.f.right=1; blocked.tick(Action::ready);
    blocked.f.inputBlocked=true; blocked.tick(Action::none,false,true);
    assert(blocked.active()=="ac" && blocked.session.control.phase==Phase::recovering);
    blocked.f.inputBlocked=false; blocked.tick();
    assert(blocked.active()=="ac" && blocked.session.control.phase==Phase::idle);
    Run timeout;
    timeout.tick(); timeout.f.right=0;
    timeout.tick(Action::none,false,true);
    timeout.tick(Action::none,false,false,749);
    assert(timeout.active()=="ab");
    timeout.tick(Action::none,false,false,1);
    assert(!timeout.session.active && timeout.clears==1);

    for (unsigned gap : {0u,unarmed,1u}) {
        Run r; r.begin();
        r.f.pose=Pose::down; r.tick(Action::equip);
        r.f.right=gap; r.tick();
        assert(r.session.control.phase==Phase::equipping);
        r.f.right=1; r.f.left=0; r.tick(Action::draw);
        r.f.pose=Pose::up; r.tick(Action::ready);
        assert(r.active()=="ab");
    }
    Run shield; shield.begin();
    shield.f.pose=Pose::down; shield.tick(Action::equip);
    shield.f.right=1; shield.f.left=99; shield.tick();
    assert(!shield.session.active);
    Run missing; missing.begin();
    missing.owned.erase(1); missing.f.pose=Pose::down; missing.tick();
    assert(!missing.session.active);
    Run stuck; stuck.begin();
    stuck.f.pose=Pose::down; stuck.tick(Action::equip); stuck.f.right=1;
    stuck.tick(Action::none,false,false,3000); assert(!stuck.session.active);

    for (bool input : {false,true}) {
        ActiveClock clock;
        clock.advance(0);
        Run r; r.begin();
        if (input) clock.pause();
        const auto delta=clock.advance(7016);
        assert(delta==(input ? 0 : 250));
        r.tick(Action::none,false,false,static_cast<int>(delta));
        r.f.pose=Pose::down; r.tick(Action::equip);
        r.f.right=1; r.f.left=0; r.tick(Action::draw);
    }

    Run fallback; fallback.fails=1; fallback.tick();
    assert(fallback.attempts==2 && fallback.active()=="ac");
    fallback.tick(Action::none,false,false,9000);
    assert(fallback.active()=="ac");
    fallback.f.right=2; fallback.tick();
    assert(fallback.active()=="ab");
    for (auto status : {Shown::badModel, Shown::unavailable}) {
        Run retry; retry.status=status; retry.owned.erase(3); retry.fails=1; retry.tick();
        assert(!retry.session.active);
        retry.tick(Action::none,true,false,499);
        assert(retry.attempts==1);
        retry.tick(Action::none,false,false,1);
        assert(retry.active()=="ab" && retry.attempts==2);
    }
    Run both; both.fails=10000; both.tick();
    assert(both.attempts==2 && !both.session.active);
    for(int i=0;i<3000;++i) both.tick(Action::none,true);
    assert(both.attempts<=16 && !both.session.active);
    both.session.load(both); both.fails=0; both.tick(); assert(both.active()=="ab");
    Run idle; idle.tick();
    for(int i=0;i<160;++i) idle.tick();
    assert(idle.reads==2);
    idle.f.dirty=true; idle.owned.erase(2); idle.tick(); assert(idle.active()=="ac");

    int first=1, second=2;
    Instance enchanted{20,7,100,1.f,"Autumn"}, improved{20,8,0,1.5f,{}};
    std::vector<Copy<int>> copies{{enchanted,&first,true},{improved,&second,false}};
    assert(chooseCopy(copies,nullptr)->extra==&first);
    assert(chooseCopy(copies,&improved)->extra==&second);
    Instance lost{20,9,123,1.f,"Missing"};
    assert(!chooseCopy(copies,&lost));
    copies[1].value.health=1.7f;
    assert(chooseCopy(copies,&improved)->extra==&second);
    std::reverse(copies.begin(),copies.end());
    improved.uid=0; copies[0].value=improved;
    assert(chooseCopy(copies,&improved)->extra==&second);
    copies[0].value=enchanted; copies[0].value.uid=0; copies[0].value.name="Custom";
    auto named=copies[0].value;
    assert(chooseCopy(copies,&named)->extra==&second);
    copies.emplace_back();
    Instance plain;
    assert(!chooseCopy(copies,&plain));
    copies={{plain,nullptr,false}};
    assert(chooseCopy(copies,&plain) && !chooseCopy(copies,&plain)->extra);
    copies.clear(); assert(!chooseCopy(copies,&plain));

    {
        Diagnostics log;
        assert(log.open("build/temp/SessionTests.log"));
        log.write("WARN","model missing");
        log.trace("off");
        log.debug=true;
        log.trace("on");
    }
    std::ifstream log("build/temp/SessionTests.log");
    std::string message(std::istreambuf_iterator<char>(log),{});
    assert(message.find("[WARN] model missing")!=message.npos && message.find("[DEBUG] on")!=message.npos);
    assert(message.find("[DEBUG] off")==message.npos);
    std::cout << "Session OK: menu gaps, stale 2H, shield, inventory, pause, priority, retries, copies, log\n";
}
