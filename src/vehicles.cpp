#include "vehicles.h"
#include "car_look.h"
#include "vehicle_build.h"
#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

constexpr size_t kMaxCachedCars = 26; // 12 fighters, their replacements and the garage preview

void FreeModel(Model& m) {
    if (m.meshCount > 0) UnloadModel(m);
    m = Model{};
}

void ApplyPartBendTransform(const VehiclePartModel& part, float dmg, float sideBias,
                            float speedFrac, float animTime, uint32_t seed, int slotSalt) {
    if (dmg < kVisDmg.tier2BendThresh) return;
    float t = std::clamp((dmg - kVisDmg.tier2BendThresh) /
                         std::max(0.05f, kVisDmg.tier3DetachThresh - kVisDmg.tier2BendThresh),
                         0.0f, 1.0f);
    float dirSign = (std::fabs(sideBias) > 0.05f) ? ((sideBias >= 0.0f) ? 1.0f : -1.0f)
                                                  : (((seed + static_cast<uint32_t>(slotSalt)) & 1u) ? 1.0f : -1.0f);
    float phase   = static_cast<float>((seed + static_cast<uint32_t>(slotSalt) * 73u) & 255u) * 0.08f;
    float flutter = std::sin(animTime * (26.0f + 16.0f * speedFrac) + phase)
                  * kVisDmg.vibrationAmpRad * t * (0.32f + 0.68f * speedFrac);
    float rollDeg  = (dirSign * kVisDmg.maxBendAngleRad * t + flutter) * RAD2DEG;
    float pitchDeg = (-kVisDmg.maxBendAngleRad * 0.58f * t + flutter * 0.65f) * RAD2DEG;
    float yawDeg   = (dirSign * kVisDmg.maxBendAngleRad * 0.45f * t + flutter * 0.45f) * RAD2DEG;
    float droopY   = -0.065f * t;

    rlTranslatef(part.pivot.x, part.pivot.y + droopY, part.pivot.z);
    rlRotatef(yawDeg,   0.0f, 1.0f, 0.0f);
    rlRotatef(rollDeg,  0.0f, 0.0f, 1.0f);
    rlRotatef(pitchDeg, 1.0f, 0.0f, 0.0f);
    rlTranslatef(-part.pivot.x, -part.pivot.y, -part.pivot.z);
}

void DrawIf(const Model& m, Color tint) {
    if (m.meshCount > 0) DrawModel(m, { 0, 0, 0 }, 1.0f, tint);
}

} // namespace

// ============================================================================
// Assets
// ============================================================================

template <typename F>
void VehicleAssets::ForEachModel(VehicleModelSet& s, F f) {
    for (Model* m : { &s.primaryBody, &s.accentBody, &s.cabinPrimaryBody, &s.cabinDetailBody, &s.detailBody,
                      &s.glassBody, &s.frontWheel, &s.rearWheel, &s.frontHub, &s.rearHub }) f(*m);
    for (VehiclePartModel* p : { &s.frontPart, &s.rearPart, &s.mirrorLeft, &s.mirrorRight }) { f(p->primary); f(p->detail); }
}

template <typename F>
void VehicleAssets::ForEachShared(F f) {
    WeaponModelSet& w = weapons_;
    for (Model* m : { &w.turretBase, &w.turretBarrel, &w.rocket, &w.missile, &w.microRocket, &w.mine, &w.rocketPod, &w.missileRail,
                      &w.orbitalPod, &w.empCoil, &w.nitroRig, &w.weaponCrate, &w.repairKit,
                      &civilSedan_, &civilVan_, &droneBody_, &droneGlow_ }) f(*m);
}

void VehicleAssets::Build() {
    BuildWeaponModels(weapons_);
    BuildTrafficModels(civilSedan_, civilVan_, droneBody_, droneGlow_);
}

void VehicleAssets::Unload() {
    for (auto& c : cars_) ForEachModel(c.second->set, FreeModel);
    cars_.clear();
    ForEachShared(FreeModel);
}

void VehicleAssets::ApplyShader(Shader shader) {
    shader_    = shader;
    hasShader_ = true;
    auto apply = [&](Model& m) { if (m.meshCount > 0) m.materials[0].shader = shader; };
    for (auto& c : cars_) ForEachModel(c.second->set, apply);
    ForEachShared(apply);
}

const VehicleModelSet& VehicleAssets::GetCar(DmArchetype arch, int look) const {
    const uint32_t key = (static_cast<uint32_t>(arch) << 17) | (static_cast<uint32_t>(look) & 0x1FFFFu);
    ++useClock_;
    auto it = cars_.find(key);
    if (it == cars_.end()) {
        if (cars_.size() >= kMaxCachedCars) {
            auto oldest = cars_.begin();
            for (auto c = cars_.begin(); c != cars_.end(); ++c) if (c->second->lastUse < oldest->second->lastUse) oldest = c;
            rlDrawRenderBatchActive();
            ForEachModel(oldest->second->set, FreeModel);
            cars_.erase(oldest);
        }
        auto car = std::make_unique<CachedCar>();
        BuildCarModels(car->set, arch, MakeCarLook(arch, look & 0x1FFFF));
        if (hasShader_) ForEachModel(car->set, [&](Model& m) { if (m.meshCount > 0) m.materials[0].shader = shader_; });
        it = cars_.emplace(key, std::move(car)).first;
    }
    it->second->lastUse = useClock_;
    return it->second->set;
}

