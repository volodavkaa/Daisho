#include "../src/DrawSync.h"
#include "../src/HandView.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <map>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace daisho;
using enum Attachment;
using enum Pose;

struct Trace {
    Item item{};
    int marker{};
    std::vector<GripMatch> samples;
};

struct TestNode {
    TestNode* parent{};
    TestNode* arm{};
    struct { float scale = 1.f; } local;
    bool hidden{};
    unsigned searches{};
    bool GetAppCulled() const { return hidden; }
    void SetAppCulled(bool value) { hidden = value; }
    TestNode* GetObjectByName(std::string_view name) {
        assert(name == "NPC R UpperArm [RUar]");
        ++searches;
        return arm;
    }
};

struct ArmRef {
    TestNode* ptr{};
    void reset(TestNode* next = nullptr) { ptr = next; }
    TestNode* get() const { return ptr; }
};

static void checkModels(Visibility v, bool separateHand) {
    TestNode a, b, c, d;
    TestNode* stored[]{ &a, &b };
    TestNode* carried[]{ &c, &d };
    // Незалежно від попередньої камери повертається лише активний меч.
    for (bool fp : {separateHand, !separateHand, separateHand}) {
        showPair(v, fp, stored, carried);
        assert(a.hidden == (v.inHand == Item::one));
        assert(b.hidden == (v.inHand == Item::two));
        assert(c.hidden == (fp || v.inHand != Item::one));
        assert(d.hidden == (fp || v.inHand != Item::two));
    }
}

static void cameraRegression() {
    TestNode world, first, parent{&first}, upper{&parent}, replacement{&first};
    ArmRef cached;
    TestNode* noFirst = nullptr;
    first.arm = &upper;
    auto useFirst = [&] { return hasFirstPersonHand(&first, &world, cached); };
    assert(!hasFirstPersonHand(noFirst, &world, cached));
    assert(!hasFirstPersonHand(&world, &world, cached));
    assert(useFirst() && cached.get() == &upper);
    upper.local.scale = .001f;
    assert(!useFirst()); // Improved Camera показує руки третьої особи
    upper.local.scale = 1.f;
    parent.hidden = true;
    assert(!useFirst());
    parent.hidden = false;
    upper.hidden = true;
    assert(!useFirst());
    upper.hidden = false;
    assert(useFirst() && first.searches == 1);
    upper.parent = nullptr;
    first.arm = &replacement;
    assert(useFirst() && cached.get() == &replacement && first.searches == 2);
    TestNode rebuilt;
    assert(!hasFirstPersonHand(&rebuilt, &world, cached) && !cached.get());
    assert(useFirst());
    assert(!hasFirstPersonHand(noFirst, &world, cached) && !cached.get());
    assert(world.searches == 0);

    for (Item i : {Item::one, Item::two}) {
        DrawSync sync;
        auto step = [&](Item item, Pose pose, Attachment where, int ms) {
            const auto v = sync.step(item, pose, where, {0.f, 1.f}, ms);
            checkModels(v, useFirst());
            assert(v.hideNative == member(item));
            return v.inHand;
        };
        assert(step(i, down, belt, 0) == Item::none);
        assert(step(i, drawing, hand, 100) == i);
        assert(step(i, up, hand, 400) == i);
        assert(step(i, lowering, hand, 500) == i);
        assert(step(i, lowering, belt, 700) == Item::none);
        assert(step(Item::none, down, unknown, 800) == Item::none);
        assert(step(other(i), down, belt, 900) == Item::none);
        assert(step(other(i), drawing, hand, 1100) == other(i));
        assert(step(other(i), up, hand, 1450) == other(i));
    }
    std::cout << "Camera OK: 1P/3P, arm visibility, skeleton replacement, belt and both hand models\n";
}

