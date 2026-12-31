#include "vehicles.h"
#include "car_look.h"
#include "gfx.h"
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
    if (m.meshCount > 0) gfx::DrawModel(m, { 0, 0, 0 }, 1.0f, tint);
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
    for (Model* m : { &w.turretBase, &w.turretBarrel, &w.rocket, &w.missile, &w.microRocket, &w.mine, &w.rocketPod[0], &w.rocketPod[1], &w.rocketPod[2],
                      &w.missileRail[0], &w.missileRail[1], &w.missileRail[2], &w.orbitalPod[0], &w.orbitalPod[1], &w.orbitalPod[2],
                      &w.hotPotato, &w.vortexCore, &w.ghostCore, &w.strikeDish, &w.switchCore, &w.empCoil, &w.nitroRig, &w.ramBlade, &w.mineRack, &w.mineHatch, &w.flareBox, &w.weaponCrate, &w.repairKit,
                      &w.toast, &w.popcorn, &civilSedan_, &civilVan_, &droneBody_, &droneGlow_, &convoyTruck_ }) f(*m);
    for (Model& m : w.accessory) f(m);
}

void VehicleAssets::Build() {
    BuildWeaponModels(weapons_);
    BuildAccessoryModels(weapons_);
    BuildTrafficModels(civilSedan_, civilVan_, droneBody_, droneGlow_, convoyTruck_);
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

const VehicleModelSet& VehicleAssets::GetCar(DmArchetype arch, LookCode look) const {
    const uint32_t key = (static_cast<uint32_t>(arch) << 20) | static_cast<uint32_t>(look & kLookShapeMask);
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
        BuildCarModels(car->set, arch, MakeCarLook(arch, look & kLookShapeMask));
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
        if (st.charred) return; // Wheels and weapon were blown off
        rlPushMatrix();
        rlTranslatef(v.turretPivot.x, v.turretPivot.y, v.turretPivot.z);
        rlRotatef(-st.turretYaw * RAD2DEG, 0.0f, 1.0f, 0.0f);
        draw(weapons_.turretBase, L::Detail, Tint::Plain);
        rlTranslatef(0.0f, kGatlingAxisY, -0.07f * st.recoil);
        rlRotatef(st.turretSpin * RAD2DEG, 0.0f, 0.0f, 1.0f);
        draw(weapons_.turretBarrel, L::Detail, Tint::Plain);
        rlPopMatrix();

        // Accessory of the Garage: looks only, the hits do not know about it
        const int acc = LookAccessory(st.look);
        if (acc > 0 && acc < kAccessoryCount && !st.farAway) {
            const float size = st.arch == DmArchetype::Juggernaut ? 1.30f : (st.arch == DmArchetype::Interceptor ? 0.92f : 1.05f), t = st.time;
            auto toy = [&](const Model& m, Vector3 p, float yaw, float pitch, float roll, float s = 1.0f) { // Angles in degrees
                rlPushMatrix();
                rlTranslatef(p.x, p.y, p.z);
                rlRotatef(yaw, 0.0f, 1.0f, 0.0f); rlRotatef(pitch, 1.0f, 0.0f, 0.0f); rlRotatef(roll, 0.0f, 0.0f, 1.0f);
                rlScalef(size * s, size * s, size * s);
                draw(m, L::Accent, Tint::Plain);
                rlPopMatrix();
            };
            Vector3 grille = v.mountGrille;
            if (d.frontDetached) grille.z = v.mountNose.z;
            const Model& m = weapons_.accessory[acc];
            const float shake = 5.0f * d.speedFrac * std::sin(t * 31.0f);
            switch (static_cast<CarAccessory>(acc)) {
                case CarAccessory::Moustache: toy(m, grille, 0.0f, 0.0f, shake * 0.4f); break;
                case CarAccessory::Propeller: toy(m, grille, 0.0f, 0.0f, std::fmod(st.wheelSpin * 0.9f * RAD2DEG + t * 40.0f, 360.0f)); break; // Follows the wheels
                case CarAccessory::WindUpKey: toy(m, v.mountTail, 0.0f, 0.0f, std::fmod(t * (110.0f + 260.0f * d.speedFrac), 360.0f)); break;
                case CarAccessory::Pans:
                    for (int i = 0; i < 4; ++i) { // On strings of different lengths, jumping on the road
                        const float k = static_cast<float>(i), s = 0.72f + 0.17f * static_cast<float>((i * 3) % 4), hop = d.speedFrac * std::fabs(std::sin(t * (13.0f + 2.7f * k) + k * 2.0f));
                        const Vector3 from{ (k - 1.5f) * 0.16f, 0.42f, v.mountTail.z + 0.10f };
                        const float down = std::asin(std::clamp((from.y - 0.10f) / (1.05f * s * size), 0.0f, 1.0f)) * RAD2DEG;
                        toy(m, from, (k - 1.5f) * 11.0f + (4.0f + 9.0f * d.speedFrac) * std::sin(t * (3.1f + 0.7f * k) + k) - st.steerAngle * 18.0f, -down + 14.0f * hop, hop * 40.0f, s);
                    }
                    break;
                case CarAccessory::Toilet: toy(m, v.mountTail, 0.0f, 0.0f, 0.0f); break;
                case CarAccessory::Toaster:
                    toy(m, v.mountTail, 0.0f, 0.0f, 0.0f);
                    for (int i = 0; i < 2; ++i) { // Asleep in its slots, thrown out at each kill
                        const float u = std::clamp((st.sinceKill - 0.12f * static_cast<float>(i)) / 1.25f, 0.0f, 1.0f), up = 4.0f * u * (1.0f - u);
                        toy(weapons_.toast, { v.mountTail.x, v.mountTail.y + size * (0.21f + 1.9f * up), v.mountTail.z - size * (0.14f + 0.10f * static_cast<float>(i)) }, 0.0f, u < 1.0f ? 720.0f * u : 0.0f, 0.0f);
                    }
                    break;
                case CarAccessory::BunnyEars: toy(m, v.mountHood, 0.0f, -16.0f * d.speedFrac + 0.5f * shake, 0.0f); break; // Bent by the wind
                default: toy(m, v.mountHood, 0.0f, 0.0f, 0.0f); break;
            }
        }

        // Flare ejectors, always there
        if (!st.farAway) for (float sd : { 1.0f, -1.0f }) at(weapons_.flareBox, { sd * v.mountFlare.x, v.mountFlare.y, v.mountFlare.z });

        // Secondary weapon: its launcher and the rounds still loaded are really on the car
        if (st.deploy > 0.02f && !st.farAway) {
            const int   k = static_cast<int>(st.arch);
            const float d = st.deploy * st.deploy * (3.0f - 2.0f * st.deploy), kick = -0.16f * st.launchKick, size = k == 2 ? 1.22f : (k == 1 ? 1.08f : 0.95f);
            auto open = [&](Vector3 p, float inX, float inY) { // Comes out of the body
                rlPushMatrix();
                rlTranslatef(p.x - inX * (1.0f - d), p.y - inY * (1.0f - d), p.z + kick);
                rlScalef(size * (0.45f + 0.55f * d), size * (0.45f + 0.55f * d), size * (0.45f + 0.55f * d));
            };
            switch (st.weapon) {
                case DmWeaponKind::Rockets:
                    for (int side = 0; side < 2; ++side) {
                        const float sd = side ? -1.0f : 1.0f;
                        open({ sd * v.mountFlank.x, v.mountFlank.y, v.mountFlank.z }, sd * 0.45f, 0.20f);
                        draw(weapons_.rocketPod[k], L::Detail, Tint::Plain);
                        for (int up = 0; up < 2; ++up) if (side + 2 * up >= 4 - st.ammo) at(weapons_.rocket, { 0.0f, up ? 0.115f : -0.115f, 0.12f }, 1.15f);
                        rlPopMatrix();
                    }
                    break;
                case DmWeaponKind::HomingMissiles:
                    open({ v.mountTop.x, v.mountTop.y + 0.30f * st.launcherRise, v.mountTop.z }, 0.0f, 0.45f);
                    rlRotatef(-st.launcherYaw * RAD2DEG, 0.0f, 1.0f, 0.0f);
                    rlRotatef(-(8.0f + 16.0f * st.launcherRise) * d, 1.0f, 0.0f, 0.0f);
                    draw(weapons_.missileRail[k], L::Detail, Tint::Plain);
                    for (int i = 0; i < 2; ++i) if (i >= 2 - st.ammo) at(weapons_.missile, { i ? -0.21f : 0.21f, 0.30f, 0.04f }, 1.12f);
                    rlPopMatrix();
                    break;
                case DmWeaponKind::SuperOrbital:
                    for (int side = 0; side < 2; ++side) {
                        const float sd = side ? -1.0f : 1.0f;
                        open({ sd * (v.mountSide.x + 0.14f), v.mountSide.y + 0.16f, v.mountSide.z - 0.15f }, 0.0f, 0.55f);
                        rlRotatef(-74.0f * d, 1.0f, 0.0f, 0.0f); // Tubes towards the sky
                        draw(weapons_.orbitalPod[k], L::Detail, Tint::Plain);
                        for (int t = 0; t < 3; ++t) if (side + 2 * t >= kDM.mortarShells - st.ammo) at(weapons_.microRocket, { 0.0f, 0.24f * static_cast<float>(t - 1), 0.24f }, 1.25f);
                        rlPopMatrix();
                    }
                    break;
                case DmWeaponKind::Mines:
                    open(v.mountRear, 0.0f, 0.35f);
                    draw(weapons_.mineRack, L::Detail, Tint::Plain);
                    for (int i = 0; i < std::min(3, st.ammo); ++i) at(weapons_.mine, { 0.0f, 0.06f + 0.20f * static_cast<float>(i), 0.0f }, 0.62f);
                    rlTranslatef(0.0f, 0.04f, -0.42f);
                    rlRotatef(-100.0f * st.hatch, 1.0f, 0.0f, 0.0f);
                    draw(weapons_.mineHatch, L::Detail, Tint::Plain);
                    rlPopMatrix();
                    break;
                case DmWeaponKind::Switch:
                    open(v.mountRear, 0.0f, 0.45f);
                    at(weapons_.switchCore, { 0, 0, 0 }, 1.15f);
                    rlPopMatrix();
                    break;
                case DmWeaponKind::OrbitalStrike:
                case DmWeaponKind::HotPotato:
                case DmWeaponKind::BlackHole:
                case DmWeaponKind::Ghost:
                    open(v.mountRear, 0.0f, 0.45f);
                    at(st.weapon == DmWeaponKind::OrbitalStrike ? weapons_.strikeDish : st.weapon == DmWeaponKind::HotPotato ? weapons_.hotPotato : st.weapon == DmWeaponKind::BlackHole ? weapons_.vortexCore : weapons_.ghostCore, { 0, 0, 0 }, 1.15f);
                    rlPopMatrix();
                    break;
                case DmWeaponKind::Emp:
                    open(v.mountRear, 0.0f, 0.45f);
                    at(weapons_.empCoil, { 0, 0, 0 }, 1.25f);
                    rlPopMatrix();
                    break;
                case DmWeaponKind::NitroRam:
                    open(v.mountRear, 0.0f, 0.35f);
                    at(weapons_.nitroRig, { 0, 0, 0 }, 1.20f);
                    rlPopMatrix();
                    rlPushMatrix();
                    rlTranslatef(v.mountNose.x, v.mountNose.y, v.mountNose.z - 0.45f * (1.0f - d));
                    rlScalef(v.mountFlank.x, 1.0f, 1.0f);
                    draw(weapons_.ramBlade, L::Detail, Tint::Plain);
                    rlPopMatrix();
                    break;
                default: break;
            }
        }
    }

    if (!st.charred) for (const auto& w : v.wheels) {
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
        gfx::DrawModel(m, { 0, 0, 0 }, 1.0f, c);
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
        gfx::DrawModel(m, { 0, 0, 0 }, 1.0f, WHITE);
        m.materials[0].shader = prev;
    });
    rlPopMatrix();
    rlDrawRenderBatchActive();
}

void VehicleAssets::DrawDetachedPart(DmArchetype arch, LookCode look, DetachedPartKind kind, const Matrix& world,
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

void VehicleAssets::DrawConvoyTruck(const Matrix& world) const {
    rlPushMatrix();
    rlMultMatrixf(MatrixToFloat(world));
    DrawIf(convoyTruck_, WHITE);
    rlTranslatef(0.0f, 2.25f, -1.40f); // The super weapon in its bed
    rlScalef(3.6f, 3.6f, 3.6f);
    DrawIf(weapons_.orbitalPod[2], WHITE);
    rlPopMatrix();
}

// Traffic and parked cars: dull paint, so that the cars of the match stand out
void VehicleAssets::DrawCivilian(bool isVan, const Matrix& world, Color bodyColor) const {
    const float grey = 0.30f * bodyColor.r + 0.59f * bodyColor.g + 0.11f * bodyColor.b;
    auto dull = [&](unsigned char v) { return static_cast<unsigned char>((grey + (static_cast<float>(v) - grey) * 0.40f) * 0.80f); };
    bodyColor = Color{ dull(bodyColor.r), dull(bodyColor.g), dull(bodyColor.b), bodyColor.a };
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
