#include "../src/DrawSync.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <map>
#include <numbers>
#include <string>
#include <vector>

using namespace daisho;
using enum Attachment;
using enum Pose;

struct Trace {
    Item item{};
    int marker{};
    std::vector<GripMatch> samples;
};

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
}

// Відтворюємо траєкторії Blender, включно з передчасною зміною стану гри.
static void replay(const char* filename) {
    std::ifstream in(filename);
    assert(in);
    std::map<std::string,Trace> traces;
    std::string sex, kind;
    int frame, marker;
    float gap, angle, y;
    while (in >> sex >> kind >> frame >> marker >> gap >> angle >> y) {
        auto& t = traces[sex+kind];
        t.item = kind=="1H" ? Item::one : Item::two;
        t.marker = marker;
        assert(frame == static_cast<int>(t.samples.size()));
        t.samples.push_back({gap*gap, std::cos(angle * std::numbers::pi_v<float>/180.f), y});
    }
    assert(in.eof() && traces.size()==4);
    int runs=0;
    for (const auto& [name,t] : traces) {
        assert(t.samples.size() == (t.item==Item::one ? 87u : 101u));
        for (int stride : {1,2,3,4}) for (int start=0; start<stride; ++start)
            for (bool early : {false,true}) for (auto place : {belt,hand,unknown}) {
                DrawSync sync;
                sync.step(t.item, down, belt, {}, 0);
                int first=-1;
                for (int f=start; f<static_cast<int>(t.samples.size()); f+=stride) {
                    auto v=sync.step(t.item, early ? up : drawing, place, t.samples[f], f*1000/60);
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
    std::cout << runs << " Blender E draw replays OK (60/30/20/15 Hz)\n";
}

int main(int argc, char** argv) {
    regression(Item::one);
    regression(Item::two);
    std::cout << "Draw sync OK: early attach, missed pose, cancellation, switch, pause, fallback\n";
    if (argc==2) replay(argv[1]);
}
