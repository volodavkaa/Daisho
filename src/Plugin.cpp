#include "Display.h"
#include <RE/B/BSAnimationGraphEvent.h>
#include <RE/B/BSAnimationGraphManager.h>
#include <RE/B/BShkbAnimationGraph.h>
#include <RE/J/JournalMenu.h>
#include <SKSE/SKSE.h>
#include <atomic>
#include <chrono>
#include <format>
#include "Inventory.h"
#include "Versions.h"

namespace daisho {
using Result = RE::BSEventNotifyControl;
constexpr auto nextEvent = Result::kContinue;
static_assert(RE::BSWin32GamepadDevice::Keys::kLeft == 4 && RE::BSWin32GamepadDevice::Keys::kY == 32768);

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
                      public RE::BSTEventSink<RE::BSAnimationGraphEvent>,
                      public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
                      public RE::BSTEventSink<RE::TESEquipEvent>,
                      public RE::BSTEventSink<RE::TESContainerChangedEvent> {
    using Pair = Registry<Weapon>::Pair;
    Session<Weapon> session;
    ActiveClock clock;
    Preferences preferences;
    Settings settings;
    RE::TESGlobal* signal{};
    RE::TESGlobal* carrySetting{};
    RE::TESGlobal* switchKey{};
    RE::TESGlobal* defaultKey{};
    CarryStyle style = CarryStyle::hip;
    bool movingHip{};
    std::int64_t nextIgnoredLog{};
    Display display;
    struct SwitchLog {
        std::int64_t key=-1, lower=-1, lowering=-1, seated=-1, equip=-1, slot=-1, draw=-1, drawing=-1;
        std::int64_t lowerMove=-1, lowerBack=-1;
        int guidedReturn{};
        PostureLog posture;
    } timing;

    void logSwitch(std::int64_t now, bool pressed, Pose pose, Action action, const MovementSample& movement) {
        if (pressed && timing.key<0 && (session.queued() || action==Action::lower || action==Action::equip))
            timing.key=now;
        if (timing.key<0) return;
        const auto ms=now-timing.key;
        timing.posture.observe(movement,ms);
        auto once=[&](std::int64_t& t) { if (t<0) t=ms; };
        if (action==Action::lower) once(timing.lower);
        if (pose==Pose::lowering) {
            once(timing.lowering);
            // Під час G новий слот може з'явитися до завершального запису Hip.
            // Як і для ручного вкладання, рахуємо від першого кадру lowering.
            if (movement.moving && timing.lowerMove<0) timing.lowerMove=ms-timing.lowering;
            if (movement.backwards && timing.lowerBack<0) timing.lowerBack=ms-timing.lowering;
            timing.guidedReturn=std::max(timing.guidedReturn,display.guidedReturnTicks());
        }
        if (pose==Pose::down) once(timing.seated);
        if (action==Action::equip) once(timing.equip);
        if (session.control.phase==Phase::drawing || action==Action::ready) once(timing.slot);
        if (action==Action::draw) once(timing.draw);
        if (pose==Pose::drawing) once(timing.drawing);
        const auto phase=session.control.phase;
        if (session.queued() || phase==Phase::lowering || phase==Phase::equipping || phase==Phase::drawing) return;
        diagnostics.trace(std::format(
            "Switch {} ms={} lowerMs={} loweringMs={} downMs={} equipMs={} slotMs={} drawMs={} drawingMs={} guidedReturn={} lowerMoveMs={} lowerBackMs={} returnWaitMs={} {}",
            action==Action::ready ? "ready" : "cancel",ms,timing.lower,timing.lowering,
            timing.seated,timing.equip,timing.slot,timing.draw,timing.drawing,timing.guidedReturn,
            timing.lowerMove,timing.lowerBack,
            timing.lower>=0 && timing.seated>=0 && timing.equip>=0 ? timing.equip-timing.seated : -1,
            timing.posture.summary()));
        timing={};
    }
    std::atomic_bool dirty{true};
    std::atomic_bool gearMenu{false};
    std::atomic<RE::FormID> menuEquip{};
    PendingRefresh refresh;
    using GraphSource = RE::BSTEventSource<RE::BSAnimationGraphEvent>;
    std::atomic<GraphSource*> drawEvent{}, sheatheEvent{};
    GraphSource* graphSource{};
    std::int64_t checkGraphAt{};
    bool running{};
    std::unordered_map<std::string, std::int64_t> warnings;

    static void report(const std::string& msg, bool error = true) {
        diagnostics.write(error ? "WARN" : "INFO", msg);
        if (auto* log = RE::ConsoleLog::GetSingleton()) log->Print("Daisho: %s", msg.c_str());
    }

    struct View {
        Runtime& runtime;
        RE::PlayerCharacter& player;
        bool marker, sheathe;
        MovementSample movement;
        void clear() { marker = sheathe = false; runtime.display.clear(); }
        bool waitingForGrip(Item right, Pose pose) const {
            return runtime.display.waitingForGrip(right, pose);
        }
        Shown show(const Pair& pair, Item right, Pose pose, std::int64_t now, bool changing) {
            auto result = runtime.display.show(player, pair.weapons, right, pose, now, changing, pair.model,
                                               marker, sheathe, runtime.style, runtime.movingHip, movement);
            if (result == Shown::ok && runtime.warnings.erase(pair.file))
                diagnostics.write("INFO", pair.file + " recovered");
            return result;
        }
        void failed(const Pair& pair, std::int64_t delay) {
            auto& next = runtime.warnings[pair.file];
            const auto now = runtime.clock.now();
            if (now < next && !diagnostics.debug) return;
            next = now + 30000;
            report(pair.file + " - " + runtime.display.reason() + ", retry in " + std::to_string(delay) + " ms");
        }
    };

    float savedKey() const {
        return switchKey ? switchKey->value : -1.f;
    }

    static RE::FormID id(const RE::TESForm* form) {
        return form ? form->GetFormID() : 0;
    }

    static Weapon* resolve(RE::TESDataHandler& data, const Patch& patch, Item slot) {
        const auto& ref = slot == Item::one ? patch.one : patch.two;
        const bool two = slot == Item::two;
        const auto context = std::format("{} {} {}|0x{:X} - ", patch.file, two ? "2H" : "1H", ref.plugin, ref.local);
        auto* plugin = data.LookupModByName(ref.plugin);
        if (!plugin) report(context + "plugin not loaded");
        else if (!ref.validFor(plugin->IsLight())) report(context + "invalid local ID for plugin type");
        else {
            auto* w = data.LookupForm<Weapon>(ref.local, ref.plugin);
            if (!w) report(context + "WEAP record not found");
            else if (matchesSlot(*w, slot)) return w;
            else report(context + (two ? "expected TwoHandSword" : "expected OneHandSword"));
        }
        return nullptr;
    }

    // Як у Actor::AddAnimationGraphEventSink, слухаємо перший граф гравця.
    // Після перебудови графа стару адресу лише порівнюємо, не розіменовуємо.
    void watchGraph(RE::PlayerCharacter& player, std::int64_t now) {
        RE::BSAnimationGraphManagerPtr manager;
        GraphSource* source = nullptr;
        if (player.GetAnimationGraphManager(manager) && manager && !manager->graphs.empty()) {
            if (auto& graph = manager->graphs.front(); graph)
                source = graph->GetEventSource<RE::BSAnimationGraphEvent>();
        }
        if (source && source != graphSource) source->AddEventSink(this);  // BSTEventSource відкидає дублікати.
        if (source != graphSource) diagnostics.trace(source ? "Watching player animation" : "No player animation graph");
        graphSource = source;
        checkGraphAt = now + (source ? 1000 : 250);
    }

    Result ProcessEvent(const RE::BSAnimationGraphEvent* e, GraphSource* source) override {
        // Обробник анімації не змінює дерево 3D й не читає стан сесії.
        if (e && (e->tag == "weaponDraw" || e->tag == "WeaponDraw")) drawEvent.store(source);
        if (e && (e->tag == "weaponSheathe" || e->tag == "WeaponSheathe")) sheatheEvent.store(source);
        return nextEvent;
    }

    void tick(bool pressed) {
        auto* marker = drawEvent.exchange(nullptr);
        auto* sheathe = sheatheEvent.exchange(nullptr);
        if (!running) return;
        auto* p = RE::PlayerCharacter::GetSingleton();
        auto* ui = RE::UI::GetSingleton();
        auto* map = RE::ControlMap::GetSingleton();
        auto* manager = RE::ActorEquipManager::GetSingleton();
        if (!p || !ui || !map || !manager) return;
        if (ui->IsItemMenuOpen() || ui->IsMenuOpen(RE::FavoritesMenu::MENU_NAME) ||
            ui->IsMenuOpen(RE::MagicMenu::MENU_NAME)) {
            gearMenu = true;
            clock.pause();
            return;
        }
        if (ui->GameIsPaused() || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) ||
            ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) || ui->IsMenuOpen(RE::JournalMenu::MENU_NAME)) {
            clock.pause();
            return;
        }
        const auto now = clock.advance(clockMs());
        const bool refreshDue = refresh.take();
        const bool closed = gearMenu.exchange(false);
        auto* right = p->GetEquippedObject(false);
        const auto current = id(right);
        if (!session.active && !session.catalog.contains(current)) return;
        if (p->IsDead() || p->AsActorState()->IsSwimming() || p->IsOnMount()) {
            session.clear(display);
            timing={};
            movingHip=false;
            signal->value = 0.f;
            return;
        }
        const auto* state = p->AsActorState();
        const auto pose = readPose(state->GetWeaponState());
        const auto& motion = state->actorState1;
        const bool moving = motion.movingBack || motion.movingForward || motion.movingLeft ||
                            motion.movingRight || motion.sprinting;
        const auto requested = requestedStyle(carrySetting ? carrySetting->value : 0.f);
        const bool waiting = display.waitingForGrip(session.control.selected, pose);
        const auto chosen = nextStyle(style, requested, session.control.phase, pose, waiting);
        movingHip = nextMovingHip(movingHip, moving, chosen, session.control.phase, pose, waiting,
                                  settings.glideWhileMoving);
        if (chosen != style) {
            style = chosen;
            diagnostics.trace(style == CarryStyle::rearBelt ? "Carry Rear Belt" :
                                      style == CarryStyle::back ? "Carry Back" : "Carry Hip");
            dirty = true;
        }
        const auto left = id(p->GetEquippedObject(true));
        const bool blocked = !map->IsFightingControlsEnabled() || map->GetRuntimeData().textEntryCount > 0 ||
                             !p->Get3D(false) || !p->GetBiped(false);
        Inventory inventory(*p, session.catalog, preferences);
        if (!blocked && now >= checkGraphAt) watchGraph(*p, now);
        const bool watching=graphSource && !closed && !blocked && session.active;
        const MovementSample movement = diagnostics.debug ?
            MovementSample{moving, bool(motion.movingBack), state->IsSneaking(), state->IsSprinting()} : MovementSample{};
        View view{*this, *p, watching && marker==graphSource, watching && sheathe==graphSource, movement};
        const auto* before = session.active;
        const auto prior = session.control.phase;
        const bool queued = session.queued();
        const auto picked = closed ? menuEquip.exchange(0) : 0u;
        auto action = session.step({current, left, pose, now, pressed, closed, dirty.exchange(false), blocked, picked,
                                    display.returningToBelt(session.control.previous),style==CarryStyle::hip && !movingHip,
                                    style==CarryStyle::rearBelt ? w3::returnDelayMs : 0},
                                   view, [&](Weapon* w) { return inventory.owns(w); });
        if (diagnostics.debug) logSwitch(now,pressed,pose,action,movement);
        const auto& control = session.control;
        static constexpr std::string_view actions[]{"none","equip","lower","draw","ready","stop"};
        static constexpr std::string_view phases[]{"off","idle","lowering","equipping","drawing","recovering","blocked"};
        static constexpr std::string_view poses[]{"down","drawing","up","lowering"};
        if (diagnostics.debug && pressed && !session.queued() && now>=nextIgnoredLog &&
            (action==Action::none || prior!=Phase::idle) && !queued) {
            diagnostics.trace(std::format("Switch ignored phase={} pose={} waiting={} blocked={} menu={}",
                phases[static_cast<int>(prior)],poses[static_cast<int>(pose)],waiting,blocked,closed));
            nextIgnoredLog=now+750;
        }
        if (diagnostics.debug && (prior != control.phase || before != session.active || pressed || closed ||
                                  queued != session.queued() || action != Action::none)) {
            diagnostics.trace(std::format("{} R={:08X} L={:08X} key={} menu={} phase={}->{} action={} pose={} blocked={} queued={} retries={}",
                session.active ? session.active->file : "(inactive)", current, left, pressed, closed,
                phases[static_cast<int>(prior)], phases[static_cast<int>(control.phase)], actions[static_cast<int>(action)],
                poses[static_cast<int>(pose)], blocked, session.queued(), control.retries));
        }
        if (!session.active || control.phase == Phase::recovering) {
            signal->value = 0.f;
            return;
        }
        const auto& pair = session.active->weapons;
        const auto hands = readHands(current, left, id(pair[0]), id(pair[1]));
        signal->value = static_cast<float>(animationSignal(hands.right, style, movingHip));
        if (refreshDue && !blocked && !gearMenu && member(hands.right))
            display.afterEquip(*p, pair, now);
        switch (action) {
        case Action::lower:
        case Action::equip: {
            auto* target = pair[control.selected == Item::two];
            auto extra = inventory.target(target);
            if (!extra) {
                report(session.active->file + " - ambiguous or missing item, select the copy in inventory");
                RE::DebugNotification("Daisho: select the item in inventory");
                session.control.resume(hands.right);
                dirty = true;
                break;
            }
            if (action == Action::lower) {
                p->DrawWeaponMagicHands(false);
                break;
            }
            manager->EquipObject(p, target, *extra, 1, nullptr, false, false, false, true);
            display.afterEquip(*p, pair, now);
            refresh.request();
            break;
        }
        case Action::draw:
            p->DrawWeaponMagicHands(true);
            break;
        case Action::ready:
            if (right && right->GetName()) RE::DebugNotification(right->GetName());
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
            if (session.catalog.contains(e->baseObject)) {
                if (e->equipped && gearMenu) menuEquip = e->baseObject;
                refresh.request();
            }
        }
        return nextEvent;
    }
    Result ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        if (e && (e->oldContainer == 0x14 || e->newContainer == 0x14) && session.catalog.contains(e->baseObj))
            dirty = true;
        return nextEvent;
    }
    Result ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override {
        bool pressed = false;
        for (auto* e = events ? *events : nullptr; e; e = e->next) {
            auto* b = e->AsButtonEvent();
            if (!b || !b->IsDown()) continue;
            const auto device = b->GetDevice();
            if ((device == RE::INPUT_DEVICE::kKeyboard || device == RE::INPUT_DEVICE::kGamepad) &&
                settings.matches(device == RE::INPUT_DEVICE::kGamepad, b->GetIDCode(), savedKey()))
                pressed = true;
        }
        tick(pressed);
        return nextEvent;
    }