// ============================================================================
// Drawing. WalkCar visits every visible piece once, in place: the coloured pass and the ink pass share it
// ============================================================================

namespace { enum class Tint { Primary, Accent, Plain }; }

template <typename D>
void VehicleAssets::WalkCar(const VehicleModelSet& v, const CarDrawState& st, D draw) const {
    using L = VehicleMaterialLayer;
    const VehicleVisualDamage none{};
    const VehicleVisualDamage& d = st.damage ? *st.damage : none;
    const float bias = d.left - d.right;
    auto part = [&](const VehiclePartModel& p, const Model& m, float dmg, float side, int salt, L layer, Tint tint) {
        if (!p.valid || m.meshCount <= 0) return;
        rlPushMatrix();
        ApplyPartBendTransform(p, dmg, side, d.speedFrac, d.animTime, d.seed, salt);
        draw(m, layer, tint);
        rlPopMatrix();
    };

    draw(v.primaryBody, L::Paint, Tint::Primary);
    if (!st.cockpit) draw(v.cabinPrimaryBody, L::Paint, Tint::Primary);
    if (!d.rearDetached) part(v.rearPart, v.rearPart.primary, d.rear, bias, 2, L::Paint, Tint::Primary);
    draw(v.accentBody, L::Accent, Tint::Accent);

    draw(v.detailBody, L::Detail, Tint::Plain);
    if (!st.cockpit) draw(v.cabinDetailBody, L::Detail, Tint::Plain);
    if (!d.frontDetached)   part(v.frontPart,   v.frontPart.detail,   d.front, bias,  1, L::Detail, Tint::Plain);
    if (!d.rearDetached)    part(v.rearPart,    v.rearPart.detail,    d.rear,  bias,  2, L::Detail, Tint::Plain);
    if (!d.mirrorLDetached) part(v.mirrorLeft,  v.mirrorLeft.detail,  d.left,  1.0f,  3, L::Detail, Tint::Plain);
    if (!d.mirrorRDetached) part(v.mirrorRight, v.mirrorRight.detail, d.right, -1.0f, 4, L::Detail, Tint::Plain);

    auto at = [&](const Model& m, Vector3 p, float s = 1.0f) {
        rlPushMatrix();
        rlTranslatef(p.x, p.y, p.z);
        if (s != 1.0f) rlScalef(s, s, s);
        draw(m, L::Detail, Tint::Plain);
        rlPopMatrix();
    };
    if (!st.cockpit) {
        // Rotary cannon: the cradle kicks back a little at every shot
        rlPushMatrix();
        rlTranslatef(v.turretPivot.x, v.turretPivot.y, v.turretPivot.z);
        rlRotatef(-st.turretYaw * RAD2DEG, 0.0f, 1.0f, 0.0f);
        draw(weapons_.turretBase, L::Detail, Tint::Plain);
        rlTranslatef(0.0f, kGatlingAxisY, -0.07f * st.recoil);
        rlRotatef(st.turretSpin * RAD2DEG, 0.0f, 0.0f, 1.0f);
        draw(weapons_.turretBarrel, L::Detail, Tint::Plain);
        rlPopMatrix();

        // Secondary weapon: its launcher and the rounds still loaded are really on the car
        if (st.ammo > 0 && !st.farAway) {
            const Vector3 l = v.mountSide, r{ -l.x, l.y, l.z };
            switch (st.weapon) {
                case DmWeaponKind::Rockets:
                    at(weapons_.rocketPod, l); at(weapons_.rocketPod, r);
                    for (int i = 0; i < std::min(4, st.ammo); ++i) {
                        const Vector3 m = (i & 1) ? r : l;
                        at(weapons_.rocket, { m.x, m.y + ((i & 2) ? 0.085f : -0.085f), m.z + 0.10f }, 0.98f);
                    }
                    break;
                case DmWeaponKind::HomingMissiles:
                    at(weapons_.missileRail, l); at(weapons_.missileRail, r);
                    for (int i = 0; i < std::min(2, st.ammo); ++i) { const Vector3 m = (i & 1) ? r : l; at(weapons_.missile, { m.x, m.y + 0.03f, m.z + 0.05f }); }
                    break;
                case DmWeaponKind::SuperOrbital:
                    at(weapons_.orbitalPod, { l.x + 0.06f, l.y + 0.05f, l.z }); at(weapons_.orbitalPod, { r.x - 0.06f, r.y + 0.05f, r.z });
                    break;
                case DmWeaponKind::Mines:
                    for (int i = 0; i < std::min(3, st.ammo); ++i) at(weapons_.mine, { v.mountRear.x, v.mountRear.y + 0.16f * static_cast<float>(i), v.mountRear.z }, 0.62f);
                    break;
                case DmWeaponKind::Emp:      at(weapons_.empCoil,  v.mountRear); break;
                case DmWeaponKind::NitroRam: at(weapons_.nitroRig, v.mountRear); break;
                default: break;
            }
        }
    }

    for (const auto& w : v.wheels) {
        rlPushMatrix();
        rlTranslatef(w.offset.x, w.offset.y, w.offset.z);
        if (w.isFront) rlRotatef(-st.steerAngle * RAD2DEG, 0.0f, 1.0f, 0.0f);
        if (w.offset.x < 0.0f) rlRotatef(180.0f, 0.0f, 1.0f, 0.0f);
        if (!st.farAway) draw(w.isFront ? v.frontHub : v.rearHub, L::Detail, Tint::Plain);
        rlRotatef((w.offset.x < 0.0f ? -st.wheelSpin : st.wheelSpin) * RAD2DEG, 1.0f, 0.0f, 0.0f);
        draw(w.isFront ? v.frontWheel : v.rearWheel, L::Wheel, Tint::Plain);
        rlPopMatrix();
    }
}

