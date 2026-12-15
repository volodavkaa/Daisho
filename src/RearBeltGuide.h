#pragma once
#include "Glide.h"
#include "HipGuide.h"

namespace daisho::w3 {
// Ключі від нуля після поділу кожного циклу Arc на кадри 1–151 і 152–300.
inline constexpr int returnRate=103;
inline constexpr float keysPerSecond(int n) { return (n&1) ? float(returnRate) : 87.55f; }
inline constexpr int gripKey=43, seatKey=103;
inline constexpr float releaseKeys=27.f;
// Мінімальний час від посадки до звільнення лівої руки, округлений угору.
inline constexpr int returnDelayMs=(1000*int(releaseKeys)+returnRate-1)/returnRate;
#include "RearBeltGuide.inl"
// У W3 права рука вже в кінцевій позі на ключі 136 з 151.
inline constexpr glide::MotionSet set{tracks,armPoses,keysPerSecond,releaseKeys,16,400,.25f};
static_assert([] {
    if (std::size(tracks)!=8 || std::size(armPoses)!=8 || std::size(supportPoses)!=8)
        return false;
    for (int n=0;n<8;++n) {
        const auto& t=tracks[n];
        const bool draw=!(n&1);
        if (t.clip.keys.size()!=(draw ? 151u : 149u) ||
            t.clip.contact!=(draw ? gripKey : seatKey) ||
            t.slide.size()!=(draw ? gripKey+1u : 0u) ||
            armPoses[n].size()!=t.clip.keys.size() ||
            supportPoses[n].size()!=t.clip.keys.size()) return false;
    }
    return true;
}());

// На нерухомих ділянках обидва кріплення точно збігаються з Compact.
// Корекцію за долонею застосовуємо лише під час руху вибраної групи.
inline float supportWeight(int n, float key) {
    if (n<0 || n>=8 || !std::isfinite(key)) return 0;
    const float start=(n&1) ? 15.f : 16.f;
    const float end=(n&1) ? seatKey+releaseKeys : 120.f;
    return glide::ease(key,start,start+8)*glide::ease(key,end,end-8);
}

// Крива Ерміта з w3.py, shape(). Після Grip ще два ключі без ковзання.
inline float distanceAt(float key, bool draw, bool two) {
    struct Knot { float time, pos, rate; };
    constexpr Knot outward[]={{45,0,0},{56,.106f,.022f},{72,.782f,.036f},{87,1,0}};
    constexpr Knot inward[]={{56,1,0},{64,.927f,-.021f},{82,.288f,-.034f},
                             {94,.045f,-.006f},{103,0,0}};
    const std::span<const Knot> points=draw ? std::span<const Knot>{outward} :
                                              std::span<const Knot>{inward};
    const float full=two ? 83.5f : 70.5f;
    if (key<=points.front().time) return full*points.front().pos;
    for (unsigned i=1;i<points.size();++i) {
        const auto a=points[i-1],b=points[i];
        if (key>b.time) continue;
        const float dt=b.time-a.time,u=(key-a.time)/dt;
        return full*(a.pos+(b.pos-a.pos)*u*u*(3-2*u)+dt*u*(1-u)*(a.rate*(1-u)-b.rate*u));
    }
    return full*points.back().pos;
}

inline glide::Guide guideAt(float key, bool draw, bool two, bool fitted) {
    if (!std::isfinite(key) || key<0 || (!draw && key>seatKey)) return {};
    // Вага змінюється за межами ковзання. Перехід до WEAPON не відхиляє
    // модель від напрямної між Grip і Clear або між Align і Seat.
    const float weight=draw ? glide::ease(key,89,87) : glide::ease(key,54,56);
    if (weight<=0) return {};
    return glide::railAt(distanceAt(key,draw,two),two,fitted,weight);
}

inline glide::Guide guideFor(Item item, Pose motion, Pose pose, Attachment attachment,
                             float key, bool inHand, bool fitted) {
    if (!member(item) || (motion!=Pose::drawing && motion!=Pose::lowering)) return {};
    const bool draw=motion==Pose::drawing;
    if (inHand) {
        if (attachment!=Attachment::hand || (!draw && pose==Pose::up)) return {};
    } else if (!draw || attachment!=Attachment::belt) return {};
    return guideAt(key,draw,item==Item::two,fitted);
}
}
