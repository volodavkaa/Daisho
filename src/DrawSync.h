#pragma once
#include "Controller.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace daisho {
// Похибка між прив'язкою в руці та посадкою відповідної катани.
// Порівнюємо початок і орієнтацію систем координат у масштабі таза.
struct GripMatch {
    float distanceSq = std::numeric_limits<float>::infinity();
    float cosine = -1.f;
    float along = 0.f;  // Y у просторі піхов. Від'ємне значення з боку руків'я.

    float score() const {
        if (!std::isfinite(distanceSq) || !std::isfinite(cosine) || distanceSq < 0)
            return std::numeric_limits<float>::infinity();
        return distanceSq + 400.f * (1.f - std::clamp(cosine, -1.f, 1.f));
    }
};

class DrawSync {
    Item item = Item::none;
    Pose previous = Pose::down;
    bool holding = false;
    float best = 100.f;
    std::int64_t lastSample = 0;
    std::int64_t elapsed = 0;

public:
    bool fallback = false;

    // kDrawn інколи надходить раніше за захват. Не дозволяємо другій G
    // почати повернення катани, поки її ще видно в піхвах.
    bool waitingForGrip(Item right, Pose pose) const {
        return pose == Pose::up && member(right) && item == right && !holding;
    }

    Visibility step(Item right, Pose pose, Attachment native, GripMatch grip, std::int64_t now) {
        fallback = false;
        if (!member(right)) {
            *this = {};
            return {false, Item::none};
        }
        if (right != item) {
            *this = {};
            item = right;
            // Завантаження збереження з уже оголеною катаною.
            holding = pose == Pose::up || pose == Pose::lowering;
            lastSample = now;
        }
        if (pose == Pose::down) {
            holding = false;
            best = 100.f;
            elapsed = 0;
        } else if (pose == Pose::lowering) {
            // При скасуванні до захвату катана лишається на поясі.
            if (native == Attachment::belt) holding = false;
            best = 100.f;
            elapsed = 0;
        } else if (!holding) {
            // partClone може опинитися під WEAPON ще до початку руху руки.
            // Після захвату не перемикаємося назад через перебудову partClone.
            if (previous == Pose::drawing || previous == Pose::up)
                elapsed += std::clamp<std::int64_t>(now - lastSample, 0, 100);
            const float error = grip.score();
            if (std::isfinite(error)) {
                // На низькій частоті кадрів точний збіг можна пропустити.
                // Тоді передаємо модель, щойно кисть відходить від руків'я.
                const bool leaving = grip.distanceSq <= 1.5f*1.5f && grip.cosine >= .996f && grip.along < -.65f;
                holding = error < .5f || leaving || (best < 100.f && error > best + std::max(.5f, best*.1f));
                best = std::min(best, error);
            }
            // Для сторонніх кліпів без контакту з E та пропущених оновлень.
            // Сам час не може показати катану в незавершеному стані drawing.
            if (!holding && pose == Pose::up && elapsed >= 1100) {
                holding = true;
                fallback = true;
            }
        }
        previous = pose;
        lastSample = now;
        return {true, holding ? right : Item::none};
    }
};
}