void VehicleAssets::DrawCar(const CarDrawState& st, VehicleLayerHook hook, void* hookUserData) const {
    const VehicleModelSet& v = GetCar(st.arch, st.look);
    const CarLook look = MakeCarLook(st.arch, st.look);
    const Color soot{ 58, 54, 52, 255 };
    rlPushMatrix();
    rlMultMatrixf(MatrixToFloat(st.world));
    WalkCar(v, st, [&](const Model& m, VehicleMaterialLayer layer, Tint tint) {
        if (m.meshCount <= 0) return;
        if (hook) hook(layer, hookUserData);
        const Color c = st.charred ? soot : (tint == Tint::Primary ? look.primary : (tint == Tint::Accent ? look.secondary : WHITE));
        DrawModel(m, { 0, 0, 0 }, 1.0f, c);
    });
    if (!st.cockpit && !st.charred) {
        if (hook) hook(VehicleMaterialLayer::Glass, hookUserData);
        rlDrawRenderBatchActive();
        rlDisableDepthMask();
        DrawIf(v.glassBody, WHITE);
        rlDrawRenderBatchActive();
        rlEnableDepthMask();
    }
    rlPopMatrix();
}

void VehicleAssets::DrawCarInk(const CarDrawState& st, Shader inkShader) const {
    if (inkShader.id == 0) return;
    const VehicleModelSet& v = GetCar(st.arch, st.look);
    rlDrawRenderBatchActive();
    rlPushMatrix();
    rlMultMatrixf(MatrixToFloat(st.world));
    WalkCar(v, st, [&](const Model& m, VehicleMaterialLayer, Tint) {
        if (m.meshCount <= 0 || m.materialCount <= 0) return;
        const Shader prev = m.materials[0].shader;
        m.materials[0].shader = inkShader;
        DrawModel(m, { 0, 0, 0 }, 1.0f, WHITE);
        m.materials[0].shader = prev;
    });
    rlPopMatrix();
    rlDrawRenderBatchActive();
}

void VehicleAssets::DrawDetachedPart(DmArchetype arch, int look, DetachedPartKind kind, const Matrix& world,
                                     VehicleLayerHook hook, void* hookUserData) const {
    const VehicleModelSet& v = GetCar(arch, look);
    const VehiclePartModel* p = &v.frontPart;
    if (kind == DetachedPartKind::Rear)    p = &v.rearPart;
    if (kind == DetachedPartKind::MirrorL) p = &v.mirrorLeft;
    if (kind == DetachedPartKind::MirrorR) p = &v.mirrorRight;
    if (!p->valid) return;
    rlPushMatrix();
    rlMultMatrixf(MatrixToFloat(world));
    rlTranslatef(-p->pivot.x, -p->pivot.y, -p->pivot.z);
    if (hook) hook(VehicleMaterialLayer::Accent, hookUserData);
    DrawIf(p->primary, MakeCarLook(arch, look).primary);
    if (hook) hook(VehicleMaterialLayer::Detail, hookUserData);
    DrawIf(p->detail, WHITE);
    rlPopMatrix();
}

void VehicleAssets::DrawCivilian(bool isVan, const Matrix& world, Color bodyColor) const {
    rlPushMatrix();
    rlMultMatrixf(MatrixToFloat(world));
    DrawIf(isVan ? civilVan_ : civilSedan_, bodyColor);
    rlPopMatrix();
}

void VehicleAssets::DrawDrone(const Matrix& world, float animTime) const {
    rlPushMatrix();
    rlMultMatrixf(MatrixToFloat(world));
    rlRotatef(animTime * 90.0f, 0.0f, 1.0f, 0.0f);
    DrawIf(droneBody_, WHITE);
    DrawIf(droneGlow_, WHITE);
    rlPopMatrix();
}

} // namespace game
