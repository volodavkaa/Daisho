#pragma once
#include "Session.h"
#include "Diagnostics.h"
#include "MotionLog.h"
#include "DrawSync.h"
#include "RearBelt.h"
#include "HipSupport.h"
#include "HipGuide.h"
#include "RearBeltGuide.h"
#include "BackCatch.h"
#include "HandView.h"
#include "Scabbards.h"
#include <RE/Skyrim.h>
#include <RE/B/BSModelDB.h>
#include <RE/P/PlayerCamera.h>
#include <format>

namespace daisho {
class Display {
    using Node = RE::NiPointer<RE::NiNode>;
    Node belt, grip, mountBone, weaponBone, leftHand, rightHand, chest;
    // Зміна посадки перебудовує вузли та скидає цей спільний трекер.
    glide::Tracker tracker;
    struct GlideLog {
        std::int64_t start{}, last{}, maxGap{}, event=-1, transfer=-1, visible=-1;
        int ticks{}, missing{}, bridged{}, reverted{}, rejected{}, changes{}, guided{};
        bool upper{};
        float lastKey=-1.f;
        float maxPalmShift{};
        Item item{};
        Pose motion{};
    } glideLog;
    static constexpr const char* poseNames[]={"down","drawing","up","lowering"};
    MotionLog transition;
    RE::NiTransform mountRest[2];
    Item movedItem = Item::none;
    CarryStyle mountedStyle = CarryStyle::hip;
    bool mountedFemale{};
    RE::NiPointer<RE::NiAVObject> firstArm;
    std::int64_t nextBones{}, nextDiscovery{};
    std::string issue;
    bool bad(const char* reason) {
        issue = reason;
        return false;
    }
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
        const float across = GripMatch::crossing(mountedStyle, right, delta.translate.z);
        return {delta.translate.SqrLength(), .5f * (r[0][0] + r[1][1] + r[2][2] - 1.f), delta.translate.y, across};
    }

