#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace daisho {
// Поза зміною спорядження повний обхід потрібен тільки для пізніх оновлень 3D.
struct ScanWindow {
    std::int64_t fastUntil{}, nextIdle{};

    void wake(std::int64_t now) { fastUntil = now + 400; }
    bool active(std::int64_t now) const { return now < fastUntil; }
    bool due(std::int64_t now, bool changing) {
        if (changing) wake(now);
        if (active(now)) {
            nextIdle = fastUntil;
            return true;
        }
        if (now < nextIdle) return false;
        nextIdle = now + 200;
        return true;
    }
};

// Старий і новий partClone можуть одночасно бути в дереві.
// Видимість оригіналу відновлюємо після заміни або зняття комплекту.
template<class Object, class Ref>
class NativeCopies {
    std::vector<Ref> hidden;
public:
    void hide(Object* obj) {
        if (!obj || obj->GetAppCulled()) return;
        if (std::none_of(hidden.begin(), hidden.end(), [obj](const Ref& p) { return p.get() == obj; }))
            hidden.emplace_back(obj);
        obj->SetAppCulled(true);
    }

    void update(Object* current, bool hideCurrent, bool switching) {
        std::erase_if(hidden, [&](const Ref& p) {
            const bool keep = p.get() == current ? hideCurrent : switching;
            p->SetAppCulled(keep);
            return !keep;
        });
        if (hideCurrent) hide(current);
    }

    void clear() { update(nullptr, false, false); }
};

// Еталони читаємо з обох Scb під час складання пояса. Світова позиція
// змінюється анімацією, тому звіряємо локальні межі самої геометрії.
struct ShapeKey {
    const void* mesh{};
    std::uint16_t vertices{}, triangles{};
    float x{}, y{}, z{}, radius{};

    bool matches(const ShapeKey& other) const {
        if (!vertices || !triangles || vertices != other.vertices || triangles != other.triangles)
            return false;
        if (mesh && mesh == other.mesh) return true;
        return radius > 0 && std::abs(radius - other.radius) < .001f &&
            std::abs(x - other.x) < .001f && std::abs(y - other.y) < .001f &&
            std::abs(z - other.z) < .001f;
    }
};

// Skyrim може перенести Scb за межі partClone. Не змінюємо весь вузол
// кріплення та не заходимо у власну гілку Daisho_Belt.
template<class Object, class Ref>
class Scabbards {
    struct Entry {
        Ref object;
        bool seen;
    };
    std::vector<Entry> hidden;

    template<class Read>
    void visit(Object* obj, Object* belt, const Read& read) {
        if (!obj || obj == belt) return;
        if (auto* node = obj->AsNode()) {
            for (const auto& child : node->GetChildren())
                visit(child.get(), belt, read);
            return;
        }
        const auto key = read(obj);
        if (std::none_of(keys.begin(), keys.end(), [&](const ShapeKey& ref){ return ref.matches(key); })) return;
        auto it = std::find_if(hidden.begin(), hidden.end(),
            [obj](const Entry& e) { return e.object.get() == obj; });
        if (it != hidden.end()) {
            it->seen = true;
        } else if (!obj->GetAppCulled()) {
            hidden.push_back({Ref(obj), true});
            obj->SetAppCulled(true);
        }
    }

public:
    std::vector<ShapeKey> keys;
    std::size_t count() const { return hidden.size(); }

    template<class Read>
    void scan(Object* root, Object* belt, const Read& read, bool changing = false) {
        for (auto& entry : hidden) entry.seen = false;
        visit(root, belt, read);
        // Між двома кріпленнями форма може на мить зникнути з дерева.
        // Не відкривати її до закінчення зміни або зняття комплекту.
        if (changing) return;
        std::erase_if(hidden, [](const Entry& entry) {
            if (!entry.seen) entry.object->SetAppCulled(false);
            return !entry.seen;
        });
    }

    void maintain() {
        for (auto& entry : hidden)
            if (!entry.object->GetAppCulled()) entry.object->SetAppCulled(true);
    }

    void clear() {
        for (auto& entry : hidden) entry.object->SetAppCulled(false);
        hidden.clear();
        keys = {};
    }
};
}
