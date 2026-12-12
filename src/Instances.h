#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace daisho {
// Ідентичність зберігається як значення. Вказівники на ExtraDataList
// належать Skyrim і придатні лише для поточної команди EquipObject.
struct Instance {
    std::uint32_t owner{}, uid{}, enchantment{};
    float health{1.f};
    std::string name;

    bool sameProperties(const Instance& b) const {
        return enchantment == b.enchantment && health == b.health && name == b.name;
    }
};

template<class Extra>
struct Copy {
    Instance value;
    Extra* extra{};
    bool favorite{};
};

template<class Extra>
const Copy<Extra>* chooseCopy(const std::vector<Copy<Extra>>& items, const Instance* last) {
    if (items.empty()) return nullptr;
    if (last && last->uid)
        for (const auto& c : items)
            if (c.value.uid == last->uid && c.value.owner == last->owner) return &c;
    // Для предметів без UID звіряємо чари, рівень поліпшення й власну назву.
    auto rank = [last](const Copy<Extra>& c) {
        const auto& i = c.value;
        return std::tuple{last && i.sameProperties(*last), c.favorite,
                          i.enchantment != 0, i.health, !i.name.empty(), c.extra != nullptr,
                          i.enchantment, i.owner, i.uid, std::string_view{i.name}};
    };
    const auto it = std::max_element(items.begin(), items.end(),
        [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
    // У неоднорідному стосі не вгадуємо заміну втраченого екземпляра.
    // nullptr також не дозволяє вказати звичайну копію серед поліпшених.
    const bool ambiguous = !it->extra || (last && !last->sameProperties(it->value));
    if (ambiguous && std::any_of(items.begin(), items.end(), [&](const auto& c) {
            return !c.value.sameProperties(it->value);
        })) return nullptr;
    return &*it;
}
}