    static ShapeKey shapeKey(RE::NiAVObject* obj) {
        auto* tri = obj->AsTriShape();
        if (!tri) return {};
        const auto& counts = tri->GetTrishapeRuntimeData();
        const auto& bound = tri->GetModelData().modelBound;
        const auto& data = tri->GetGeometryRuntimeData();
        auto* effect = data.properties[RE::BSGeometry::States::kEffect].get();
        auto* shader = netimmerse_cast<RE::BSShaderProperty*>(effect);
        auto* material = shader ? shader->material : nullptr;
        std::uint64_t diffuse = 0;
        if (material && material->GetType() == RE::BSShaderMaterial::Type::kLighting) {
            auto* lighting = static_cast<RE::BSLightingShaderMaterialBase*>(material);
            if (lighting->textureSet) {
                const char* path = lighting->textureSet->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse);
                if (path) diffuse = textureKey(path);
            }
            if (!diffuse && lighting->diffuseTexture) diffuse = textureKey(lighting->diffuseTexture->name);
        }
        return {data.rendererData, counts.vertexCount, counts.triangleCount, bound.center.x,
                bound.center.y, bound.center.z, bound.radius, diffuse};
    }

    void scanScabbards(RE::NiAVObject* root, RE::BipedAnim& biped, RE::TESObjectWEAP* const pair[2],
                       std::int64_t now, bool moving, bool changed) {
        // Зміни стану та відкладене приєднання Scb іншими модами.
        // Поза переходами шукаємо нові гілки двічі на секунду.
        const bool refresh = changed || now >= nextDiscovery;
        const bool attached = !refresh && scans.mountsChanged(duplicates.mounts);
        if (!scans.due(now, moving, changed, attached || refresh)) {
            duplicates.maintain();
            return;
        }
        std::vector<RE::NiPointer<RE::NiAVObject>> parts;
        std::vector<RE::NiAVObject*> foreign;
        for (const auto& slot : biped.objects) {
            if (!slot.item || !slot.partClone) continue;
            if (slot.item == pair[0] || slot.item == pair[1]) parts.push_back(slot.partClone);
            else foreign.push_back(slot.partClone.get());
        }
        auto skip = [&](auto* obj) {
            return std::find(foreign.begin(), foreign.end(), obj) != foreign.end();
        };
        if (refresh) {
            duplicates.discover(root, belt.get(), grip.get(), skip);
            scans.mountsChanged(duplicates.mounts);
            nextDiscovery = now + (changed ? 80 : 500);
        }
        const auto before = diagnostics.debug ? duplicates.count() : 0;
        duplicates.scan(parts, duplicates.mounts, shapeKey, scans.active(now), skip);
        if (diagnostics.debug && (changed || before != duplicates.count())) {
            diagnostics.trace("Hidden scabbards " + std::to_string(duplicates.count()) +
                              ", mounts " + std::to_string(duplicates.mounts.size()));
            duplicates.describe([](RE::NiAVObject* obj) {
                std::string path = obj->name.c_str();
                for (int i = 0; i < 5 && obj->parent; ++i) {
                    obj = obj->parent;
                    path += " < ";
                    path += obj->name.c_str();
                }
                diagnostics.trace(path);
            });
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

    // R2 у просторі NPC Spine2 [Spn2]. Другий набір враховує motion_mount.py.
    static RE::NiTransform backPlacement(int i, bool female) {
        struct Mount { float rotation[3][3]; float x, y, z; };
        static constexpr Mount r2[2][2] = {
            {
                {{{-.85264016f,-.52248882f,.00319174f},{-.08173678f,.12734641f,-.98848469f},{.51606574f,-.84308263f,-.15128722f}},
                 15.50890645f,-20.71533788f,22.44781618f},
                {{{.906520f,-.390731f,.159844f},{-.111315f,.143999f,.983297f},{-.407222f,-.909172f,.087044f}},
                 13.341749f,-16.824497f,33.032097f}
            },
            {
                {{{-.85264016f,-.52248882f,.00319174f},{-.02506850f,.03480574f,-.99907964f},{.52189685f,-.85193544f,-.04277478f}},
                 15.50890645f,-17.65259391f,24.74473056f},
                {{{.906520f,-.390731f,.159844f},{-.15498637f,.04416440f,.98692882f},{-.39268309f,-.91944491f,-.02052183f}},
                 13.341749f,-12.6326013f,34.8425183f}
            }
        };
        const auto& m = r2[female][i];
        RE::NiTransform t;
        std::memcpy(t.rotate.entry, m.rotation, sizeof(t.rotate.entry));
        t.translate = RE::NiPoint3{m.x, m.y, m.z};
        return t;
    }

    static RE::NiTransform rearTransform(const rear::Mount& data) {
        RE::NiTransform result;
        data.matrix(result.rotate.entry);
        const auto& p = data.position;
        result.translate = RE::NiPoint3{p[0],p[1],p[2]};
        return result;
    }

    bool features(rear::Features& actual, bool upper=false) const {
        const auto* bone=upper ? chest.get() : mountBone.get();
        const bool valid = bone && leftHand && (!upper || rightHand) &&
                           bone->world.scale > .001f && weaponBone->world.scale > .001f;
        if (valid) {
            const auto inv = bone->world.Invert();
            const auto weapon = inv * weaponBone->world;
            const auto left = inv * leftHand->world.translate;
            const auto p = upper ? inv * rightHand->world.translate : weapon.translate;
            const auto& r = weapon.rotate.entry;
            actual = {{p.x,p.y,p.z,left.x,left.y,left.z,10*r[0][1],10*r[1][1],10*r[2][1]}};
        }
        return valid;
    }

    bool applyOffset(Item item, const glide::Frame& frame, const rear::Mount& follow={},
                   glide::Guide guide={}, const rear::Mount& correction={}) {
        const int i = item == Item::two;
        auto* storedModel = stored[i].get();
        auto* group = storedModel ? storedModel->parent : nullptr;
        if (!group || group->parent != belt.get()) return false;
        auto local = frame.mount.moved() ? mountRest[i]*rearTransform(frame.mount) : mountRest[i];
        if (follow.moved()) local=rearTransform(follow)*local;
        bool guided=guide.weight>0;
        if (guided && guide.weight<1) {
            // Лише на вільному кінці траєкторії враховуємо змішану позу
            // правої руки. Батьківський вузол та масштаб не змінюємо.
            if (weaponBone && belt->world.scale>.001f && local.scale>.001f) {
                const auto live=(belt->world*local).Invert()*weaponBone->world;
                const float p[]={live.translate.x,live.translate.y,live.translate.z};
                guided=glide::blendToHand(guide,live.rotate.entry,p);
            } else guided=false;
        }
        auto slide = rearTransform(guided ? guide.slide : frame.slide);
        if (correction.moved()) slide=rearTransform(correction)*slide;
        if (!(group->local == local) || !(storedModel->local == slide)) {
            group->local = local;
            storedModel->local = slide;
            RE::NiUpdateData update{};
            group->Update(update);
        }
        return guided;
    }

    void finishGlideLog(Pose pose) {
        if (glideLog.ticks && member(glideLog.item)) {
            diagnostics.trace(std::format(
                "{}Glide {} {} {} ms={} ticks={} maxGapMs={} missing={} bridged={} eventMs={} contactMs={} endPose={} lastKey={:.1f} reverted={} rejected={} visibleMs={} changes={} palmShiftMax={:.2f} guided={}",
                mountedStyle==CarryStyle::rearBelt ? "W3 " : mountedStyle==CarryStyle::back ? "R2 " : "",
                glideLog.item==Item::one ? "1H" : "2H", glideLog.motion==Pose::drawing ? "draw" : "sheathe",
                glideLog.upper ? "chest" : mountedStyle==CarryStyle::rearBelt ? "spine1" : "pelvis",glideLog.last-glideLog.start,glideLog.ticks,glideLog.maxGap,
                glideLog.missing,glideLog.bridged,glideLog.event,glideLog.transfer,poseNames[static_cast<int>(pose)],
                glideLog.lastKey,glideLog.reverted,glideLog.rejected,glideLog.visible,glideLog.changes,glideLog.maxPalmShift,glideLog.guided));
        }
        glideLog={};
    }

    glide::Frame animateGlide(Item item, Pose pose, std::int64_t now, bool drawMarker, bool sheatheMarker,
                            Attachment nativeAttachment, rear::Mount& follow) {
        if (!(pose==Pose::down && tracker.returning(item)))
            pose = rear::edge(lastItem,lastPose,item,pose);
        glide::Frame frame;
        const bool back=mountedStyle==CarryStyle::back;
        if (pose==Pose::drawing || pose==Pose::lowering || tracker.tracking()) {
            rear::Features actual{};
            const bool upper=features(actual,true);
            // На останньому кадрі напрямок належить попередньому руху.
            // Не перетворюємо скасоване вкладання на «draw 0 ms».
            const auto motion=pose==Pose::drawing || pose==Pose::lowering ? pose : tracker.direction();
            const bool drawMotion=motion==Pose::drawing;
            const bool marker=drawMotion ? drawMarker : sheatheMarker;
            const bool wasTracking=tracker.tracking();
            frame = tracker.step(item,pose,mountedFemale,now,upper || (!back && features(actual)) ? &actual : nullptr,
                             upper ? &actual : nullptr,marker,nativeAttachment,
                             back ? r2::set : mountedStyle==CarryStyle::rearBelt ? w3::set : glide::hipSet);
            // Підтримка піхов лівою рукою потрібна навіть з вимкненою діагностикою.
            const bool tracking = wasTracking || tracker.tracking();
            if (diagnostics.debug && tracking) {
                if (!wasTracking || item!=glideLog.item || glideLog.motion!=motion) {
                    finishGlideLog(lastPose);
                    glideLog.start=glideLog.last=now;
                    glideLog.item=item;
                    glideLog.motion=motion;
                }
                ++glideLog.ticks;
                glideLog.upper=upper;
                glideLog.rejected=std::max(glideLog.rejected,tracker.outliers());
                glideLog.maxGap=std::max(glideLog.maxGap,now-glideLog.last);
                glideLog.last=now;
                glideLog.missing+=!frame.matched();
                glideLog.bridged+=frame.bridged;
                glideLog.reverted+=!drawMotion && pose==Pose::up;
                if (frame.matched()) glideLog.lastKey=frame.index;
                if (marker && glideLog.event<0) glideLog.event=now-glideLog.start;
                if (glideLog.transfer<0 && frame.attachment==(drawMotion ? Attachment::hand : Attachment::belt))
                    glideLog.transfer=now-glideLog.start;
            }
            if (tracking && !back && frame.matched() && upper && mountBone && mountBone->world.scale>.001f) {
                const int n=4*int(mountedFemale)+2*int(item==Item::two)+int(!drawMotion);
                const auto inverseMount=mountBone->world.Invert();
                const auto hand=inverseMount*leftHand->world;
                const auto palm=hand.translate+hand.rotate*RE::NiPoint3{.1f,-1.7f,7.75f};
                const auto torso=inverseMount.rotate*chest->world.rotate;
                glide::SupportPose live{{palm.x,palm.y,palm.z},{}};
                std::memcpy(live.chest,torso.entry,sizeof(live.chest));
                float shift{};
                follow=mountedStyle==CarryStyle::rearBelt ?
                    glide::supportAt(w3::supportPoses[n],frame.index,live,shift,w3::supportWeight(n,frame.index)) :
                    glide::support(n,frame.index,live,shift);
                if (diagnostics.debug) glideLog.maxPalmShift=std::max(glideLog.maxPalmShift,shift);
            }
        } else {
            tracker = {};
        }
        return frame;
    }

    bool placeGlide(Item item, Pose pose, bool inHand, bool fitted, const glide::Frame& frame,
                  const rear::Mount& follow) {
        if (mountedStyle==CarryStyle::back) {
            r2::Placement placement;
            if (inHand && member(item) && frame.attachment==Attachment::hand &&
                mountBone && mountBone->world.scale>.001f && weaponBone && weaponBone->world.scale>.001f) {
                const auto live=(mountBone->world*mountRest[item==Item::two]).Invert()*weaponBone->world;
                const auto& t=live.translate;
                glide::SupportPose actual{{t.x,t.y,t.z},{}};
                std::memcpy(actual.chest,live.rotate.entry,sizeof(actual.chest));
                placement=tracker.direction()==Pose::lowering ?
                    r2::place(r2::returning(item,mountedFemale),frame.index,actual) :
                    r2::place(r2::path(item,mountedFemale),frame.index,actual);
                if (diagnostics.debug) glideLog.maxPalmShift=std::max(glideLog.maxPalmShift,placement.shift);
            }
            if (member(movedItem) && (!placement.active || movedItem!=item)) applyOffset(movedItem,{});
            movedItem=placement.active ? item : Item::none;
            const bool guided=placement.active && applyOffset(item,{},{},{placement.slide,1.f},placement.correction);
            if (diagnostics.debug && guided) ++glideLog.guided;
            return guided;
        }
        const auto guideFor=mountedStyle==CarryStyle::rearBelt ? w3::guideFor : glide::guideFor;
        const auto guide=guideFor(item,tracker.direction(),pose,frame.attachment,frame.index,inHand,fitted);
        const auto moving = guide.weight>0 || frame.mount.moved() || frame.slide.moved() || follow.moved() ? item : Item::none;
        if (member(movedItem) && movedItem!=moving) applyOffset(movedItem,{});
        const bool guided=member(moving) && applyOffset(moving,frame,follow,guide);
        if (diagnostics.debug && guided && inHand) ++glideLog.guided;
        movedItem=moving;
        return guided && inHand;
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
        if (tri->GetGeometryRuntimeData().skinInstance) return bad("skinned geometry is unsupported");
        if (scb) {
            auto key = shapeKey(obj);
            if (!key.vertices || !key.triangles) return bad("empty Scb geometry");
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
            return bad("cannot load weapon NIF");
        Node group{RE::NiNode::Create(2)};
        stored[i].reset(RE::NiNode::Create(3));
        carried[i].reset(RE::NiNode::Create(3));
        if (!group || !stored[i] || !carried[i]) return false;
        // Зберігаємо назви вузлів E для сумісності. Вони позначають місце.
        group->name = i ? "Daisho_2H" : "Daisho_1H";
        group->AttachChild(stored[i].get());
        carried[i]->SetAppCulled(true);
        grip->AttachChild(carried[i].get());
        unsigned blades = 0;
        const auto before = duplicates.keys.size();
        for (auto& child : model->GetChildren())
            if (!collect(child.get(), model->local, false, i, group.get(), flow != nullptr, blades)) return false;
        if (duplicates.keys.size() == before) return bad("missing Scb");
        if (!flow) {
            if (!blades) return bad("missing visible blade");
            if (mountedStyle == CarryStyle::rearBelt)
                group->local = rearTransform(rear::anchors[mountedFemale][i]);
            else
                group->local = mountedStyle == CarryStyle::back ? backPlacement(i, mountedFemale) : placement(i);
        } else {
            auto* anchor = flow->GetObjectByName(i ? "2H - Lower" : "1H - Upper");
            if (!anchor || !anchor->AsNode()) return bad("missing fitted anchor");
            group->local = anchor->local;
            const std::string prefix = i ? "2H " : "1H ";
            for (const char* part : {"Blade", "Handle", "Guard", "Scabbard"}) {
                auto* shape = anchor->GetObjectByName((prefix + part).c_str());
                if (!shape || !shape->AsTriShape()) {
                    issue = "missing fitted shape " + prefix + part;
                    return false;
                }
                if (std::strcmp(part, "Scabbard") == 0) {
                    if (!attach(shape, group.get(), shape->local)) return false;
                } else if (!attach(shape, stored[i].get(), shape->local) ||
                           !attach(shape, carried[i].get(), shape->local)) return false;
            }
        }
        mountRest[i]=group->local;
        belt->AttachChild(group.get());
        return true;
    }

public:
    const std::string& reason() const { return issue; }
    bool returningToBelt(Item item) const { return tracker.returning(item); }
    int guidedReturnTicks() const { return glideLog.motion==Pose::lowering ? glideLog.guided : 0; }
    bool waitingForGrip(Item right, Pose pose) const {
        return draw.waitingForGrip(right, pose) || tracker.blocks(right,pose);
    }

private:
    void releaseNodes() {
        native.clear();
        duplicates.clear();
        scans = {};
        movedItem=Item::none;
        leftHand.reset();
        rightHand.reset();
        chest.reset();
        if (belt && belt->parent) belt->parent->DetachChild(belt.get());
        if (grip && grip->parent) grip->parent->DetachChild(grip.get());
        belt.reset();
        grip.reset();
        mountBone.reset();
        weaponBone.reset();
        firstArm.reset();
        nextBones = nextDiscovery = 0;
        for (auto& node : stored) node.reset();
        for (auto& node : carried) node.reset();
    }

    void clearModel() {
        releaseNodes();
        draw = {};
        tracker = {};
        glideLog = {};
        lastItem = Item::none;
        lastPose = Pose::down;
    }

public:
    void clear() {
        clearModel();
        transition = {};
    }

    // Перевірка після EquipObject та в задачі SKSE не запускає повторний перехід.
    void afterEquip(RE::PlayerCharacter& player, RE::TESObjectWEAP* const pair[2], std::int64_t now) {
        if (!belt || !belt->parent) return;
        auto* root = player.Get3D(false);
        if (!root || !attachedTo(belt.get(), root)) return;
        const auto& biped = player.GetBiped(false);
        if (biped) {
            for (auto& slot : biped->objects)
                if (slot.item == pair[0] || slot.item == pair[1]) native.hide(slot.partClone.get());
            scanScabbards(root, *biped, pair, now, true, true);
        }
    }

    Shown show(RE::PlayerCharacter& player, RE::TESObjectWEAP* const pair[2], Item right, Pose pose,
              std::int64_t now, bool switching, const std::string& fit, bool marker, bool sheatheMarker,
              CarryStyle style, bool movingHip, const MovementSample& movement) {
        auto* root = player.Get3D(false);
        const auto& biped = player.GetBiped(false);
        if (!root || !biped) {
            issue = "player 3D or biped unavailable";
            return Shown::unavailable;
        }
        auto getNode = [root](const char* name) {
            auto* obj = root->GetObjectByName(name);
            return obj ? obj->AsNode() : nullptr;
        };
        const bool back = style == CarryStyle::back;
        const bool rearBelt = style == CarryStyle::rearBelt;
        auto* mount = mountBone.get();
        auto* weapon = weaponBone.get();
        auto* left = leftHand.get();
        auto* wrist=rightHand.get();
        auto* torso=chest.get();
        const bool refresh = mountedStyle != style || now >= nextBones ||
                             !attachedTo(mount, root) || !attachedTo(weapon, root) ||
                             (left && !attachedTo(left, root)) ||
                             (wrist && !attachedTo(wrist,root)) || (torso && !attachedTo(torso,root));
        bool female = mountedFemale;
        if (refresh) {
            const auto* base = player.GetActorBase();
            female = base && base->GetSex() == RE::SEX::kFemale;
            const char* bone = rearBelt ? "NPC Spine1 [Spn1]" : back ? "NPC Spine2 [Spn2]" : "NPC Pelvis [Pelv]";
            mount = getNode(bone);
            left = getNode("NPC L Hand [LHnd]");
            wrist=getNode("NPC R Hand [RHnd]");
            torso=back ? mount : getNode("NPC Spine2 [Spn2]");
            if (rearBelt && !left) {
                issue = "missing NPC L Hand [LHnd]";
                return Shown::unavailable;
            }
            weapon = getNode("WEAPON");
            if (!weapon) weapon = getNode("Weapon");
            if (!mount || !weapon) {
                issue = std::string("missing ") + (!mount ? bone : "WEAPON");
                return Shown::unavailable;
            }
        }
        const bool rebuild = mountedStyle != style || mountedFemale != female || left != leftHand.get() ||
                             !belt || belt->parent != mount || !grip || grip->parent != weapon;
        if (rebuild) {
            // Session скидає стан при зміні пари. Під час тієї ж зміни G
            // замінюємо всі вузли, але зберігаємо фазу руху й час події.
            if (rearBelt && switching && mountedStyle==style && mountedFemale==female &&
                right==lastItem && member(right) && (lastPose==Pose::lowering || tracker.returning(right)) &&
                (pose==Pose::lowering || pose==Pose::down)) {
                releaseNodes();
                diagnostics.trace("W3 kept return during node rebuild");
            } else clearModel();
            issue.clear();
            mountedStyle = style;
            mountedFemale = female;
            Node model;
            // Fitted NIF задає геометрію E. R2 та W3 використовують обидві початкові WEAP.
            if (style == CarryStyle::hip && !fit.empty() && (RE::BSModelDB::Demand(fit.c_str(), model, {}) != RE::BSResource::ErrorCode::kNone || !model)) {
                issue = "cannot load fitted NIF " + fit;
                return Shown::badModel;
            }
            belt.reset(RE::NiNode::Create(2));
            grip.reset(RE::NiNode::Create(2));
            if (!belt || !grip) {
                issue = "cannot create attachment nodes";
                return Shown::unavailable;
            }
            for (int i = 0; i < 2; ++i) {
                const auto* path = pair[i]->GetModel();
                if (!addModel(i, path, model.get())) {
                    issue = std::string(i ? "inner " : "outer ") + (path ? path : "(empty)") +
                        " - " + (issue.empty() ? "cannot clone geometry" : issue);
                    if (model) issue += " (fit " + fit + ")";
                    return Shown::badModel;
                }
            }
            mountBone.reset(mount);
            weaponBone.reset(weapon);
            leftHand.reset(left);
            belt->name = back ? "Daisho_Back" : "Daisho_Belt";
            grip->name = "Daisho_Grip";
            mount->AttachChild(belt.get());
            weapon->AttachChild(grip.get());
            scans.wake(now);
            RE::NiUpdateData update{};
            belt->Update(update);
            grip->Update(update);
        }
        if (refresh || rebuild) {
            rightHand.reset(wrist);
            chest.reset(torso);
            nextBones = now + 1000;
        }
        // Зберігаємо розмір комплекту незалежно від масштабу кисті XPMSSE.
        if (weapon->world.scale > .001f && mount->world.scale > .001f) {
            const auto scale = mount->world.scale / weapon->world.scale;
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
        Attachment animated = Attachment::unknown;
        glide::Frame glideFrame{};
        rear::Mount follow{};
        const bool drawMarker = marker && !rebuild && right == lastItem;
        if (diagnostics.debug) {
            if (auto line=transition.observe(right,pose,now,movement,style,movingHip,switching,marker,sheatheMarker))
                diagnostics.trace(*line);
        }
        if (style==CarryStyle::hip && movingHip) {
            // У Flow 1.4.1 немає рухомих піхов. Не застосовуємо таблицю
            // іншого кліпу. Момент передачі визначає Skyrim.
            if (member(movedItem)) applyOffset(movedItem,{});
            movedItem=Item::none;
            if (glideLog.ticks || tracker.tracking()) {
                tracker={};
                finishGlideLog(lastPose);
            }
        } else {
            glideFrame=animateGlide(right,pose,now,drawMarker,sheatheMarker && right==lastItem && member(right),attached,follow);
            animated=glideFrame.attachment;
        }
        const auto sample = !movingHip && (pose == Pose::drawing || pose == Pose::up) ?
            matchGrip(right, *weapon) : GripMatch{};
        const bool waiting = draw.onBelt(right);
        const auto v = draw.step(right, pose, attached, sample, now, drawMarker, animated, movingHip);
        const bool guided=!movingHip &&
            placeGlide(right,pose,v.inHand==right,!rearBelt && !fit.empty(),glideFrame,follow);
        if (diagnostics.debug && glideLog.ticks) {
            // Висновок трекера й фактичне перемикання видимості можуть
            // розійтися при скасуванні. Рахуємо також рух у зворотний бік.
            if (right==lastItem && right==glideLog.item && waiting==(v.inHand==right)) {
                if (!glideLog.changes++) glideLog.visible=now-glideLog.start;
            }
            if (!tracker.tracking()) finishGlideLog(pose);
        }
        const bool transferred = waiting && v.inHand == right;
        if (diagnostics.debug && member(right) && (marker || transferred)) {
            diagnostics.trace(
                std::format("Draw {} {:08X} {} ms gap={:.2f} cos={:.3f} best={:.2f}",
                    draw.fallback ? "fallback" : draw.usedMarker ? "weaponDraw" :
                    transferred ? "geometry" : "unused marker",
                    pair[right == Item::two]->GetFormID(), draw.elapsedMs(), std::sqrt(sample.distanceSq),
                    sample.cosine, draw.closestScore()));
        }
        scanScabbards(root, *biped, pair, now, switching || pose == Pose::drawing || pose == Pose::lowering,
                      rebuild || right != lastItem || pose != lastPose);
        native.update(actual, v.hideNative, scans.active(now));
        lastItem = right;
        lastPose = pose;
        const auto* camera = member(v.inHand) ? RE::PlayerCamera::GetSingleton() : nullptr;
        auto* first = camera && camera->IsInFirstPerson() ? player.Get3D(true) : nullptr;
        showPair(v, hasFirstPersonHand(first, root, firstArm), stored, carried,guided);
        return Shown::ok;
    }
};
}
