#pragma once
#include "Controller.h"
#include "Pairs.h"
#include <algorithm>
#include <atomic>
#include <optional>

namespace daisho {
// Події спорядження можуть приходити з іншого потоку. Лише tick працює
// з моделями. Запит, що надійшов після take(), лишається на наступний кадр.
class PendingRefresh {
    std::atomic_bool pending{false};
public:
    void request() { pending.store(true); }
    bool take() { return pending.exchange(false); }
};

// У паузі події вводу можуть взагалі не приходити. Один пропущений
// проміжок не має вичерпати час на всю зміну спорядження.
class ActiveClock {
    std::optional<std::int64_t> last;
    std::int64_t ms{};
public:
    void pause() { last.reset(); }
    std::int64_t now() const { return ms; }
    std::int64_t advance(std::int64_t wall) {
        if (last) ms += std::clamp<std::int64_t>(wall - *last, 0, 250);
        last = wall;
        return ms;
    }
};

struct Frame {
    std::uint32_t right, left;
    Pose pose;
    std::int64_t ms;
    bool pressed{}, closed{}, dirty{}, inputBlocked{};
    std::uint32_t menuEquip{};
};

enum class Shown { ok, unavailable, badModel };

// Весь шлях від опитування слотів до команди спільний для DLL та тестів.
// Реєстр незмінний після init. Посилання на пари живуть стільки ж, скільки він.
template<class Weapon>
class Session {
    struct Retry {
        std::int64_t at{};
        int delay = 500;
        void postpone(std::int64_t now) {
            at = now + delay;
            delay = std::min(delay * 2, 30000);
        }
    };
public:
    using Pair = typename Registry<Weapon>::Pair;
    Registry<Weapon> catalog;
    const Pair* active{};
    Controller control;
private:
    std::unordered_map<const Pair*, Retry> failures;
    std::int64_t checkAt{}, skeletonRetry{};
    std::uint32_t observed{};
    std::uint32_t lastRight{}, menuTarget{};
    std::uint32_t queuedRight{};
    std::int64_t queuedUntil{};

public:
    bool queued() const { return queuedRight != 0; }

    template<class View>
    void clear(View& view) {
        if (active) view.clear();
        active = nullptr;
        control = {};
        queuedRight = 0;
        observed = 0;
        lastRight = menuTarget = 0;
        checkAt = 0;
    }
    template<class View>
    void load(View& view) {
        clear(view);
        failures.clear();
        skeletonRetry = 0;
    }

    template<class View, class Owned>
    Action step(const Frame& f, View& view, Owned owns) {
        auto cancel = [&] {
            clear(view);
            return Action::none;
        };
        const bool empty = !f.right || f.right == unarmed;
        const bool recovery = active && (f.closed || control.phase == Phase::recovering);
        const bool switching = active && !recovery && control.phase == Phase::equipping;
        const bool between = empty && (recovery || switching);
        if (!between && !catalog.contains(f.right)) return cancel();
        if (f.inputBlocked && !recovery) return cancel();
        if (!active && f.left && f.left != unarmed && f.left != f.right) return cancel();
        if (f.ms < skeletonRetry) return Action::none;

        // Саме відкриття меню не змінює пару. Пам'ятаємо останній непорожній
        // слот, якщо права рука оновиться через кілька кадрів після закриття.
        if (f.closed) menuTarget = f.menuEquip;
        const bool manual = active && !empty && (recovery || control.phase == Phase::idle) &&
                            (menuTarget == f.right || (lastRight && lastRight != f.right));
        if (!empty && (manual || !recovery)) menuTarget = 0;
        if (f.closed || f.inputBlocked || queuedRight != f.right || f.ms >= queuedUntil)
            queuedRight = 0;
        const bool stable = f.pose == Pose::down || f.pose == Pose::up;
        const bool dispatch = queued() && control.phase == Phase::idle && stable &&
                              !view.waitingForGrip(control.selected, f.pose);
        const bool beforeEquip = control.phase == Phase::lowering && f.pose == Pose::down;
        bool pressed = f.pressed;
        bool rescan = manual || f.dirty || f.closed || f.right != observed || f.pressed || beforeEquip ||
                      dispatch || control.retryDue(f.ms) || f.ms >= checkAt;
        for (;;) {
            if (rescan) {
                auto available = [&](const Pair& pair) {
                    auto it = failures.find(&pair);
                    return it == failures.end() || f.ms >= it->second.at;
                };
                auto* next = catalog.select(f.right, manual ? nullptr : active, between, owns, available);
                if (next != active) {
                    clear(view);
                    active = next;
                }
                observed = f.right;
                if (!empty) lastRight = f.right;
                checkAt = f.ms + (active ? 3000 : 1000);
                if (!active) {
                    for (const auto& [pair, retry] : failures)
                        if (retry.at > f.ms) checkAt = std::min(checkAt, retry.at);
                }
            }
            if (!active) return Action::none;
            auto* const* w = active->weapons;
            const auto hands = readHands(f.right, f.left, w[0]->GetFormID(), w[1]->GetFormID());

            // При переході 1H ↔ 2H ліва рука може оновитися раніше
            // або пізніше правої. Чекаємо лише на 2H поточної пари.
            if (!hands.freeLeft && !recovery) {
                if (switching && f.ms < control.deadline && f.left == w[1]->GetFormID()) {
                    if (empty || hands.right == control.selected || control.selected == Item::two)
                        control.motionStarted = true;
                    return Action::none;
                }
                return cancel();
            }
            // Одне натискання для поточної пари. Поки триває власне перемикання,
            // повторні натискання не ставлять у чергу зворотну зміну.
            const bool canQueue = control.phase == Phase::idle || control.phase == Phase::off || recovery;
            if (pressed && canQueue && !queued() && !f.inputBlocked && hands.freeLeft && member(hands.right)) {
                queuedRight = f.right;
                queuedUntil = f.ms + 2500;
            }
            pressed = false;  // Не передавати ввід запасній парі після помилки моделі.
            const bool key = queued() && !f.closed && control.phase == Phase::idle &&
                             control.selected == hands.right && stable && !view.waitingForGrip(hands.right, f.pose);
            const bool starting = control.phase == Phase::off;
            const auto action = control.step({true, true, hands.freeLeft && !f.inputBlocked,
                                              key, hands.right, f.pose, f.ms, f.closed});
            if (key && (action == Action::lower || action == Action::equip)) queuedRight = 0;
            if (action == Action::stop || control.phase == Phase::off || control.phase == Phase::blocked)
                return cancel();
            if (control.phase == Phase::recovering) return Action::none;

            auto status = view.show(*active, hands.right, f.pose, f.ms, control.phase != Phase::idle);
            if (status == Shown::ok) {
                failures.erase(active);
                return starting ? Action::none : action;
            }
            if (status == Shown::unavailable) {
                skeletonRetry = f.ms + 500;
                view.failed(*active, 500);
                return cancel();
            }
            auto& retry = failures[active];
            retry.postpone(f.ms);
            view.failed(*active, retry.at - f.ms);
            clear(view);
            if (empty) return Action::none;
            // Несправний патч виключено з наступного вибору вже в цьому кадрі.
            rescan = true;
        }
    }
};
}
