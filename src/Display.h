#pragma once
#include "Controller.h"
#include "DrawSync.h"
#include "Scabbards.h"
#include <RE/Skyrim.h>
#include <RE/B/BSModelDB.h>

namespace daisho {
class Display {
    using Node = RE::NiPointer<RE::NiNode>;
    Node belt, grip;
    Node stored[2], carried[2];
    NativeCopies<RE::NiAVObject, RE::NiPointer<RE::NiAVObject>> native;
    Scabbards<RE::NiAVObject, RE::NiPointer<RE::NiAVObject>> duplicates;
    ScanWindow scans;
    DrawSync draw;
    Item lastItem = Item::none;
    Pose lastPose = Pose::down;

    GripMatch matchGrip(Item right, const RE::NiNode& weapon) const {
        if (!member(right)) return {};
        const auto& visible = stored[right == Item::two];
        if (!visible || !visible->parent) return {};
        // Батьківська група лишається видимою разом із піхвами.
        const auto& target = visible->parent->world;
        if (!(target.scale > .001f && weapon.world.scale > .001f)) return {};
        const auto delta = target.Invert() * weapon.world;
        const auto& r = delta.rotate.entry;
        return {delta.translate.SqrLength(), .5f * (r[0][0] + r[1][1] + r[2][2] - 1.f), delta.translate.y};
    }

    static ShapeKey shapeKey(RE::NiAVObject* obj) {
        auto* tri = obj->AsTriShape();
        if (!tri) return {};
        const auto& counts = tri->GetTrishapeRuntimeData();
        const auto& bound = tri->GetModelData().modelBound;
        return {tri->GetGeometryRuntimeData().rendererData, counts.vertexCount,
            counts.triangleCount, bound.center.x, bound.center.y, bound.center.z, bound.radius};
    }

    void scanScabbards(RE::NiAVObject* root, std::int64_t now, bool changing) {
        if (scans.due(now, changing)) {
            const auto before = duplicates.count();
            duplicates.scan(root, belt.get(), shapeKey, scans.active(now));
            if (before != duplicates.count()) {
                if (auto* log = RE::ConsoleLog::GetSingleton())
                    log->Print("Daisho 0.8.1: extra scabbards hidden = %u",
                        static_cast<unsigned>(duplicates.count()));
            }
        }
        duplicates.maintain();
    }

    // Локальні матриці груп із погодженої посадки E, відносно NPC Pelvis.
    static RE::NiTransform placement(int i) {
        static constexpr float rotations[2][3][3] = {
            {{-.03366902f,.13503906f,-.99026811f},{.23956753f,-.96085286f,-.13917311f},{-.97029573f,-.24192190f,0.f}},
            {{.33653843f,.12501614f,-.93333423f},{.51070338f,-.85695446f,.06936225f},{-.79115355f,-.5f,-.35224426f}}
        };
        RE::NiTransform t;
        std::memcpy(t.rotate.entry, rotations[i], sizeof(t.rotate.entry));
        t.translate = i ? RE::NiPoint3{-18.249170f,14.338461f,19.663700f}
                        : RE::NiPoint3{-21.305885f,13.935218f,9.351498f};
        return t;
    }

    static bool attach(RE::NiAVObject* shape, RE::NiNode* parent, const RE::NiTransform& local) {
        RE::NiPointer<RE::NiAVObject> copy{shape->Clone()};
        if (!copy || copy.get() == shape) return false;
        copy->local = local;
        copy->SetAppCulled(false);
        parent->AttachChild(copy.get());
        return true;
    }

