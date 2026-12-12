#include "Display.h"
#include <SKSE/SKSE.h>
#include <atomic>
#include <chrono>
#include "Pairs.h"
#include "Versions.h"

namespace daisho {
using Result = RE::BSEventNotifyControl;
constexpr auto nextEvent = Result::kContinue;
constexpr unsigned key = 0x22; // G

std::int64_t clockMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

Pose readPose(RE::WEAPON_STATE state) {
    using enum RE::WEAPON_STATE;
    switch (state) {
    case kSheathed: return Pose::down;
    case kWantToDraw: case kDrawing: return Pose::drawing;
    case kDrawn: return Pose::up;
    default: return Pose::lowering;
    }
}

class Runtime final : public RE::BSTEventSink<RE::InputEvent*>,
                      public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
                      public RE::BSTEventSink<RE::TESEquipEvent>,
                      public RE::BSTEventSink<RE::TESContainerChangedEvent> {
    using Catalog = Registry<RE::TESObjectWEAP>;
    Catalog catalog;
    const Catalog::Pair* active{};
    const Catalog::Pair* failed{};
    RE::TESGlobal* signal{};
    RE::FormID observed{};
    Controller control;
    Display display;
    std::atomic_bool dirty{true};
    std::atomic_bool gearMenu{false};
    std::atomic_bool refreshQueued{false};
    bool running{};
    std::int64_t checkAt{};

    void queueRefresh() {
        auto* tasks = SKSE::GetTaskInterface();
        if (!tasks || refreshQueued.exchange(true)) return;
        tasks->AddTask([this] {
            refreshQueued = false;
            if (!running || !active || gearMenu) return;
            if (auto* player = RE::PlayerCharacter::GetSingleton())
                display.afterEquip(*player, active->weapons, clockMs());
        });
    }

    static RE::FormID id(const RE::TESForm* form) {
        return form ? form->GetFormID() : 0;
    }

    static RE::TESObjectWEAP* resolve(RE::TESDataHandler& data, const FormRef& ref) {
        auto* file = data.LookupModByName(ref.plugin);
        if (!file || !ref.validFor(file->IsLight())) return nullptr;
        return data.LookupForm<RE::TESObjectWEAP>(ref.local, ref.plugin);
    }

    void rescan(RE::PlayerCharacter& player, RE::FormID right, bool between) {
        const auto counts = player.GetInventoryCounts([this](RE::TESBoundObject& obj) {
            return catalog.contains(obj.GetFormID());
        });
        const auto* chosen = catalog.select(right, active, between, [&](RE::TESObjectWEAP* w) {
            auto it = counts.find(w);
            return it != counts.end() && it->second > 0;
        });
        if (chosen != failed) failed = nullptr;
        if (chosen == failed) chosen = nullptr;
        if (chosen != active) {
            reset();
            active = chosen;
        }
    }

    void tick(bool pressed) {
        if (!running) return;
        auto* p = RE::PlayerCharacter::GetSingleton();
        auto* ui = RE::UI::GetSingleton();
        auto* map = RE::ControlMap::GetSingleton();
        auto* manager = RE::ActorEquipManager::GetSingleton();
        if (!p || !ui || !map || !manager) return;
        if (ui->IsItemMenuOpen() || ui->IsMenuOpen(RE::FavoritesMenu::MENU_NAME) ||
            ui->IsMenuOpen(RE::MagicMenu::MENU_NAME)) {
            gearMenu = true;
            return;
        }
        if (ui->GameIsPaused() ||
            ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) return;
        const auto now = clockMs();
        const bool closed = gearMenu.exchange(false);
        auto* right = p->GetEquippedObject(false);
        const auto current = id(right);
        const bool between = active && !closed && control.phase == Phase::equipping &&
                             (!current || current == unarmed);
        if (p->IsDead() || (!between && !catalog.contains(current))) {
            if (active || failed || observed) reset();
            return;
        }
        auto* left = p->GetEquippedObject(true);
        if (left && id(left) != unarmed && left != right) {
            reset();
            return;
        }
        const auto enteringText = map->GetRuntimeData().textEntryCount > 0;
        if (!p->Get3D(false) || !p->GetBiped(false) || !map->IsFightingControlsEnabled() || enteringText ||
            p->AsActorState()->IsSwimming() || p->IsOnMount()) {
            reset();
            return;
        }
        const auto pose = readPose(p->AsActorState()->GetWeaponState());
        // Під час довгого повернення в піхви друга катана могла зникнути.
        const bool beforeEquip = control.phase == Phase::lowering && pose == Pose::down;
        if (dirty.exchange(false) || closed || current != observed || pressed || beforeEquip || now >= checkAt) {
            rescan(*p, current, between);
            observed = current;
            checkAt = now + 1000;
        }
        if (!active) return;
        const auto& pair = active->weapons;
        const auto hands = readHands(current, id(left), id(pair[0]), id(pair[1]));
        if (!hands.freeLeft) {
            reset();
            return;
        }
        const bool switchKey = pressed && !closed && !display.waitingForGrip(hands.right, pose);
        const Sample s{true, true, hands.freeLeft, switchKey, hands.right, pose, now, closed};
        const bool starting = control.phase == Phase::off;
        auto action = control.step(s);
        if (action == Action::stop || control.phase == Phase::off || control.phase == Phase::blocked) {
            reset();
            return;
        }
        if (!display.show(*p, pair, s.right, s.pose, now, control.phase != Phase::idle, active->model)) {
            const auto* broken = active;
            if (auto* log = RE::ConsoleLog::GetSingleton())
                log->Print("Daisho: check model, Scb and skeleton for %s", broken->file.c_str());
            reset();
            failed = broken;
            return;
        }
        signal->value = hands.right == Item::one ? 1.f : hands.right == Item::two ? 2.f : 0.f;
        switch (action) {
        case Action::equip:
            // Контролер уже дочекався kSheathed. Просимо застосувати зміну
            // одразу, щоб сховати нові Scb у тому самому виклику.
            manager->EquipObject(p, pair[control.selected == Item::two], nullptr, 1, nullptr,
                                 false, false, false, true);
            display.afterEquip(*p, pair, clockMs());
            queueRefresh();
            break;
        case Action::lower: p->DrawWeaponMagicHands(false); break;
        case Action::draw: p->DrawWeaponMagicHands(true); break;
        case Action::ready:
            if (!starting && right && right->GetName()) RE::DebugNotification(right->GetName());
            break;
        default: break;
        }
    }

    Result ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        // Деякі меню повністю зупиняють опитування вводу. У події тільки
        // відмічаємо межу, спорядження читаємо на першому ігровому кроці.
        if (e && (e->menuName == RE::InventoryMenu::MENU_NAME || e->menuName == RE::MagicMenu::MENU_NAME ||
                  e->menuName == RE::FavoritesMenu::MENU_NAME || e->menuName == RE::ContainerMenu::MENU_NAME ||
                  e->menuName == RE::BarterMenu::MENU_NAME)) gearMenu = true;
        return nextEvent;
    }
    Result ProcessEvent(const RE::TESEquipEvent* e, RE::BSTEventSource<RE::TESEquipEvent>*) override {
        if (e && e->actor.get() == RE::PlayerCharacter::GetSingleton()) {
            dirty = true;
            if (catalog.contains(e->baseObject)) queueRefresh();
        }
        return nextEvent;
    }
    Result ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        if (e && (e->oldContainer == 0x14 || e->newContainer == 0x14) && catalog.contains(e->baseObj))
            dirty = true;
        return nextEvent;
    }
    Result ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override {
        bool pressed = false;
        for (auto* e = events ? *events : nullptr; e; e = e->next) {
            auto* b = e->AsButtonEvent();
            if (b && b->GetDevice() == RE::INPUT_DEVICE::kKeyboard && b->GetIDCode() == key && b->IsDown())
                pressed = true;
        }
        tick(pressed);
        return nextEvent;
    }

