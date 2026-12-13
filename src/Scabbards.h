#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include <string_view>

namespace daisho {
// Окремий негайний огляд на зміні стану, решта лише за таймером.
struct ScanWindow {
    std::int64_t fastUntil{}, next{};
    std::vector<std::uintptr_t> children;
    // Після EquipObject гра інколи приєднує Scb із запізненням.
    // Звіряємо прямі дочірні об'єкти кріплень без обходу геометрії.
    template<class Mounts>
    bool mountsChanged(const Mounts& mounts) {
        std::size_t index{};
        bool changed = false;
        for (const auto& node : mounts) {
            auto* mount = node ? node->AsNode() : nullptr;
            if (!mount) continue;
            for (const auto& child : mount->GetChildren()) {
                auto key = reinterpret_cast<std::uintptr_t>(child.get());
                if (index == children.size()) {
                    children.push_back(key);
                    changed = true;
                } else if (children[index] != key) {
                    children[index] = key;
                    changed = true;
                }
                ++index;
            }
        }
        if (index == children.size()) return changed;
        children.resize(index);
        return true;
    }
    void wake(std::int64_t now) { fastUntil = now + 400; }
    bool active(std::int64_t now) const { return now < fastUntil; }
    bool due(std::int64_t now, bool moving, bool changed = false, bool attached = false) {
        if (moving || changed) wake(now);
        if (!changed && !attached && now < next) return false;
        next = active(now) ? std::min(now + 33, fastUntil) : now + 500;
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

// Під час клонування Scb рушій може створити інший rendererData.
// Зберігаємо лише відбиток шляху текстури, без вказівника на матеріал.
inline std::uint64_t textureKey(std::string_view path) {
    if (path.empty()) return 0;
    std::uint64_t value = 14695981039346656037ULL;
    for (unsigned char c : path) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c == '/') c = '\\';
        value = (value ^ c) * 1099511628211ULL;
    }
    return value;
}

inline bool isScabbard(std::string_view name) {
    return name == "Scb" || name == "SCB" || name == "scb" || name == "ScbLeft" ||
           name.starts_with("Scb:") || name.starts_with("Scb ") || name == "Scabbard";
}

inline bool isMount(std::string_view name) {
    return name.starts_with("WeaponSword") || name.starts_with("WeaponBack") ||
           name.starts_with("WeaponGreatSword") || name.starts_with("WeaponTwoHand");
}

// Еталони читаємо з обох Scb під час складання пояса. Світова позиція
// змінюється анімацією, тому звіряємо локальні межі самої геометрії.
struct ShapeKey {
    const void* mesh{};
    std::uint16_t vertices{}, triangles{};
    float x{}, y{}, z{}, radius{};

    std::uint64_t diffuse{};

    bool matches(const ShapeKey& other, bool detached = false) const {
        if (!vertices || !triangles || vertices != other.vertices || triangles != other.triangles)
            return false;
        const bool textured = diffuse && other.diffuse;
        if (textured && diffuse != other.diffuse) return false;
        if (mesh && mesh == other.mesh) return true;
        // На невідомому кріпленні самого збігу розмірів недостатньо.
        if (!textured && (detached || (mesh && other.mesh))) return false;
        return radius > 0 && std::abs(radius - other.radius) < .001f &&
            std::abs(x - other.x) < .001f && std::abs(y - other.y) < .001f &&
            std::abs(z - other.z) < .001f;
    }
};

// Огляд назв у дереві виконується окремо від частих перевірок спорядження.
// Кешуємо всі кріплення, включно з однойменними, та відокремлені Scb.
template<class Object, class Ref>
class Scabbards {
    struct Entry {
        Ref object;
        bool seen;
    };
    std::vector<Entry> hidden;

    std::vector<Ref> loose;
    Object* belt{};
    Object* grip{};

    bool excluded(Object* obj) const {
        return !obj || obj == belt || obj == grip || obj->name == "Daisho_Belt" ||
               obj->name == "Daisho_Back" || obj->name == "Daisho_Grip";
    }

    template<class Skip>
    void find(Object* obj, const Skip& skip) {
        if (excluded(obj) || skip(obj)) return;
        if (isScabbard(obj->name)) {
            loose.emplace_back(obj);
            return;
        }
        if (auto* node = obj->AsNode()) {
            if (isMount(obj->name)) {
                mounts.emplace_back(obj);
                return;
            }
            for (const auto& child : node->GetChildren()) find(child.get(), skip);
        }
    }

    struct NoSkip {
        bool operator()(Object*) const { return false; }
    };

    template<class Read, class Skip>
    void visit(Object* obj, const Read& read, const Skip& skip, bool inside = true, bool detached = false) {
        if (excluded(obj) || skip(obj)) return;
        inside = inside || isScabbard(obj->name);
        if (auto* node = obj->AsNode()) {
            for (const auto& child : node->GetChildren())
                visit(child.get(), read, skip, inside, detached);
            return;
        }
        if (!inside && !obj->name.empty()) return;
        const auto key = read(obj);
        if (std::none_of(keys.begin(), keys.end(), [&](const ShapeKey& ref){ return ref.matches(key, detached || !inside); })) return;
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
    std::vector<Ref> mounts;

    template<class Skip>
    void discover(Object* root, Object* ownBelt, Object* ownGrip, const Skip& skip) {
        belt = ownBelt;
        grip = ownGrip;
        mounts.clear();
        loose.clear();
        find(root, skip);
    }

    template<class Output>
    void describe(const Output& output) const {
        for (const auto& h : hidden) output(h.object.get());
    }
    std::size_t count() const { return hidden.size(); }

    template<class Parts, class Mounts, class Read, class Skip = NoSkip>
    void scan(const Parts& parts, const Mounts& anchors, const Read& read, bool changing = false, const Skip& skip = {}) {
        for (auto& entry : hidden) entry.seen = false;
        for (const auto& part : parts) visit(part.get(), read, skip);
        for (const auto& mount : anchors) {
            auto* node = mount ? mount->AsNode() : nullptr;
            if (!node) continue;
            for (const auto& child : node->GetChildren()) visit(child.get(), read, skip, false);
        }
        for (const auto& ref : loose) visit(ref.get(), read, skip, true, true);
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
        mounts.clear();
        loose.clear();
        belt = grip = nullptr;
    }
};
}
