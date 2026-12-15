#pragma once
#include "HipGuide.h"
#include "HipSupport.h"

namespace daisho::r2 {
#include "BackCatchData.inl"
#include "BackReturnData.inl"

// Фаза від обох кистей у просторі Spine2. До зустрічі з руків’ям
// WEAPON не є положенням видимої катани. Групи з піхвами нерухомі.
constexpr int lift=49;
struct Path {
    std::span<const rear::Features> poses;
    std::span<const rear::Mount> rail, weapon;
    int caught;
};
inline constexpr Path paths[]={
    {pose0,path0,weapon0,148},{pose1,path1,weapon1,157},
    {pose2,path2,weapon2,148},{pose3,path3,weapon3,157}
};
inline constexpr const Path& path(Item item,bool female) {
    return paths[2*int(female)+int(item==Item::two)];
}
static_assert([]{
    for (int i=0;i<4;++i) {
        auto& p=paths[i];
        if (p.poses.size()!=(i%2 ? 248 : 227) || p.rail.size()!=p.caught+37 ||
            p.rail.size()!=p.weapon.size()) return false;
    }
    return true;
}());

// Вкладання Pauldron має свій темп і свою траєкторію. Нульовий
// ключ відповідає WEAPON, останній ключ rail — нерухомим піхвам.
struct ReturnPath {
    std::span<const rear::Features> poses;
    std::span<const rear::Mount> rail, weapon;
    int air;
    constexpr int seat() const { return int(rail.size())-1; }
};
inline constexpr ReturnPath returns[]={
    {returnPose0,returnRail0,returnWeapon0,68},{returnPose1,returnRail1,returnWeapon1,74},
    {returnPose2,returnRail2,returnWeapon2,68},{returnPose3,returnRail3,returnWeapon3,74}
};
inline constexpr const ReturnPath& returning(Item item,bool female) {
    return returns[2*int(female)+int(item==Item::two)];
}
static_assert([]{
    for (int i=0;i<4;++i) {
        auto& p=returns[i];
        if (p.poses.size()!=(i%2 ? 248 : 234) || p.seat()!=(i%2 ? 204 : 190) ||
            p.weapon.size()!=(i%2 ? 127 : 116)) return false;
    }
    return true;
}());

// Спільний трекер W3 та R2. Тут піхви нерухомі в просторі Spine2.
inline constexpr rear::Key fixed[248]{};
inline constexpr rear::Mount seated[lift+1]{};
constexpr glide::Track track(const Path& p) {
    return {{std::span{fixed}.first(p.poses.size()),lift},seated};
}
constexpr glide::Track track(const ReturnPath& p) {
    return {{std::span{fixed}.first(p.poses.size()),p.seat()},{}};
}
inline constexpr glide::Track tracks[]={track(paths[0]),track(returns[0]),track(paths[1]),track(returns[1]),
                                        track(paths[2]),track(returns[2]),track(paths[3]),track(returns[3])};
inline constexpr std::span<const rear::Features> upper[]={
    pose0,returnPose0,pose1,returnPose1,pose2,returnPose2,pose3,returnPose3
};
// У 2H повертаємо модель за всіма ключами сцени, по два на кожен крок HKX.
inline constexpr float frequency(int id) {
    return !(id&1) ? 100.f : (id&2) ? 136.f : 180.f;
}
inline constexpr glide::MotionSet set{tracks,upper,frequency,10.f,24,360,.04f,true};

struct Placement {
    rear::Mount slide, correction;
    float shift{};
    bool active{};
};

inline Placement interpolateRail(std::span<const rear::Mount> rail, float key) {
    const auto i=int(key);
    Placement result{};
    result.active=true;
    for (int j=0;j<3;++j)
        result.slide.position[j]=std::lerp(rail[i].position[j],rail[i+1].position[j],key-i);
    for (int j=0;j<4;++j)
        result.slide.rotation[j]=std::lerp(rail[i].rotation[j],rail[i+1].rotation[j],key-i);
    return result;
}

inline Placement place(const Path& p, float key, const glide::SupportPose& actual) {
    if (!std::isfinite(key) || key<lift || key>=float(p.rail.size()-1)) return {};
    auto result=interpolateRail(p.rail,key);
    // До виходу модель залишається на дузі піхов. Перед зустріччю
    // зміщуємо кінець траєкторії разом з фактичною позою WEAPON.
    // У момент передачі останній ключ точно відповідає WEAPON.
    const auto weight=glide::ease(key,float(p.caught-14),float(p.caught));
    result.correction=glide::supportAt(p.weapon,key,actual,result.shift,weight);
    return result;
}

inline Placement place(const ReturnPath& p, float key, const glide::SupportPose& actual) {
    if (!std::isfinite(key) || key<0.f || key>float(p.poses.size()-1)) return {};
    // Запізніла подія рушія не повертає вже вкладену модель на кисть.
    if (key>=p.seat()) return {{},{},0.f,true};
    auto result=interpolateRail(p.rail,key);
    // На підйомі враховуємо рух руки від ходи. До входу в піхви
    // плавно повертаємося до траєкторії відносно спини.
    const auto weight=1.f-glide::ease(key,float(p.air),float(p.weapon.size()-1));
    result.correction=glide::supportAt(p.weapon,key,actual,result.shift,weight);
    return result;
}
}