static void regression(Item i) {
    DrawSync sync;
    const GripMatch contact{.0004f, 1.f}, far{900.f, -.9f};
    assert(sync.step(i, down, belt, far, 0).inHand == Item::none);
    // На відео клон уже в руці, поки права кисть ще опущена.
    assert(sync.step(i, drawing, hand, far, 16).inHand == Item::none);
    assert(sync.step(i, drawing, hand, {0.f,-1.f}, 450).inHand == Item::none);
    assert(sync.step(i, drawing, unknown, contact, 565).inHand == i);
    assert(sync.step(i, drawing, belt, far, 600).inHand == i);
    assert(sync.step(i, up, unknown, far, 900).inHand == i);
    assert(sync.step(i, lowering, hand, far, 1050).inHand == i);
    assert(sync.step(i, lowering, belt, contact, 1300).inHand == Item::none);
    assert(sync.step(i, lowering, unknown, far, 1350).inHand == Item::none);
    assert(sync.step(i, down, belt, far, 1600).inHand == Item::none);
    // Скасування, заміна та повторна спроба.
    assert(sync.step(i, drawing, hand, far, 1620).inHand == Item::none);
    assert(sync.step(i, lowering, hand, far, 1640).inHand == Item::none);
    assert(sync.step(other(i), drawing, hand, far, 1800).inHand == Item::none);
    assert(sync.step(other(i), drawing, hand, contact, 2300).inHand == other(i));
    assert(!sync.step(Item::none, down, unknown, {}, 2320).hideNative);
    assert(sync.step(i, up, hand, far, 2500).inHand == i);
    // Пропущено найближчий кадр. Кисть знаходиться трохи далі від опори.
    sync.step(i, down, belt, far, 2600);
    assert(sync.step(i, drawing, hand, {16.f,.99f}, 3000).inHand == Item::none);
    assert(sync.step(i, drawing, hand, {9.f,.995f}, 3033).inHand == Item::none);
    assert(sync.step(i, drawing, hand, {20.f,.99f}, 3066).inHand == i);
    // Затяжний рух, пауза і сторонній кліп без збігу.
    sync.step(i, down, belt, far, 4000);
    for (int ms=4100; ms<6000; ms+=50)
        assert(sync.step(i, drawing, hand, far, ms).inHand == Item::none);
    assert(sync.step(i, up, hand, far, 6000).inHand == i && sync.fallback);
    sync.step(i, down, belt, far, 6100);
    sync.step(i, drawing, hand, far, 6200);
    assert(sync.step(i, up, hand, far, 30000).inHand == Item::none);
    assert(sync.step(i, up, hand, contact, 30016).inHand == i && !sync.fallback);

    // Ранній сигнал біля опущеної кисті, неправильна орієнтація, зміна
    // предмета та скасування до захвату не переносять модель.
    const GripMatch offset{144.f,.98f,-.4f};
    sync.step(i,down,belt,{},0);
    assert(sync.step(i,drawing,hand,far,16,true).inHand==Item::none);
    assert(sync.step(i,drawing,hand,{4.f,-1.f},32,true).inHand==Item::none);
    assert(sync.step(i,drawing,hand,offset,55).inHand==Item::none);
    assert(sync.step(i,lowering,hand,offset,66,true).inHand==Item::none);
    assert(sync.step(other(i),drawing,hand,offset,82,true).inHand==Item::none);
    assert(sync.step(other(i),up,hand,offset,110,true).inHand==other(i) && sync.usedMarker);
    assert(sync.step(other(i),up,belt,far,125,true).inHand==other(i) && !sync.usedMarker);
    for (int gap : {16,101}) {
        sync.step(i,down,belt,{},0);
        assert(sync.step(i,drawing,hand,{},560,true).inHand==Item::none);
        assert(sync.step(i,drawing,hand,offset,560+gap).inHand==(gap==16 ? i : Item::none));
    }
    sync.step(i,down,belt,{},0);
    sync.step(i,drawing,hand,{},560,true);
    sync.step(i,down,belt,{},575);
    assert(sync.step(i,drawing,hand,offset,600).inHand==Item::none);
    assert(sync.step(i,drawing,hand,{172.f,.98f,-3.f},620).inHand==Item::none);
    assert(sync.step(i,drawing,hand,{130.f,.99f,0.f},636).inHand==Item::none);
    assert(sync.step(i,drawing,hand,{900.f,-.9f,-7.f},652).inHand==Item::none);
}

// Зміщення між кісткою WEAPON та поясом у змішаній позі. До 0.10.2
// найменша оцінка тут понад 100, тож контакт пропускався до запасного показу.
static int shiftedReplay(const Trace& t) {
    int runs=0;
    for (int stride : {1,2,3,4}) for (int start=0; start<stride; ++start)
    for (Pose pose : {drawing,up}) for (bool sent : {false,true}) {
        DrawSync sync;
        sync.step(t.item,down,belt,{},0);
        int first=-1;
        for (int f=start; f<static_cast<int>(t.samples.size()); f+=stride) {
            auto sample=t.samples[f];
            sample.distanceSq+=12.f*12.f;
            assert(sample.score()>100.f);
            bool marker=sent && f>=t.marker && f<t.marker+stride;
            auto v=sync.step(t.item,pose,hand,sample,f*1000/60,marker);
            checkModels(v, f % 2 == 0);
            assert(!sync.fallback);
            if (marker) assert(sync.usedMarker && v.inHand==t.item);
            if (v.inHand==t.item && first<0) first=f;
            if (first>=0) assert(v.inHand==t.item);
        }
        assert(first>=t.marker && first<=t.marker+stride+(sent ? -1 : 1));
        ++runs;
    }
    return runs;
}

