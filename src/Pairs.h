#pragma once
#include "Controller.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace daisho {
struct FormRef {
    std::string plugin;
    std::uint32_t local{};
    bool validFor(bool light) const { return local && local <= (light ? 0xFFFu : 0xFFFFFFu); }
};
struct Patch {
    std::string file;
    FormRef one, two;
    std::string model;
    int priority{};
};
struct Settings {
    unsigned keyboard{34}; // DirectInput G
    unsigned gamepad{};
    bool debug{};
    bool glideWhileMoving{true};
    unsigned effectiveKeyboard(float saved) const {
        if (!(saved >= 1.f && saved <= 255.f)) return keyboard;
        const auto scan = static_cast<unsigned>(saved);
        return static_cast<float>(scan) == saved ? scan : keyboard;
    }
    bool matches(bool pad, unsigned code, float saved = -1.f) const {
        return code && code == (pad ? gamepad : effectiveKeyboard(saved));
    }
};
struct Patches {
    Settings settings;
    std::vector<Patch> valid;
    std::vector<std::string> errors;
};
Patches loadPatches(const std::filesystem::path& folder, const std::filesystem::path& settings = {});

template<class Weapon>
bool matchesSlot(const Weapon& weapon, Item slot) {
    return (slot == Item::one && weapon.IsOneHandedSword()) ||
           (slot == Item::two && weapon.IsTwoHandedSword());
}

// Порядок додавання задає пріоритет. Обидва предмети ведуть до одного запису.
template<class Weapon>
class Registry {
public:
    struct Pair {
        Weapon* weapons[2];
        std::string model;
        std::string file;
    };
private:
    std::vector<Pair> pairs;
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> byID;
public:
    bool add(const Patch& patch, Weapon* one, Weapon* two) {
        if (!one || !two || one->GetFormID() == two->GetFormID()) return false;
        if (!matchesSlot(*one, Item::one) || !matchesSlot(*two, Item::two))
            return false;
        const auto index = pairs.size();
        pairs.push_back({{one, two}, patch.model, patch.file});
        for (auto* weapon : {one, two}) byID[weapon->GetFormID()].push_back(index);
        return true;
    }
    std::size_t size() const { return pairs.size(); }
    bool contains(std::uint32_t id) const { return byID.contains(id); }

    // Після завершення реєстрації таблиця незмінна. G зберігає поточну
    // пару, навіть коли спільний предмет є у патчі з вищим пріоритетом.
    template<class Owned>
    const Pair* select(std::uint32_t right, const Pair* active, bool between, Owned owns) const {
        return select(right, active, between, owns, [](const Pair&) { return true; });
    }
    template<class Owned, class Available>
    const Pair* select(std::uint32_t right, const Pair* active, bool between, Owned owns, Available available) const {
        const auto complete = [&](const Pair& p) {
            return available(p) && owns(p.weapons[0]) && owns(p.weapons[1]);
        };
        if (active && (between || active->weapons[0]->GetFormID() == right ||
                      active->weapons[1]->GetFormID() == right) && complete(*active)) return active;
        const auto found = byID.find(right);
        if (found == byID.end()) return nullptr;
        for (auto i : found->second)
            if (complete(pairs[i])) return &pairs[i];
        return nullptr;
    }
};
}