    // Копіюємо лише статичні видимі деталі. Scb може бути формою або групою.
    // Ні фізика кореня, ні зміни видимості не потрапляють у кеш BSModelDB.
    bool collect(RE::NiAVObject* obj, const RE::NiTransform& parent, bool scb,
                 int i, RE::NiNode* group, bool fitted, unsigned& blades) {
        if (!obj) return true;
        scb = scb || obj->name == "Scb";
        if (!scb && obj->GetAppCulled()) return true;
        const auto local = parent * obj->local;
        if (auto* node = obj->AsNode()) {
            for (auto& child : node->GetChildren())
                if (!collect(child.get(), local, scb, i, group, fitted, blades)) return false;
            return true;
        }
        auto* tri = obj->AsTriShape();
        if (!tri || (fitted && !scb)) return true;
        if (tri->GetGeometryRuntimeData().skinInstance) return false;
        if (scb) {
            auto key = shapeKey(obj);
            if (!key.vertices || !key.triangles) return false;
            duplicates.keys.push_back(key);
            return fitted || attach(obj, group, local);
        }
        auto name = std::string(obj->name.c_str());
        for (auto& c : name) if ('A' <= c && c <= 'Z') c += 'a' - 'A';
        if (name.find("blood") != name.npos) return true;
        ++blades;
        return attach(obj, stored[i].get(), local) && attach(obj, carried[i].get(), local);
    }

    bool addModel(int i, const char* path, RE::NiNode* flow) {
        Node model;
        if (!path || !*path || RE::BSModelDB::Demand(path, model, {}) != RE::BSResource::ErrorCode::kNone || !model)
            return false;
        Node group{RE::NiNode::Create(2)};
        stored[i].reset(RE::NiNode::Create(3));
        carried[i].reset(RE::NiNode::Create(3));
        if (!group || !stored[i] || !carried[i]) return false;
        group->name = i ? "Daisho_2H" : "Daisho_1H";
        group->AttachChild(stored[i].get());
        carried[i]->SetAppCulled(true);
        grip->AttachChild(carried[i].get());
        unsigned blades = 0;
        const auto before = duplicates.keys.size();
        for (auto& child : model->GetChildren())
            if (!collect(child.get(), model->local, false, i, group.get(), flow != nullptr, blades)) return false;
        if (duplicates.keys.size() == before) return false;
        if (!flow) {
            if (!blades) return false;
            group->local = placement(i);
        } else {
            auto* anchor = flow->GetObjectByName(i ? "2H - Lower" : "1H - Upper");
            if (!anchor || !anchor->AsNode()) return false;
            group->local = anchor->local;
            const std::string prefix = i ? "2H " : "1H ";
            for (const char* part : {"Blade", "Handle", "Guard", "Scabbard"}) {
                auto* shape = anchor->GetObjectByName((prefix + part).c_str());
                if (!shape || !shape->AsTriShape()) return false;
                if (std::strcmp(part, "Scabbard") == 0) {
                    if (!attach(shape, group.get(), shape->local)) return false;
                } else if (!attach(shape, stored[i].get(), shape->local) ||
                           !attach(shape, carried[i].get(), shape->local)) return false;
            }
        }
        belt->AttachChild(group.get());
        return true;
    }

public:
    bool waitingForGrip(Item right, Pose pose) const {
        return draw.waitingForGrip(right, pose);
    }

    void clear() {
        native.clear();
        duplicates.clear();
        scans = {};
        draw = {};
        if (belt && belt->parent) belt->parent->DetachChild(belt.get());
        if (grip && grip->parent) grip->parent->DetachChild(grip.get());
        belt.reset();
        grip.reset();
        for (auto& node : stored) node.reset();
        for (auto& node : carried) node.reset();
        lastItem = Item::none;
        lastPose = Pose::down;
    }

    // Перевірка після EquipObject та в задачі SKSE не запускає повторний перехід.
    void afterEquip(RE::PlayerCharacter& player, RE::TESObjectWEAP* const pair[2], std::int64_t now) {
        if (!belt || !belt->parent) return;
        auto* root = player.Get3D(false);
        if (!root || root->GetObjectByName("NPC Pelvis [Pelv]") != belt->parent) return;
        const auto& biped = player.GetBiped(false);
        if (biped) {
            for (auto& slot : biped->objects)
                if (slot.item == pair[0] || slot.item == pair[1]) native.hide(slot.partClone.get());
        }
        scanScabbards(root, now, true);
    }

