#include "../src/Scabbards.h"
#include <cassert>
#include <iostream>

using namespace daisho;

struct Part;
struct Ref {
    Part* value;
    Part* get() const { return value; }
    Part* operator->() const { return value; }
};

struct Part {
    ShapeKey key{};
    bool hidden = false;
    std::vector<Ref> children{};
    Part* AsNode() { return children.empty() ? nullptr : this; }
    const auto& GetChildren() const { return children; }
    bool GetAppCulled() const { return hidden; }
    void SetAppCulled(bool value) { hidden = value; }
};

int main() {
    // Кількість вершин та трикутників звірено з NIF. Межі й буфери синтетичні.
    int first{}, second{};
    const ShapeKey one{&first, 3672, 5972, 1, 2, 3, 30};
    const ShapeKey two{&second, 3841, 6260, 4, 5, 6, 40};
    Part own1{one}, own2{two}, hip{one}, back{two}, prior{two, true};
    Part other{one}, unrelated{}, sword{{nullptr, 264, 432, 1, 2, 3, 30}};
    Part root, belt, weaponSword, weaponBack;
    back.key.mesh = nullptr;
    other.key.mesh = nullptr;
    other.key.radius += 1;
    belt.children = {{&own1}, {&own2}};
    root.children = {{&belt}, {nullptr}, {&weaponSword}, {&weaponBack}, {&prior}};
    weaponSword.children = {{&hip}, {&other}, {&sword}, {&unrelated}};
    Scabbards<Part, Ref> filter;
    filter.keys = {one, two};
    auto scan = [&] {
        filter.scan(&root, &belt, [](Part* p) { return p->key; });
        filter.maintain();
        assert(!own1.hidden && !own2.hidden && !sword.hidden);
        assert(!weaponSword.hidden && !weaponBack.hidden);
        assert(!other.hidden && !unrelated.hidden && prior.hidden);
    };
    scan();
    assert(hip.hidden && filter.count() == 1);
    hip.hidden = false;
    filter.maintain();
    assert(hip.hidden);
    weaponBack.children = {{&back}};
    scan();
    assert(back.hidden && hip.hidden && filter.count() == 2);
    weaponSword.children[0] = {nullptr};
    scan();
    assert(!hip.hidden && back.hidden && filter.count() == 1);
    scan();
    assert(filter.count() == 1);
    filter.clear();
    assert(!back.hidden && prior.hidden && filter.count() == 0);
    scan();
    assert(filter.count() == 0);

    // Кадри 0.3 могли пропустити появу форми в інтервалі 50–200 мс.
    // Стара Scb від'єднується, нова з'являється після проходу перед EquipObject.
    for (int step : {7, 16, 33}) {
        for (bool reverse : {false, true}) {
            auto* old = reverse ? &back : &hip;
            auto* next = reverse ? &hip : &back;
            Part mount;
            root.children = {{&belt}, {&mount}, {&prior}};
            mount.children = {{old}};
            filter.keys = {one, two};
            ScanWindow window;
            auto update = [&](int ms, bool switching) {
                if (window.due(ms, switching))
                    filter.scan(&root, &belt, [](Part* p) { return p->key; }, window.active(ms));
                filter.maintain();
                assert(!own1.hidden && !own2.hidden && prior.hidden);
            };
            update(0, false);
            assert(old->hidden && !window.due(1, false));
            update(10, true);
            mount.children = {{next}};
            update(10, true); // одразу після зміни в тому ж кадрі
            assert(old->hidden && next->hidden);
            mount.children.clear();
            update(10 + step, false);
            assert(old->hidden && next->hidden);
            Part late{next->key};
            mount.children = {{&late}, {next}};
            for (int t = 10 + 2 * step; t < 410; t += step) {
                late.hidden = false;
                update(t, false);
                assert(late.hidden && next->hidden && old->hidden);
            }
            update(410, false);
            assert(!old->hidden && next->hidden && late.hidden);
            assert(!window.due(420, false));
            update(440, true);
            filter.clear();
            assert(!late.hidden && !next->hidden && prior.hidden);
        }
    }
    NativeCopies<Part, Ref> native;
    native.hide(&prior);
    native.update(&hip, true, false);
    native.update(nullptr, false, true);
    native.hide(&back);
    assert(hip.hidden && back.hidden);
    native.update(&back, false, true);
    assert(hip.hidden && !back.hidden);
    native.update(&back, false, false);
    assert(!hip.hidden && !back.hidden);
    native.hide(&hip);
    native.hide(&back);
    native.clear();
    assert(!hip.hidden && !back.hidden && prior.hidden);
    std::cout << "Switch OK: same-tick creation, delayed creation, reparent, reset, 7/16/33 ms both ways\n";
    std::cout << "Scabbards OK: hip, back, overlapping change, own belt, other gear, detach, restore\n";
}
