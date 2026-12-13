#pragma once
#include <cstdint>

namespace daisho {
// one і two позначають місця на поясі (зовні та біля тіла).
enum class Item { none, one, two, other };
enum class Pose { down, drawing, up, lowering };
enum class Action { none, equip, lower, draw, ready, stop };
enum class Phase { off, idle, lowering, equipping, drawing, recovering, blocked };

struct Sample {
    bool active, ownsBoth, freeLeft, pressed;
    Item right;
    Pose pose;
    std::int64_t ms;
    bool gearMenuClosed = false;
};

constexpr bool member(Item i) { return i == Item::one || i == Item::two; }
constexpr Item other(Item i) { return i == Item::one ? Item::two : Item::one; }
enum class CarryStyle { hip, back };
constexpr CarryStyle requestedStyle(float value) {
    return value == 1.f ? CarryStyle::back : CarryStyle::hip;
}
// MCM змінює бажану посадку. Поточний рух і вся послідовність G
// мають завершитися з тією посадкою, з якої вони розпочалися.
constexpr CarryStyle nextStyle(CarryStyle current, CarryStyle requested, Phase phase,
                               Pose pose, bool waitingForGrip) {
    if (phase == Phase::off) return requested;
    if (phase != Phase::idle || (pose != Pose::down && pose != Pose::up) || waitingForGrip)
        return current;
    return requested;
}
constexpr int animationSignal(Item item, CarryStyle style = CarryStyle::hip) {
    if (!member(item)) return 0;
    return (style == CarryStyle::back ? 2 : 0) + (item == Item::one ? 1 : 2);
}

// Skyrim.esm, EDID Unarmed. Інші записи WEAP із тим самим типом анімації
// можуть бути справжніми предметами з модів.
constexpr std::uint32_t unarmed = 0x000001F4;
struct Hands {
    Item right;
    bool freeLeft;
};
constexpr Hands readHands(std::uint32_t right, std::uint32_t left,
                          std::uint32_t one, std::uint32_t two) {
    const Item item = !right || right == unarmed ? Item::none :
                      right == one ? Item::one : right == two ? Item::two : Item::other;
    return {item, !left || left == unarmed || (left == right && item == Item::two)};
}

enum class Attachment { unknown, belt, hand };
struct Visibility {
    bool hideNative;
    Item inHand;
};

// Вхідні дані описують фактичний стан гри. Один крок дає щонайбільше одну команду.
struct Controller {
    Phase phase = Phase::off;
    Item selected = Item::one;
    Item previous = Item::none;
    bool redraw = false;
    bool motionStarted = false;
    std::int64_t deadline = 0;
    std::int64_t settleUntil = 0;
    std::int64_t retryAt = 0;
    unsigned retries = 0;

    void beginCommand(std::int64_t now, std::int64_t timeout) {
        motionStarted = false;
        retries = 0;
        retryAt = now + 350;
        deadline = now + timeout;
    }

    bool retryDue(std::int64_t now) const {
        return !motionStarted && retries < 2 && now >= retryAt && now < deadline;
    }

    // Лише та сама команда, поки рушій ще не змінив ані позу, ані слот.
    // Не продовжуємо початковий термін очікування.
    Action retry(const Sample& s, Action action) {
        if (!retryDue(s.ms)) return Action::none;
        ++retries;
        retryAt = s.ms + 500;
        return action;
    }

    Action stop() {
        *this = {};
        phase = Phase::blocked;
        return Action::stop;
    }

    // Скасування не вимагає ще одного EquipObject або DrawWeaponMagicHands.
    // Якщо Skyrim уже прийняв команду, звіряємо результат з правою рукою.
    Action resume(Item actual, Action result = Action::none) {
        if (!member(actual)) return stop();
        *this = {};
        phase = Phase::idle;
        selected = actual;
        return result;
    }

    Action equip(const Sample& s) {
        previous = s.right;
        phase = Phase::equipping;
        beginCommand(s.ms, 3000);
        return Action::equip;
    }

    Action step(const Sample& s) {
        if (!s.active) {
            *this = {};
            return Action::none;
        }
        if (phase == Phase::blocked) return Action::none;
        if (!s.ownsBoth) return stop();
        if (s.gearMenuClosed && phase != Phase::off) {
            // Після інвентарю стара команда G втрачає чинність. При короткому
            // порожньому слоті чекаємо, не вибираючи замість гравця 1H.
            *this = {};
            phase = Phase::recovering;
            settleUntil = s.ms + 750;
        }
        if (phase == Phase::recovering) {
            if (s.right == Item::other) return stop();
            if (s.freeLeft && member(s.right)) return resume(s.right);
            return s.ms < settleUntil ? Action::none : stop();
        }
        if (phase == Phase::off) {
            if (!s.freeLeft || !member(s.right)) return Action::none;
            return resume(s.right, Action::ready);
        }
        if (!s.freeLeft || s.right == Item::other) return stop();
        if (phase == Phase::idle) {
            if (selected != s.right) return resume(s.right);
            if (!s.pressed || (s.pose != Pose::down && s.pose != Pose::up)) return Action::none;
            selected = other(s.right);
            redraw = s.pose == Pose::up;
            if (!redraw) return equip(s);
            previous = s.right;
            phase = Phase::lowering;
            beginCommand(s.ms, 6000);
            return Action::lower;
        }
        if (s.ms >= deadline) return resume(s.right);
        if (phase == Phase::lowering) {
            if (s.right != previous || s.pose == Pose::drawing ||
                (motionStarted && s.pose == Pose::up)) return resume(s.right);
            if (s.pose == Pose::lowering) motionStarted = true;
            if (s.pose == Pose::down) return equip(s);
            return retry(s, Action::lower);
        } else if (phase == Phase::equipping) {
            // Під час зміни Skyrim може на мить повідомити про порожню руку.
            if (s.right != selected) {
                if (s.right != previous && s.right != Item::none) return resume(s.right);
                if (s.pose != Pose::down) return resume(s.right);
                if (s.right == Item::none) motionStarted = true;
                return retry(s, Action::equip);
            }
            if (!redraw || s.pose == Pose::up) return resume(s.right, Action::ready);
            if (s.pose == Pose::lowering) return resume(s.right);
            phase = Phase::drawing;
            beginCommand(s.ms, 6000);
            motionStarted = s.pose == Pose::drawing;
            redraw = false;
            if (s.pose == Pose::down) return Action::draw;
        } else if (phase == Phase::drawing) {
            if (s.right != selected || s.pose == Pose::lowering ||
                (motionStarted && s.pose == Pose::down)) return resume(s.right);
            if (s.pose == Pose::drawing) motionStarted = true;
            if (s.pose == Pose::up) return resume(s.right, Action::ready);
            return retry(s, Action::draw);
        }
        return Action::none;
    }
};
}
