#include "../src/DrawSync.h"
#include <cassert>
#include <iostream>

using namespace daisho;
using enum Action;

// Відтворюємо порядок tick: перевірка G, контролер, оновлення видимості.
struct Session {
    Controller controller;
    DrawSync sync;
    Sample s{true, true, true, false, Item::one, Pose::down, 0};
    int dt;

    void tick(Item right, Pose pose, Action expected, bool key = false, bool menu = false) {
        s.ms += dt;
        s.right = right;
        s.pose = pose;
        s.gearMenuClosed = menu;
        s.pressed = key && !sync.waitingForGrip(right, pose);
        assert(controller.step(s) == expected);
        if (!s.active || expected == stop) {
            sync = {};
        } else {
            const auto v = sync.step(right, pose, Attachment::unknown, {}, s.ms);
            assert(v.hideNative == member(right));
            assert(v.inHand == Item::none || v.inHand == right);
            if (pose == Pose::down) assert(v.inHand == Item::none);
        }
    }

    Session(Item start, int interval, int at) : dt(interval) {
        tick(start, Pose::up, ready);
        tick(start, Pose::up, lower, true);
        tick(start, Pose::lowering, none, true);
        if (at == 0) return;
        tick(start, Pose::down, equip, true);
        tick(Item::none, Pose::down, none, true);
        if (at == 1) return;
        tick(other(start), Pose::down, none, true);
        s.ms += 34;
        tick(other(start), Pose::down, draw, true);
        tick(other(start), Pose::drawing, none, true);
    }

    void verifyNext(Item actual) {
        assert(controller.phase == Phase::idle && controller.selected == actual);
        assert(!controller.redraw && !controller.deadline && controller.previous == Item::none);
        tick(actual, Pose::down, none);
        s.ms += 10000;
        tick(actual, Pose::down, none);
        tick(actual, Pose::down, equip, true);
        tick(other(actual), Pose::down, ready, true);
        assert(controller.selected == other(actual));
    }
};

int main() {
    int menus = 0, loads = 0;
    for (auto i : {Item::one, Item::two}) for (int dt : {7, 16, 33, 67}) {
        for (int phase = 0; phase < 3; ++phase) {
            const Session base(i, dt, phase);
            for (auto right : {i, other(i)}) for (auto pose : {Pose::down, Pose::up, Pose::lowering, Pose::drawing}) {
                for (int gap : {100, 12000}) for (bool empty : {false, true}) {
                    auto resumed = base;
                    resumed.s.ms += gap;
                    if (empty) {
                        resumed.tick(Item::none, Pose::down, none, true, true);
                        assert(resumed.controller.phase == Phase::recovering && !resumed.controller.redraw);
                    }
                    resumed.tick(right, pose, none, true, !empty);
                    resumed.verifyNext(right);
                    ++menus;
                }
                // Як у Runtime::load, на межі збережень очищаємо обидва стани.
                auto loaded = base;
                loaded.controller = {};
                loaded.sync = {};
                loaded.tick(right, pose, ready, true);
                loaded.verifyNext(right);
                ++loads;
            }
            auto removed = base;
            removed.s.active = false;
            removed.tick(i, Pose::down, none, true, true);
            assert(removed.controller.phase == Phase::off);
            removed.tick(i, Pose::down, none, true);
            removed.s.active = true;
            removed.tick(other(i), Pose::down, ready, false, true);
            removed.verifyNext(other(i));

            auto unrelated = base;
            unrelated.tick(Item::other, Pose::down, stop, true, true);
            unrelated.tick(Item::other, Pose::down, none, true);
            auto lost = base;
            lost.s.ownsBoth = false;
            lost.tick(i, Pose::down, stop, true, true);
            auto empty = base;
            empty.tick(Item::none, Pose::down, none, true, true);
            empty.s.ms += 750;
            empty.tick(Item::none, Pose::down, stop, true);
            auto busy = base;
            busy.s.freeLeft = false;
            busy.tick(i, Pose::down, none, false, true);
            busy.s.ms += 750;
            busy.tick(i, Pose::down, stop, true);
        }
        Session reverse(i, dt, 0);
        reverse.tick(i, Pose::up, none, true);
        reverse.verifyNext(i);
        Session manual(i, dt, 1);
        manual.tick(i, Pose::drawing, none, true);
        manual.verifyNext(i);
        for (auto pose : {Pose::down, Pose::lowering}) {
            Session cancel(i, dt, 2);
            cancel.tick(other(i), pose, none, true);
            cancel.verifyNext(other(i));
        }
        // kDrawn виник задовго до захвату. Друга G не розвертає рух.
        Session early(i, dt, 2);
        early.tick(other(i), Pose::up, ready, true);
        early.tick(other(i), Pose::up, none, true);
        assert(early.sync.waitingForGrip(other(i), Pose::up));
        assert(early.sync.step(other(i), Pose::up, Attachment::hand, {0,1}, early.s.ms).inHand == other(i));
        early.tick(other(i), Pose::up, lower, true);
    }
    std::cout << "Recovery OK: " << menus << " menu cases, " << loads
              << " simulated load resets, removal, invalid slots, reversals, early G\n";
}
