#pragma once
#include "Controller.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace daisho {
// Похибка між прив'язкою в руці та посадкою відповідної катани.
// Порівнюємо початок і орієнтацію систем координат у масштабі кріплення.
struct GripMatch {
    float distanceSq = std::numeric_limits<float>::infinity();
    float cosine = -1.f;
    float along = 0.f;  // Y у просторі піхов. Від'ємне значення з боку руків'я.
    float across = 0.f; // Для R2 змінює знак при проходженні кисті через точку захвату.

    static float crossing(CarryStyle style, Item item, float z) {
        return style == CarryStyle::back ? (item == Item::one ? z : -z) : 0.f;
    }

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
    float best = std::numeric_limits<float>::infinity();
    float bestAlong{};
    float bestAcross{};
    bool approaching{};
    bool retryMarker{};
    std::int64_t lastSample = 0;
    std::int64_t elapsed = 0;

    void resetApproach() {
        best = std::numeric_limits<float>::infinity();
        bestAcross = 0.f;
        approaching = retryMarker = false;
        elapsed = 0;
    }

public:
    bool fallback = false;
    bool usedMarker = false;
    std::int64_t elapsedMs() const { return elapsed; }
    float closestScore() const { return best; }
    bool onBelt(Item right) const { return member(right) && item == right && !holding; }

    // kDrawn інколи надходить раніше за захват. Не дозволяємо другій G
    // почати повернення катани, поки її ще видно в піхвах.
    bool waitingForGrip(Item right, Pose pose) const {
        return pose == Pose::up && onBelt(right);
    }

    Visibility step(Item right, Pose pose, Attachment native, GripMatch grip, std::int64_t now,
                    bool weaponDraw = false, Attachment animated = Attachment::unknown, bool movingHip = false) {
        fallback = usedMarker = false;
        if (!member(right)) {
            *this = {};
            return {false, Item::none};
        }
        if (right != item) {
            *this = {};
            weaponDraw = false;
            item = right;
            // Завантаження збереження з уже оголеною катаною.
            holding = pose == Pose::up || pose == Pose::lowering;
            lastSample = now;
        }
        if (movingHip) {
            // Хода змінює відстань від кисті до нерухомих піхов.
            // Не вгадуємо контакт за цією відстанню або часом. Якщо
            // маркер загублено, остаточне рішення залишається за грою.
            if (pose==Pose::down) holding=false;
            else if (pose==Pose::up) holding=true;
            else if (pose==Pose::lowering && native==Attachment::belt) holding=false;
            else if (pose==Pose::drawing && weaponDraw && previous==Pose::drawing)
                holding=usedMarker=true;
            resetApproach();
        } else if (animated != Attachment::unknown) {
            // Зміна напряму до контакту не означає, що попередній рух
            // завершився. Даємо Glide перемістити модель тільки в напрямку
            // поточного руху. Для стабільного стану враховуємо скасування.
            if (pose==Pose::drawing) holding |= animated==Attachment::hand;
            else if (pose==Pose::lowering) holding &= animated!=Attachment::belt;
            else holding = animated==Attachment::hand;
            resetApproach();
        } else if (pose == Pose::down) {
            holding = false;
            resetApproach();
        } else if (pose == Pose::lowering) {
            // При скасуванні до захвату катана лишається на поясі.
            if (native == Attachment::belt) holding = false;
            resetApproach();
        } else if (!holding) {
            // partClone може опинитися під WEAPON ще до початку руху руки.
            // Після захвату не перемикаємося назад через перебудову partClone.
            if (previous == Pose::drawing || previous == Pose::up)
                elapsed += std::clamp<std::int64_t>(now - lastSample, 0, 100);
            const float error = grip.score();
            // Маркер приходить з кліпу третьої особи. Якщо саме цей кадр
            // втратив трансформацію, дозволяємо ще один найближчий зразок.
            const bool marker = weaponDraw || (retryMarker && now - lastSample <= 100);
            retryMarker = weaponDraw && !std::isfinite(error);
            if (std::isfinite(error)) {
                // Ранній weaponDraw з іншого кліпу не переносить модель до
                // опущеної кисті. Для змішаної пози допускаємо похибку вузлів.
                usedMarker = marker && grip.distanceSq <= 18.f*18.f && grip.cosine >= .5f;
                // На низькій частоті кадрів точний збіг можна пропустити.
                // Тоді передаємо модель, щойно кисть відходить від руків'я.
                const bool leaving = grip.distanceSq <= 1.5f*1.5f && grip.cosine >= .996f && grip.along < -.65f;
                const bool passed = best < 100.f && error > best + std::max(.5f, best*.1f);
                // У R2 з обох боків захвату Y від'ємний. За пропуску кадру
                // шукаємо перехід через площину руків'я лише поблизу правильної пози.
                const bool crossed = best < 250.f && bestAcross < -.1f && grip.across > .1f &&
                                     grip.distanceSq <= 14.f*14.f && grip.cosine >= .995f && grip.along < -.25f;
                // Без події й при більшому зміщенні потрібні і попереднє
                // наближення, і відхід уздовж осі піхов після мінімуму.
                const bool shifted = approaching && best >= 100.f && grip.distanceSq <= 24.f*24.f &&
                                     grip.cosine >= .3f &&
                                     grip.along < bestAlong - .65f && error > best + 1.f;
                holding = usedMarker || error < .5f || leaving || passed || crossed || shifted;
                if (error < best) {
                    approaching = std::isfinite(best) && error < 324.f && grip.cosine >= .82f;
                    best = error;
                    bestAlong = grip.along;
                    bestAcross = grip.across;
                }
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
