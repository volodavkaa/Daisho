#include "../src/Pairs.h"
#include "../src/Controller.h"
#include <cassert>
#include <iostream>
#include <fstream>
#include <set>

using namespace daisho;
struct Weapon {
    std::uint32_t id;
    bool two = false;
    auto GetFormID() const { return id; }
    bool IsOneHandedSword() const { return !two; }
    bool IsTwoHandedSword() const { return two; }
};

int main() {
    const auto samples = loadPatches("patches/Kitsune/SKSE/Plugins/Daisho/Pairs");
    assert(samples.valid.size() == 3 && samples.errors.empty());
    const auto steel = loadPatches("patches/DotSteelKatana/SKSE/Plugins/Daisho/Pairs");
    assert(steel.valid.size() == 1 && steel.errors.empty());
    // Обидва ESP мають локальний 0x800. Гра надає різні повні FormID.
    auto& bamboo = samples.valid.front();
    auto& dot = steel.valid.front();
    assert(bamboo.one.local == dot.one.local && bamboo.one.plugin != dot.one.plugin);
    Weapon k1{0xFE001800}, k2{0xFE001802,true}, s1{0xFE002800}, s2{0xFE002804,true};
    Registry<Weapon> multi;
    assert(multi.add(bamboo, &k1, &k2) && multi.add(dot, &s1, &s2));
    auto all = [](Weapon*) { return true; };
    auto* kit = multi.select(k1.id, nullptr, false, all);
    assert(kit && kit->weapons[1] == &k2);
    auto* otherKit = multi.select(s2.id, kit, false, all);
    assert(otherKit && otherKit->weapons[0] == &s1 && otherKit != kit);
    assert(multi.select(s1.id, otherKit, false, all) == otherKit);
    assert(multi.select(k2.id, otherKit, false, all) == kit);
    namespace fs = std::filesystem;
    fs::path dir = "build/Daisho/test/fixtures";
    fs::create_directories(dir);
    const auto write = [&](const char* name, const char* json) {
        std::ofstream(dir / name, std::ios::binary) << json;
    };
    write("A.json", R"({"1H":"A.esm|00000800","2H":"B.esp|0802"})");
    write("B.JSON", R"({"1H":"A.esm|800","2H":"C.esl|0x801"})");
    write("C.json", "\xEF\xBB\xBF" R"({"1H":"A.esm|800","2H":"D.esp|0x805","priority":1,"model":"Daisho/Mod/Flow.nif"})");
    write("D.json", R"({"1H":"A.esm|804","2H":"C.esl|801"})");
    write("skip.txt", "not a patch");
    write("bad1.json", "{");
    write("bad2.json", R"({"1H":"A.esm|800"})");
    write("bad3.json", R"({"1H":"A.esm|FE008800","2H":"C.esl|801"})");
    write("bad4.json", R"({"1H":"A.esm|800","2H":"A.ESM|0800"})");
    write("bad5.json", R"({"1H":"A.esm|800","2H":"B.esp|802","model":"Daisho/../bad.nif"})");
    write("bad6.json", R"({"1H":"A.esm|800","2H":"B.esp|802","priority":1.5})");
    write("bad7.json", R"({"1H":"A.esm|800","2H":"B.esp|802","typo":1})");
    write("bad8.json", R"({"1H":"A.esm|800","2H":"B.esp|802","model":2})");
    const auto patches = loadPatches(dir);
    for (auto& e : patches.errors) std::cout << e << '\n';
    assert(patches.errors.size() == 8 && patches.valid.size() == 4);
    auto& p = patches.valid;
    assert(p[0].model == "Daisho\\Mod\\Flow.nif" && p[0].priority == 1 && p[0].two.local == 0x805);
    assert(p[1].file == "A.json" && p[1].one.local == 0x800 && p[1].two.plugin == "B.esp");

    FormRef light{"File.esl", 0x1000};
    assert(!light.validFor(true) && light.validFor(false));
    light.local = 0xFFF;
    assert(light.validFor(true));
    Weapon a{1}, b{2,true}, c{3,true}, d{4,true}, e{5};
    Registry<Weapon> r;
    assert(!r.add(p[0], &a, nullptr) && !r.add(p[0], nullptr, &b));
    assert(!r.add(p[0], &b, &a) && !r.add(p[0], &a, &e) && r.size() == 0);
    r.add(p[0], &a, &d);
    r.add(p[1], &a, &b);
    r.add(p[2], &a, &c);
    r.add(p[3], &e, &c);
    std::set<Weapon*> inventory{&a};
    auto owns = [&](Weapon* w) { return inventory.contains(w); };
    assert(!r.select(1, nullptr, false, owns));
    inventory.insert(&b);
    auto* ab = r.select(1, nullptr, false, owns);
    assert(ab && ab->file == "A.json" && ab == r.select(2, nullptr, false, owns));
    inventory.insert(&c);
    assert(r.select(1, nullptr, false, owns) == ab);
    auto* ac = r.select(3, ab, false, owns);
    assert(ac && ac->file == "B.JSON" && r.select(1, ac, false, owns) == ac);
    inventory.insert(&d);
    assert(r.select(1, nullptr, false, owns)->file == "C.json");
    assert(r.select(1, ab, false, owns) == ab);
    assert(r.select(0, ab, true, owns) == ab);
    assert(!r.select(0, ab, false, owns) && !r.select(99, ab, false, owns));
    inventory.erase(&b);
    assert(!r.select(0, ab, true, owns));
    assert(r.select(1, ab, false, owns)->file == "C.json");
    inventory.insert(&e);
    auto* ec = r.select(5, ac, false, owns);
    assert(ec && ec->file == "D.json" && ec == r.select(3, ec, false, owns));
    std::cout << "Registry OK: JSON, both entry points, conflicts, loss and reacquisition, 3 Kitsune patches\n";
}
