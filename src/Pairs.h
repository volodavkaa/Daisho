#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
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
struct Patches {
    std::vector<Patch> valid;
    std::vector<std::string> errors;
};
Patches loadPatches(const std::filesystem::path& folder);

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
        if (!one || !two || one == two || !one->IsOneHandedSword() || !two->IsTwoHandedSword()) return false;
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
        const auto complete = [&](const Pair& p) { return owns(p.weapons[0]) && owns(p.weapons[1]); };
        if (active && (between || active->weapons[0]->GetFormID() == right ||
                      active->weapons[1]->GetFormID() == right) && complete(*active)) return active;
        const auto found = byID.find(right);
        if (found != byID.end())
            for (auto i : found->second)
                if (complete(pairs[i])) return &pairs[i];
        return nullptr;
    }
};
}