    bool show(RE::PlayerCharacter& player, RE::TESObjectWEAP* const pair[2], Item right, Pose pose,
              std::int64_t now, bool switching, const std::string& fit) {
        auto* root = player.Get3D(false);
        const auto& biped = player.GetBiped(false);
        if (!root || !biped) {
            clear();
            return true;
        }
        auto* bone = root->GetObjectByName("NPC Pelvis [Pelv]");
        auto* pelvis = bone ? bone->AsNode() : nullptr;
        auto* joint = root->GetObjectByName("WEAPON");
        if (!joint) joint = root->GetObjectByName("Weapon");
        auto* weapon = joint ? joint->AsNode() : nullptr;
        if (!pelvis || !weapon) return false;
        if (!belt || belt->parent != pelvis || !grip || grip->parent != weapon) {
            clear();
            Node model;
            if (!fit.empty() && (RE::BSModelDB::Demand(fit.c_str(), model, {}) != RE::BSResource::ErrorCode::kNone || !model))
                return false;
            belt.reset(RE::NiNode::Create(2));
            grip.reset(RE::NiNode::Create(2));
            if (!belt || !grip || !addModel(0, pair[0]->GetModel(), model.get()) || !addModel(1, pair[1]->GetModel(), model.get())) {
                clear();
                return false;
            }
            belt->name = "Daisho_Belt";
            grip->name = "Daisho_Grip";
            pelvis->AttachChild(belt.get());
            weapon->AttachChild(grip.get());
            scans.wake(now);
            RE::NiUpdateData update{};
            belt->Update(update);
            grip->Update(update);
        }
        // Зберігаємо розмір із пояса незалежно від масштабу кисті XPMSSE.
        if (weapon->world.scale > .001f && pelvis->world.scale > .001f) {
            const auto scale = pelvis->world.scale / weapon->world.scale;
            if (std::abs(grip->local.scale - scale) > .0001f) {
                grip->local.scale = scale;
                RE::NiUpdateData update{};
                grip->Update(update);
            }
        }
        RE::NiAVObject* actual = nullptr;
        if (member(right)) {
            auto* form = pair[right == Item::two];
            for (auto& slot : biped->objects) {
                if (slot.item == form && slot.partClone) {
                    actual = slot.partClone.get();
                    break;
                }
            }
        }
        // Для повернення залишається штатний сигнал про перехід на пояс.
        Attachment attached = Attachment::unknown;
        if (actual && actual->parent && (pose == Pose::drawing || pose == Pose::lowering)) {
            attached = Attachment::belt;
            for (auto* parent = actual->parent; parent; parent = parent->parent) {
                if (parent == weapon || parent->name == "NPC R Hand [RHnd]") {
                    attached = Attachment::hand;
                    break;
                }
            }
        }
        const auto sample = pose == Pose::drawing || pose == Pose::up ?
            matchGrip(right, *weapon) : GripMatch{};
        const auto v = draw.step(right, pose, attached, sample, now);
        if (draw.fallback) {
            if (auto* log = RE::ConsoleLog::GetSingleton())
                log->Print("Daisho 0.8.1: draw fallback %s", right == Item::two ? "2H" : "1H");
        }
        scanScabbards(root, now, switching || right != lastItem || pose != lastPose ||
            pose == Pose::drawing || pose == Pose::lowering);
        native.update(actual, v.hideNative, scans.active(now));
        lastItem = right;
        lastPose = pose;
        for (int i = 0; i < 2; ++i) {
            const bool inHand = v.inHand == (i ? Item::two : Item::one);
            stored[i]->SetAppCulled(inHand);
            carried[i]->SetAppCulled(!inHand);
        }
        return true;
    }
};
}
