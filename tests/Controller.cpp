#include "../src/DrawSync.h"
#include <cassert>
#include <iostream>
using namespace daisho;
using enum Action;

struct Test {
    Sample s{true, true, true, false, Item::none, Pose::down, 0};
    Controller c;
    void hands(std::uint32_t right, std::uint32_t left) {
        const auto h = readHands(right, left, 0xFE123800u, 0xFE123802u);
        s.right = h.right;
        s.freeLeft = h.freeLeft;
    }
    void check(Action expected, bool key = false) {
        s.pressed = key;
        s.ms += 16;
        assert(c.step(s) == expected);
    }
    void start(Item i) {
        s.right = i;
        check(ready);
        assert(c.selected == i);
    }
    void begin() {
        s.pose = Pose::up;
        check(lower, true);
        assert(c.selected == other(s.right));
        check(none, true);
        s.pose = Pose::lowering;
        check(none, true);
    }
};

int main() {
    constexpr auto one = 0xFE123800u, two = 0xFE123802u, unrelated = 0xFE1231F4u;
    for (auto right : {0u, 0x1F4u}) {
        for (auto left : {0u, 0x1F4u}) {
            Test empty;
            empty.hands(right, left);
            empty.check(none, true);
            empty.hands(one, left);
            empty.check(ready);
            empty.check(equip, true);
            empty.hands(0x1F4, 0x1F4);
            empty.check(none);
            empty.hands(two, two);
            empty.check(ready);
            assert(empty.c.selected == Item::two);
        }
    }
    Test fists;
    fists.hands(unarmed, unarmed);
    fists.s.pose = Pose::up;
    fists.check(none, true);
    fists.s.pose = Pose::lowering;
    fists.check(none);
    fists.s.pose = Pose::down;
    fists.check(none);
    fists.hands(one, unarmed);
    fists.check(ready);
    Test stale;
    stale.hands(unrelated, unrelated);
    stale.check(none);
    stale.s.ms += 250;
    stale.hands(unarmed, 0);
    stale.check(none);
    for (bool left : {false, true}) {
        Test occupied;
        occupied.hands(left ? 0u : unrelated, left ? unrelated : 0u);
        occupied.check(none);
        occupied.s.ms += 750;
        occupied.check(none);
    }
    assert(!readHands(one, one, one, two).freeLeft);
    assert(!readHands(one, two, one, two).freeLeft);
    std::cout << "Hands OK: null, Unarmed, raised fists, stale menu state, occupied L/R, 2H\n";
    Test fresh;
    fresh.check(none);
    assert(fresh.c.selected == Item::one);
    fresh.s.right = Item::one;
    fresh.check(ready);
    for (auto i : {Item::one, Item::two}) {
        for (Pose pose : {Pose::down, Pose::drawing, Pose::up, Pose::lowering}) {
            for (Attachment place : {Attachment::hand, Attachment::belt, Attachment::unknown}) {
                DrawSync sync;
                const auto v = sync.step(i, pose, place, {}, 0);
                assert(v.hideNative);
                if (pose == Pose::up || (pose == Pose::lowering && place != Attachment::belt))
                    assert(v.inHand == i);
                else assert(v.inHand == Item::none);
                for (const auto absent : {Item::none, Item::other}) {
                    auto empty = sync.step(absent, pose, place, {}, 10);
                    assert(!empty.hideNative && empty.inHand == Item::none);
                }
            }
        }
        Test g1;
        g1.start(i);
        g1.check(equip, true);
        assert(g1.c.selected == other(i));
        g1.check(none, true);
        g1.s.right = other(i);
        g1.check(ready);
        for (Pose p : {Pose::drawing, Pose::up, Pose::lowering, Pose::down}) {
            g1.s.pose = p;
            g1.check(none, p == Pose::drawing || p == Pose::lowering);
            assert(g1.c.selected == other(i));
        }
        for (int n = 0; n < 2; ++n) {
            g1.check(equip, true);
            g1.s.right = other(g1.s.right);
            g1.check(ready);
        }
        assert(g1.c.selected == other(i));
        Test g2;
        g2.start(i);
        g2.begin();
        g2.s.pose = Pose::down;
        g2.check(equip);
        g2.s.right = Item::none;
        g2.check(none, true);
        g2.s.right = other(i);
        g2.check(none);
        g2.s.ms += 18;
        g2.check(draw);
        g2.check(none, true);
        g2.s.pose = Pose::drawing;
        g2.check(none, true);
        g2.s.pose = Pose::up;
        g2.check(ready);
        assert(g2.c.selected == other(i));
        for (int phase = 0; phase < 3; ++phase) {
            Test cancel;
            cancel.start(i);
            cancel.begin();
            if (phase >= 1) {
                cancel.s.pose = Pose::down;
                cancel.check(equip);
            }
            if (phase >= 2) {
                cancel.s.right = other(i);
                cancel.check(none);
                cancel.s.ms += 18;
                cancel.check(draw);
            }
            auto timeout = cancel;
            timeout.s.ms += 7000;
            timeout.check(none, true);
            assert(timeout.c.phase == Phase::idle && timeout.c.selected == timeout.s.right);
            assert(!timeout.c.redraw);
            timeout.s.pose = Pose::down;
            timeout.check(none);
            timeout.check(equip, true);
            auto changed = cancel;
            changed.s.right = Item::other;
            changed.check(stop);
            changed.check(none, true);
            auto missing = cancel;
            missing.s.ownsBoth = false;
            missing.check(stop);
            auto busy = cancel;
            busy.s.freeLeft = false;
            busy.check(stop);
            cancel.s.active = false;
            cancel.check(none, true);
            cancel.s.pose = Pose::down;
            cancel.check(none, true);
            assert(cancel.c.phase == Phase::off);
        }
        Test interrupted;
        interrupted.start(i);
        interrupted.begin();
        interrupted.s.pose = Pose::drawing;
        interrupted.check(none);
        assert(interrupted.c.phase == Phase::idle && interrupted.c.selected == i);
        interrupted.s.pose = Pose::up;
        interrupted.check(lower, true);
        Test autoDraw;
        autoDraw.start(i);
        autoDraw.begin();
        autoDraw.s.pose = Pose::down;
        autoDraw.check(equip);
        autoDraw.s.right = other(i);
        autoDraw.s.pose = Pose::drawing;
        autoDraw.check(none);
        autoDraw.s.pose = Pose::up;
        autoDraw.check(ready);
    }
    std::cout << "Controller OK: both directions, normal input, repeated key, auto-draw, "
                 "interruptions, item loss, occupied hand, timeout, pair deactivation\n";
}