public:
    void load(bool active) {
        session.load(display);
        timing={};
        movingHip=false;
        nextIgnoredLog=0;
        style = CarryStyle::hip;
        drawEvent = nullptr;
        sheatheEvent = nullptr;
        graphSource = nullptr;
        checkGraphAt = 0;
        if (signal) signal->value = 0.f;
        preferences.clear();
        warnings.clear();
        clock = {};
        gearMenu = false;
        menuEquip = 0;
        refresh.take();
        if (active && defaultKey) defaultKey->value = static_cast<float>(settings.keyboard);
        dirty = true;
        running = active && signal && session.catalog.size();
        diagnostics.trace(active ? "Game loaded" : "Loading game");
    }
    void init() {
        if (auto folder = SKSE::log::log_directory(); !folder || !diagnostics.open(*folder / "Daisho.log"))
            report("cannot open Daisho.log, console diagnostics only");
        diagnostics.write("INFO", std::format("Daisho {}.{}.{} Skyrim {}", release.major(), release.minor(),
                                               release.patch(), REL::Module::get().version().string()));
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* input = RE::BSInputDeviceManager::GetSingleton();
        auto* source = RE::ScriptEventSourceHolder::GetSingleton();
        if (!data || !source || !input) return report("missing game event source or data handler");
        signal = data->LookupForm<RE::TESGlobal>(0x800, "Daisho.esp");
        if (!signal) return report("missing Daisho.esp or DaishoActiveHand 0x800");
        carrySetting = data->LookupForm<RE::TESGlobal>(0x801, "Daisho.esp");
        if (!carrySetting) report("missing DaishoCarryStyle 0x801, using Hip. Update Daisho.esp");
        switchKey = data->LookupForm<RE::TESGlobal>(0x803, "Daisho.esp");
        defaultKey = data->LookupForm<RE::TESGlobal>(0x804, "Daisho.esp");
        if (!switchKey || !defaultKey) report("missing hotkey globals. Update Daisho.esp and Daisho_MCM.pex");
        signal->value = 0.f;
        const auto patches = loadPatches("Data/SKSE/Plugins/Daisho/Pairs", "Data/SKSE/Plugins/Daisho/settings.json");
        settings = patches.settings;
        if (defaultKey) defaultKey->value = static_cast<float>(settings.keyboard);
        diagnostics.debug = settings.debug;
        if (diagnostics.debug) diagnostics.trace(std::format("Keyboard {} gamepad {} debug {} glideWhileMoving {}",
            settings.keyboard, settings.gamepad, settings.debug, settings.glideWhileMoving));
        for (const auto& error : patches.errors) report(error);
        for (const auto& patch : patches.valid) {
            auto* one = resolve(*data, patch, Item::one);
            auto* two = resolve(*data, patch, Item::two);
            if (session.catalog.add(patch, one, two) && diagnostics.debug)
                diagnostics.trace(std::format("{} priority {} outer={:08X} inner={:08X}", patch.file,
                    patch.priority, id(one), id(two)));
        }
        report(std::format("{}.{}.{} loaded {} pair(s)", release.major(), release.minor(), release.patch(),
                           session.catalog.size()), false);
        if (!session.catalog.size()) return report("install a JSON patch in SKSE/Plugins/Daisho/Pairs");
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