public:
    void reset() {
        if (signal) signal->value = 0.f;
        display.clear();
        control = {};
        active = failed = nullptr;
        observed = 0;
    }
    void load(bool active) {
        reset();
        gearMenu = false;
        dirty = true;
        running = active && signal && catalog.size();
    }
    void init() {
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* input = RE::BSInputDeviceManager::GetSingleton();
        auto* source = RE::ScriptEventSourceHolder::GetSingleton();
        if (!data || !source || !input) return;
        signal = data->LookupForm<RE::TESGlobal>(0x800, "Daisho.esp");
        if (!signal) return;
        signal->value = 0.f;
        const auto patches = loadPatches("Data/SKSE/Plugins/Daisho/Pairs");
        auto* log = RE::ConsoleLog::GetSingleton();
        if (log) for (auto& error : patches.errors) log->Print("Daisho: %s", error.c_str());
        for (const auto& patch : patches.valid) {
            auto* one = resolve(*data, patch.one);
            auto* two = resolve(*data, patch.two);
            if (!catalog.add(patch, one, two)) {
                if (log) log->Print("Daisho: %s missing mod or invalid WEAP types", patch.file.c_str());
            }
        }
        if (log) log->Print("Daisho 0.8.1: loaded %u pair(s)", static_cast<unsigned>(catalog.size()));
        if (!catalog.size()) return;
        source->AddEventSink<RE::TESEquipEvent>(this);
        source->AddEventSink<RE::TESContainerChangedEvent>(this);
        if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(this);
        input->AddEventSink(this);
        running = true;
    }
};

void receive(SKSE::MessagingInterface::Message* msg) {
    // Обробники SKSE живуть до завершення процесу.
    static auto* runtime = new Runtime();
    using M = SKSE::MessagingInterface;
    switch (msg->type) {
    case M::kDataLoaded: runtime->init(); break;
    case M::kPreLoadGame: runtime->load(false); break;
    case M::kPostLoadGame: case M::kNewGame: runtime->load(true); break;
    default: break;
    }
}
}

// Новий SKSE читає таблицю версій. Для 1.5.97 додаємо також старий Query.
extern "C" __declspec(dllexport) constinit auto SKSEPlugin_Version = [] {
    SKSE::PluginVersionData info;
    info.PluginVersion(daisho::release);
    info.PluginName("Daisho");
    info.AuthorName("Daisho");
    info.CompatibleVersions(daisho::runtimes);
    return info;
}();

extern "C" __declspec(dllexport) bool SKSEPlugin_Query(const SKSE::QueryInterface* skse, SKSE::PluginInfo* info) {
    if (!skse || !info) return false;
    info->infoVersion = SKSE::PluginInfo::kVersion;
    info->name = "Daisho";
    info->version = daisho::release.pack();
    return !skse->IsEditor() && daisho::supports(skse->RuntimeVersion());
}

extern "C" __declspec(dllexport) bool SKSEPlugin_Load(const SKSE::LoadInterface* skse) {
    if (!skse || skse->IsEditor() || !daisho::supports(skse->RuntimeVersion())) return false;
    // До звернення до даних гри звіряємо версію виконуваного файла і бібліотеку адрес.
    if (REL::Module::get().version() != skse->RuntimeVersion() ||
        REL::Module::FindAddressLibrary().empty()) return false;
    SKSE::Init(skse);
    auto* messaging = SKSE::GetMessagingInterface();
    return messaging && messaging->RegisterListener(daisho::receive);
}
