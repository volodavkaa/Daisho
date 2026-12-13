#include "../src/Scabbards.h"
#include <cassert>
#include <iostream>
#include <string_view>

using namespace daisho;

struct Part;
struct Ref {
    Part* value;
    explicit operator bool() const { return value; }
    Part* get() const { return value; }
    Part* operator->() const { return value; }
};

struct Part {
    ShapeKey key{};
    bool hidden = false;
    std::vector<Ref> children{};
    std::string_view name = "Scb";
    Part* AsNode() { return children.empty() ? nullptr : this; }
    const auto& GetChildren() const { return children; }
    bool GetAppCulled() const { return hidden; }
    void SetAppCulled(bool value) { hidden = value; }
};

static void omenRim() {
    int original{}, rebuilt{};
    const auto texture = textureKey("textures/weapons/bamboo_kitsune_parts/scabbard_long_d.dds");
    ShapeKey longScb{&original,3841,6260,4,5,6,40,texture};
    ShapeKey cloned = longScb;
    cloned.mesh = &rebuilt;
    cloned.diffuse = textureKey(R"(Textures\Weapons\Bamboo_Kitsune_Parts\Scabbard_Long_D.dds)");
    assert(longScb.matches(cloned,true));
    Part root{}, belt{}, back{}, grip{}, hand{longScb}, pair1{longScb}, pair2{cloned}, backPart{longScb};
    Part foreign{}, armor{longScb}, mount{}, holder{}, third{cloned}, old{cloned,true};
    Part different{cloned}, sameSize{cloned}, otherMesh{cloned};
    root.name = "NPC Root [Root]";
    belt.name = "Daisho_Belt";
    back.name = "Daisho_Back";
    back.children = {{&backPart}};
    grip.name = "Daisho_Grip";
    mount.name = "WeaponBackSWP";
    holder.name = "bamboo_kitsune_2h";
    foreign.name = "Armor clone";
    different.key.diffuse = textureKey("textures/other.dds");
    sameSize.key.diffuse = 0;
    otherMesh.name = "ForeignObject";
    belt.children = {{&pair1},{&pair2}};
    grip.children = {{&hand}};
    foreign.children = {{&armor}};
    holder.children = {{&third},{&old},{&different},{&sameSize},{&otherMesh}};
    mount.children = {{&holder}};
    root.children = {{&mount},{&belt},{&back},{&grip},{&foreign}};
    Scabbards<Part,Ref> filter;
    filter.keys = {longScb};
    std::vector<Ref> empty;
    auto read = [](Part* p){return p->key;};
    auto check = [&] {
        auto skip = [&](Part* p){return p == &foreign;};
        filter.discover(&root, &belt, &grip, skip);
        filter.scan(empty, filter.mounts, read, false, skip);
        filter.maintain();
        assert(!pair1.hidden && !pair2.hidden && !backPart.hidden && !hand.hidden);
        assert(!armor.hidden && !different.hidden && !sameSize.hidden && !otherMesh.hidden);
        assert(!mount.hidden && !holder.hidden && old.hidden);
    };
    // Дві піхви Daisho лишаються на поясі, третя на спині має інший буфер.
    for (auto name : {"WeaponBackSWP","WeaponBackFSM","WeaponSwordOnBack",
                      "WeaponSwordNMD","WeaponBack","WeaponSword","WeaponBackAxeMaceSWP"}) {
        mount.name = name;
        third.hidden=false;
        check();
        assert(filter.mounts.size()==1 && third.hidden && filter.count()==1);
    }
    root.children.pop_back();
    mount.children.push_back({&foreign});
    check();
    assert(!armor.hidden);
    mount.name = "NPC Spine2 [Spn2]";
    third.name = "Scb:0";
    check();
    assert(filter.mounts.empty() && third.hidden && filter.count()==1);
    third.hidden=false;
    filter.maintain();
    assert(third.hidden);
    holder.children.clear();
    check();
    assert(!third.hidden && !filter.count());
    Part custom{}, child{cloned};
    custom.name = "Scb";
    child.name = "Bamboo fragment";
    custom.children = {{&child}};
    mount.children = {{&custom}};
    check();
    assert(!custom.hidden && child.hidden);
    filter.clear();
    assert(!child.hidden && old.hidden);
    std::cout << "OmenRim: nested, rebuilt, reparented, detached and grouped Scb OK, own belt and grip intact\n";
}

int main() {
    omenRim();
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
    std::vector<Ref> parts;
    Ref mounts[] = {{&weaponSword}, {&weaponBack}, {nullptr}};
    int distinct = 0;
    Part different{one}, same{one}, foreign{one};
    different.key.mesh = &distinct;
    same.name = "ForeignObject";
    weaponSword.children.push_back({&different});
    weaponSword.children.push_back({&same});
    root.children.push_back({&foreign});
    auto scan = [&] {
        filter.scan(parts, mounts, [](Part* p) { return p->key; });
        filter.maintain();
        assert(!own1.hidden && !own2.hidden && !sword.hidden);
        assert(!weaponSword.hidden && !weaponBack.hidden);
        assert(!different.hidden && !same.hidden && !foreign.hidden);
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

    parts.push_back({&hip});
    filter.keys = {one};
    scan();
    assert(hip.hidden);
    filter.clear();
    parts.clear();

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
            Ref current[] = {{&mount}};
            auto update = [&](int ms, bool switching) {
                if (window.due(ms, switching, switching, window.mountsChanged(current)))
                    filter.scan(parts, current, [](Part* p) { return p->key; }, window.active(ms));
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
    ScanWindow timer;
    int scans = 0;
    for (int t = 0; t < 1000; ++t)
        scans += timer.due(t, true, t == 0);
    assert(scans == 31);
    assert(timer.due(1000, true, true));
    ScanWindow idle;
    assert(idle.due(0, false) && !idle.due(499, false) && idle.due(500, false));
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