// Стрибок від останнього кадру підходу до руху вже після маркера.
// Фізичного збігу в жодному доступному кадрі немає.
static int skippedReplay(const Trace& t) {
    int runs=0;
    for (int end : {1,3,6}) for (float offset : {0.f,12.f})
    for (Pose pose : {drawing,up}) for (bool sent : {false,true}) {
        DrawSync sync;
        sync.step(t.item,down,belt,{},0);
        int first=-1;
        for (int f=0; f<static_cast<int>(t.samples.size()); ++f) {
            if (f>t.marker-8 && f<t.marker+end) continue;
            auto sample=t.samples[f];
            sample.distanceSq+=offset*offset;
            // Зайва рання подія та справжній маркер після паузи в оновленнях.
            const bool marker=f==0 || (sent && f==t.marker+end);
            auto v=sync.step(t.item,pose,hand,sample,f*1000/60,marker);
            checkModels(v, f % 2 == 0);
            assert(!sync.fallback);
            if (v.inHand==t.item && first<0) first=f;
            if (first>=0) assert(v.inHand==t.item);
        }
        assert(first>=t.marker+end && first<=(sent ? t.marker+end : t.marker+9));
        ++runs;
    }
    return runs;
}

// Відтворюємо траєкторії Blender, включно з передчасною зміною стану гри.
static void replay(const char* filename) {
    std::ifstream in(filename);
    assert(in);
    std::map<std::string,Trace> traces;
    std::string sex, kind;
    int frame, marker;
    float gap, angle, y;
    std::string row;
    while (std::getline(in,row)) {
        std::istringstream input(row);
        input >> sex >> kind >> frame >> marker >> gap >> angle >> y;
        assert(input);
        float z = 0;
        const auto style = input.eof() ? CarryStyle::hip : CarryStyle::back;
        if (style == CarryStyle::back) { input >> z; assert(input); }
        assert(kind=="1H" || kind=="2H");
        auto& t = traces[sex+kind];
        t.item = kind=="1H" ? Item::one : Item::two;
        t.marker = marker;
        assert(frame == static_cast<int>(t.samples.size()));
        t.samples.push_back({gap*gap, std::cos(angle * std::numbers::pi_v<float>/180.f), y,
                             GripMatch::crossing(style, t.item, z)});
    }
    assert(in.eof() && traces.size()==4);
    int runs=0, shifted=0, skipped=0;
    for (const auto& [name,t] : traces) {
        shifted+=shiftedReplay(t);
        skipped+=skippedReplay(t);
        const bool oneHanded = name.ends_with("1H");
        assert(t.samples.size() == (oneHanded ? 87u : 101u));
        for (int stride : {1,2,3,4}) for (int start=0; start<stride; ++start)
            for (bool early : {false,true}) for (auto place : {belt,hand,unknown}) {
                DrawSync sync;
                sync.step(t.item, down, belt, {}, 0);
                int first=-1;
                for (int f=start; f<static_cast<int>(t.samples.size()); f+=stride) {
                    auto v=sync.step(t.item, early ? up : drawing, place, t.samples[f], f*1000/60);
                    checkModels(v, f % 2 == 0);
                    assert(v.hideNative && !sync.fallback);
                    if (v.inHand==t.item && first<0) first=f;
                    if (first>=0) assert(v.inHand==t.item);
                }
                assert(first>=t.marker && first<=t.marker+stride);
                if (stride==1) assert(first==t.marker);
                ++runs;
            }
        std::cout << name << ": 60 Hz transfer at frame " << t.marker+1 << '\n';
    }
    std::cout << runs << " draw replays OK (60/30/20/15 Hz) " << filename << '\n';
    std::cout << shifted << " offset replays OK with and without weaponDraw\n";
    std::cout << skipped << " skipped-contact replays OK with and without weaponDraw\n";
}

int main(int argc, char** argv) {
    cameraRegression();
    regression(Item::one);
    regression(Item::two);
    std::cout << "Draw sync OK: early attach, missed pose, cancellation, switch, pause, fallback\n";
    if (argc==2) replay(argv[1]);
}
