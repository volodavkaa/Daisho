#pragma once
#include "Controller.h"
#include <algorithm>
#include <cmath>
#include <span>

namespace daisho::rear {
// Локальний простір NPC Spine1. Кватерніони xyzw в одній півсфері.
struct Mount {
    float position[3]{};
    float rotation[4]{0,0,0,1};

    bool moved() const {
        return rotation[0] != 0 || rotation[1] != 0 || rotation[2] != 0 ||
               position[0] != 0 || position[1] != 0 || position[2] != 0;
    }

    void matrix(float (&r)[3][3]) const {
        const auto [x,y,z,w] = rotation;
        const float k = 2.f/(x*x+y*y+z*z+w*w);
        r[0][0] = 1-k*(y*y+z*z); r[0][1] = k*(x*y-z*w); r[0][2] = k*(x*z+y*w);
        r[1][0] = k*(x*y+z*w); r[1][1] = 1-k*(x*x+z*z); r[1][2] = k*(y*z-x*w);
        r[2][0] = k*(x*z-y*w); r[2][1] = k*(y*z+x*w); r[2][2] = 1-k*(x*x+y*y);
    }
};

struct Features {
    float v[9]; // WEAPON, зап'ясток лівої руки, напрямок Y WEAPON зі сталою вагою.
};
struct Key {
    Features pose;
    Mount mount;
};
struct Clip {
    std::span<const Key> keys;
    int contact;
};
#include "RearBeltData.inl"

struct Sample {
    Mount mount{};
    float frame = -1;
    int contact = 0;
    bool matched() const { return frame >= 0; }
    bool transferred() const { return matched() && frame + .001f >= contact; }
    Pose visualPose(Pose pose) const {
        if (matched() && !transferred()) {
            if (pose == Pose::down) return Pose::lowering;
            // На сповільненому W3 стан kDrawn може випередити маркер
            // більш ніж на 1100 мс. До захвату ще видно рух кріплення.
            if (pose == Pose::up && mount.moved()) return Pose::drawing;
        }
        return pose;
    }
    Attachment attachment(Pose visual, Attachment original) const {
        if (visual == Pose::lowering && matched() && (mount.moved() || transferred()))
            return transferred() ? Attachment::belt : Attachment::hand;
        return original;
    }
};

// Іноді між двома опитуваннями гра пропускає kDrawing або kSheathing.
// Завантаження збереження та зміна предмета такого переходу не створюють.
inline Pose edge(Item last, Pose before, Item item, Pose current) {
    if (last == item && member(item)) {
        if (before == Pose::down && current == Pose::up) return Pose::drawing;
        if (before == Pose::up && current == Pose::down) return Pose::lowering;
    }
    return current;
}

inline Sample interpolate(const Clip& clip, int index, float part, float weight) {
    const auto& a = clip.keys[index].mount;
    const auto& b = clip.keys[index+1].mount;
    Mount result;
    for (int j = 0; j < 3; ++j)
        result.position[j] = weight*std::lerp(a.position[j],b.position[j],part);
    for (int j = 0; j < 4; ++j)
        result.rotation[j] = std::lerp(result.rotation[j],std::lerp(a.rotation[j],b.rotation[j],part),weight);
    return {result, index+part, clip.contact};
}

// Поточна поза визначає фазу незалежно від FPS, пауз і швидкості OAR.
// На кожному відрізку шукаємо проєкцію між сусідніми позами HKX.
// Немає звернень до внутрішніх структур графа або таймера відтворення.
inline Sample sample(const Clip& clip, const Features& actual, float* confidence = nullptr,
                     std::span<const Features> alternate = {}) {
    if (!alternate.empty() && alternate.size()!=clip.keys.size()) return {};
    float best = 100.f;
    int index = -1;
    float part = 0.f;
    for (int i = 0; i+1 < static_cast<int>(clip.keys.size()); ++i) {
        const auto& a = (alternate.empty() ? clip.keys[i].pose : alternate[i]).v;
        const auto& b = (alternate.empty() ? clip.keys[i+1].pose : alternate[i+1]).v;
        float length = 0, projection = 0;
        for (int j = 0; j < 9; ++j) {
            if (j >= 3 && j < 6) continue;
            const float d = b[j] - a[j];
            length += d*d;
            projection += d*(actual.v[j]-a[j]);
        }
        const float t = length > .000001f ? std::clamp(projection/length,0.f,1.f) : 0.f;
        float distance = 0, left = 0;
        for (int j = 0; j < 9; ++j) {
            const float error = actual.v[j] - (a[j] + (b[j]-a[j])*t);
            if (j >= 3 && j < 6) left += error*error;
            else distance += error*error;
        }
        // Інші шари графа змінюють ліву руку незалежно від WEAPON.
        // Вона розрізняє близькі пози, але не скидає всю пару на пояс.
        distance += std::min(left*.04f,1.f);
        if (distance < best) {
            best = distance;
            index = i;
            part = t;
        }
    }
    if (index < 0) return {};
    // Поступово прибираємо поправку, якщо інший мод підміняє рух.
    const float weight = std::min(1.f,(100.f-best)/64.f);
    if (confidence) *confidence=weight;
    return interpolate(clip,index,part,weight);
}

class Tracker {
    Item active = Item::none;
    Pose direction = Pose::down;
    std::int64_t since{};
    std::int64_t lastMatch{};
    Sample previous{};
    bool moving{};
    bool finished{};
public:
    bool busy(Item item) const { return moving && item == active; }
    bool tracking() const { return member(active) && !finished; }

    Sample step(Item item, Pose pose, bool female, std::int64_t now, const Features* actual,
                bool drawMarker = false) {
        const bool transition = pose == Pose::drawing || pose == Pose::lowering;
        if (!member(item) || (!transition && (!tracking() || item != active ||
            (direction == Pose::drawing ? pose != Pose::up : pose != Pose::down)))) {
            *this = {};
            return {};
        }
        if (transition && (item != active || direction != pose)) {
            active = item;
            direction = pose;
            since = now;
            previous = {};
            finished = moving = false;
        }
        // Таймаут лише страхує від завислого графа після переривання.
        if (!actual || finished || now < since || now - since > 4500) {
            moving = false;
            finished = true;
            return {};
        }
        const auto& clip = clips[4*int(female) + 2*int(item == Item::two) + int(direction == Pose::lowering)];
        for (const float v : actual->v) {
            if (!std::isfinite(v)) {
                previous = {};
                moving = false;
                return {};
            }
        }
        auto point = sample(clip,*actual);
        // Під час змішування кліпів weaponDraw інколи приходить на позі
        // за межами пошуку. Перевіряємо положення та напрямок WEAPON.
        if (drawMarker && direction == Pose::drawing && !point.matched()) {
            const auto& key = clip.keys[clip.contact];
            float gap = 0, dot = 0;
            for (int j=0; j<3; ++j) {
                const float d = key.pose.v[j]-actual->v[j];
                gap += d*d;
                dot += key.pose.v[j+6]*actual->v[j+6];
            }
            if (gap <= 18.f*18.f && dot >= 50.f)
                point = {key.mount, static_cast<float>(clip.contact), clip.contact};
        }
        // Короткий пропуск або відкат на попередню позу не має повертати
        // кріплення в нуль. Повторна видача зразка не подовжує його життя.
        if (previous.mount.moved() && now-lastMatch <= 75 &&
            (!point.matched() || point.frame+.01f < previous.frame))
            return previous;
        previous = point;
        lastMatch = now;
        moving = point.mount.moved();
        if (!moving && (point.transferred() || (!transition && !point.matched() && now-since > 700)))
            finished = true;
        return point;
    }
};
}
