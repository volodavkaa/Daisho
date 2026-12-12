#pragma once
#include "Instances.h"
#include "Pairs.h"
#include <RE/Skyrim.h>
#include <optional>

namespace daisho {
using Weapon = RE::TESObjectWEAP;
using Preferences = std::unordered_map<RE::FormID, Instance>;

// GetInventory копіює записи, а списки ExtraDataList належать грі.
// Створюємо один лінивий знімок на крок і не утримуємо його між кадрами.
class Inventory {
    RE::PlayerCharacter& player;
    const Registry<Weapon>& catalog;
    Preferences& remembered;
    std::optional<RE::TESObjectREFR::InventoryItemMap> snapshot;
    using Extra = RE::ExtraDataList;

    static Instance describe(Extra& list) {
        Instance value;
        if (auto* id = list.GetByType<RE::ExtraUniqueID>()) {
            value.owner = id->baseID;
            value.uid = id->uniqueID;
        }
        if (auto* ench = list.GetByType<RE::ExtraEnchantment>(); ench && ench->enchantment)
            value.enchantment = ench->enchantment->GetFormID();
        if (auto* hp = list.GetByType<RE::ExtraHealth>()) value.health = hp->health;
        if (auto* text = list.GetByType<RE::ExtraTextDisplayData>(); text && text->IsPlayerSet())
            value.name = text->displayName.c_str();
        return value;
    }

    void read() {
        if (snapshot) return;
        snapshot.emplace(player.GetInventory([&](RE::TESBoundObject& item) {
            return catalog.contains(item.GetFormID());
        }));
        auto* current = player.GetEquippedObject(false);
        if (!current || !catalog.contains(current->GetFormID())) return;
        auto* entry = player.GetEquippedEntryData(false);
        const auto id = current->GetFormID();
        const bool matches = entry && entry->object == current;
        Extra* only = nullptr;
        int count = 0;
        if (auto* lists = matches ? entry->extraLists : nullptr) {
            for (auto* list : *lists)
                if (list) {
                    if (list->HasType<RE::ExtraWorn>()) {
                        remembered[id] = describe(*list);
                        return;
                    }
                    only = list;
                    ++count;
                }
        }
        // Частина збірок повертає записи рук без позначки Worn.
        auto it = snapshot->find(current->As<Weapon>());
        if (it == snapshot->end()) return;
        if (const auto& info = it->second.second; info && info->extraLists) {
            for (auto* list : *info->extraLists)
                if (list && list->HasType<RE::ExtraWorn>()) {
                    remembered[id] = describe(*list);
                    return;
                }
        }
        if (count == 1) remembered[id] = describe(*only);
        else if (matches && !count) remembered[id] = {};
    }
public:
    Inventory(RE::PlayerCharacter& p, const Registry<Weapon>& c, Preferences& memory)
        : player(p), catalog(c), remembered(memory) {}

    bool owns(Weapon* item) {
        read();
        auto it = snapshot->find(item);
        return it != snapshot->end() && it->second.first > 0;
    }

    // Порожній optional означає, що безпечного вибору немає.
    // Значення nullptr усередині optional означає звичайний однорідний стос.
    std::optional<Extra*> target(Weapon* item) {
        if (!owns(item)) return std::nullopt;
        auto& [total, entry] = snapshot->at(item);
        std::vector<Copy<Extra>> items;
        auto plain = total;
        if (entry && entry->extraLists) {
            for (auto* list : *entry->extraLists) {
                if (!list) continue;
                plain -= std::max(1, list->GetCount());
                items.push_back({describe(*list), list, list->HasType<RE::ExtraHotkey>()});
            }
        }
        if (plain > 0) items.emplace_back();
        auto found = remembered.find(item->GetFormID());
        const auto* choice = chooseCopy(items, found == remembered.end() ? nullptr : &found->second);
        if (!choice) return std::nullopt;
        return choice->extra;
    }
};
}
