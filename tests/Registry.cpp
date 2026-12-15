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
    // Плагін може мати валідні ID, але обидва записи одного типу.
    Weapon extra1{0x806}, extra2{0x808,true};
    Registry<Weapon> strict;
    assert(!strict.add(bamboo,&k1,&extra1));
    assert(!strict.add(bamboo,&k2,&extra2));
    assert(!strict.add(bamboo,&k2,&k1));
    assert(strict.size()==0);
    fs::create_directories(dir/"same");
    for (auto invalid : {R"({"1H":["BambooKitsune.esp|0x800","BambooKitsune.esp|0x806"],"priority":10})",
                        R"({"2H":["BambooKitsune.esp|0x802","BambooKitsune.esp|0x808"],"priority":10})",
                        R"({"1H":[]})", R"({"2H":["A.esp|800"]})",
                        R"({"1H":["A.esp|800","A.esp|801","A.esp|802"]})",
                        R"({"2H":["A.esp|800","a.esp|0800"]})",
                        R"({"1H":["A.esp|800",1]})",
                        R"({"1H":["A.esp|800","B.esp|800"],"2H":"C.esp|800"})",
                        R"({"1H":["A.esp|800","A.esp|802"],"2H":[]})"}) {
        write("same/mixed.json",invalid);
        auto failed = loadPatches(dir/"same");
        assert(failed.valid.empty() && failed.errors.size()==1);
    }
    std::cout << "Only 1H + 2H: rejected both legacy pairs, wrong types and invalid arrays\n";
    fs::create_directories(dir/"upgrade");
    write("upgrade/KitsuneDouble1H.json",R"({"1H":["BambooKitsune.esp|0x800","BambooKitsune.esp|0x806"],"priority":10})");
    write("upgrade/KitsuneDouble2H.json",R"({"2H":["BambooKitsune.esp|0x802","BambooKitsune.esp|0x808"],"priority":10})");
    write("upgrade/BambooKitsune.json",R"({"1H":"BambooKitsune.esp|0x800","2H":"BambooKitsune.esp|0x802"})");
    auto upgrade=loadPatches(dir/"upgrade");
    assert(upgrade.errors.size()==2 && upgrade.valid.size()==1);
    assert(upgrade.valid.front().file=="BambooKitsune.json");
    assert(strict.add(upgrade.valid.front(),&k1,&k2));
    assert(strict.select(k1.id,nullptr,false,all)==strict.select(k2.id,nullptr,false,all));
    assert(!strict.select(k1.id,nullptr,false,[&](Weapon* w){return w!=&k2;}));
    assert(!strict.select(k2.id,nullptr,false,[&](Weapon* w){return w!=&k1;}));
    std::cout << "Upgrade OK: skipped two legacy patches and kept the mixed pair\n";
    auto defaults = loadPatches(dir, "config/settings.json");
    assert(defaults.errors.size() == 8 && defaults.settings.matches(false,34));
    assert(defaults.settings.glideWhileMoving && samples.settings.glideWhileMoving);
    for (bool glide : {false,true}) {
        write("input.txt",glide ? R"({"glideWhileMoving":true})" : R"({"glideWhileMoving":false})");
        auto option = loadPatches(dir,dir/"input.txt");
        assert(option.errors.size()==8 && option.settings.glideWhileMoving==glide);
        const bool flow=nextMovingHip(false,true,CarryStyle::hip,Phase::off,Pose::up,false,
                                      option.settings.glideWhileMoving);
        assert(animationSignal(Item::one,CarryStyle::hip,flow)==(glide ? 1 : 7));
        assert(animationSignal(Item::two,CarryStyle::hip,flow)==(glide ? 2 : 8));
    }
    std::cout<<"On hip: Glide by default, settings override and OAR signals OK\n";
    assert(!defaults.settings.matches(true,34) && !defaults.settings.matches(false,0));
    write("input.txt", R"({"keyboard":0,"gamepad":"DPadLeft","debug":true})");
    auto input = loadPatches(dir,dir/"input.txt");
    assert(input.errors.size()==8 && input.settings.debug && input.settings.matches(true,4));
    assert(!input.settings.matches(false,34) && !input.settings.matches(false,4));
    assert(input.settings.matches(false,35,35.f) && input.settings.matches(true,4,35.f));
    assert(!input.settings.matches(false,35,-1.f));
    write("input.txt", R"({"keyboard":35,"gamepad":"Y"})");
    input = loadPatches(dir,dir/"input.txt");
    assert(input.settings.matches(false,35) && input.settings.matches(true,32768));
    assert(input.settings.matches(false,34,34.f) && !input.settings.matches(false,35,34.f));
    assert(input.settings.matches(true,32768,34.f) && !input.settings.matches(true,34,34.f));
    for (float invalid : {-1.f,0.f,34.5f,256.f,32768.f}) {
        assert(input.settings.matches(false,35,invalid));
        assert(!input.settings.matches(false,34,invalid));
    }
    for (unsigned key = 2; key <= 255; ++key)
        assert(input.settings.matches(false,key,static_cast<float>(key)));
    for (auto bad : {R"({"keyboard":256})", R"({"keyboard":1.5})", R"({"gamepad":"bad"})",
                     R"({"keyboard":-1})", R"({"debug":1})", R"({"typo":0})",
                     R"({"glideWhileMoving":"false"})", R"({"glideWhileMoving":0})"}) {
        write("input.txt",bad);
        input = loadPatches(dir,dir/"input.txt");
        assert(input.errors.size()==9 && input.valid.size()==4 && input.settings.matches(false,34)
               && input.settings.glideWhileMoving);
    }
    for (auto& e : patches.errors) std::cout << e << '\n';
    assert(patches.errors.size() == 8 && patches.valid.size() == 4);
    const std::set<std::string> errors(patches.errors.begin(),patches.errors.end());
    assert(errors.contains("bad8.json: model must be a string"));
    assert(errors.contains("bad2.json: 2H missing or not a string"));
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
