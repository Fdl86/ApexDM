// Events of the city: blackout, orbital drop, armoured convoy, earthquake, nitro for everybody
#include "deathmatch.h"
#include "city_mesh.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

namespace game {

// What everybody sees and hears: solo, host and clients
void DeathmatchWorld::StartCityEvent(DmCityEvent e, Vector3 at) {
    const bool tell = !attractMode_;
    switch (e) {
        case DmCityEvent::Blackout:
            blackoutTimer_ = kDM.blackoutDuration;
            audioEvents_.blackoutStart = true;
            if (tell) PushAnnouncer("BLACKOUT NEON !", "PHARES ET FEUX UNIQUEMENT", Color{ 165, 92, 255, 255 }, 3.0f);
            break;
        case DmCityEvent::OrbitalDrop: {
            orbitalPos_    = at;
            orbitalActive_ = true;
            orbitalWeapon_ = DmWeaponKind::SuperOrbital;
            audioEvents_.orbitalDrop = true;
            const char* name = (std::fabs(at.x) < 1.0f) ? "PLACE CENTRALE" : (at.x < 0.0f ? "PLACE NORD-OUEST" : "PLACE SUD-EST");
            if (tell) PushAnnouncer("LARGAGE ORBITAL !", name, Color{ 255, 214, 52, 255 }, 3.2f);
            break;
        }
        case DmCityEvent::Convoy:
            if (!IsAuthority()) convoyLife_ = 0.0f; // The next traffic packets bring it
            audioEvents_.convoy = true;
            if (tell) PushAnnouncer("CONVOI BLINDE !", "LE CAMION PORTE LA FRAPPE ORBITALE", Color{ 255, 214, 52, 255 }, 3.2f);
            break;
        case DmCityEvent::Quake:
            quakePos_   = at;
            quakeTimer_ = kDM.quakeWarnSec;
            quakeShake_ = 0.0f;
            audioEvents_.quake = true;
            if (tell) PushAnnouncer("SEISME !", Vector3Distance(GetPlayer().pos, at) < kDM.quakeRadius + 15.0f ? "QUITTEZ CE QUARTIER !" : "UN QUARTIER VA TOMBER", Color{ 255, 120, 60, 255 }, 3.2f);
            break;
        case DmCityEvent::Overdrive:
            overdriveTimer_ = kDM.overdriveSec;
            audioEvents_.overdrive = true;
            if (tell) PushAnnouncer("NITRO ILLIMITEE !", "20 SECONDES POUR TOUT LE MONDE", Color{ 72, 170, 255, 255 }, 3.0f);
            break;
        case DmCityEvent::ConvoyLoot:
            for (auto& u : traffic_) if (u.convoy) u.alive = false;
            if (!IsAuthority()) convoyLife_ = 1.5f; // Packets still on their way describe the living convoy
            ConvoyBlast(at);
            orbitalPos_    = at;
            orbitalActive_ = true;
            orbitalWeapon_ = DmWeaponKind::OrbitalStrike;
            if (tell) PushAnnouncer("CONVOI DETRUIT !", "LA FRAPPE ORBITALE EST A TERRE", Color{ 255, 214, 52, 255 }, 2.4f);
            break;
        case DmCityEvent::StrikeTanker:
            if (!IsAuthority()) for (auto& u : traffic_) if (u.isTanker && u.carrier) u.respawnTimer = 0.0f; // The next traffic packets bring it
            audioEvents_.tankerCall = true;
            if (tell) PushAnnouncer("CITERNE EN OR !", "ELLE PORTE LA FRAPPE ORBITALE", Color{ 255, 214, 52, 255 }, 3.2f);
            break;
        case DmCityEvent::TankerLoot: // The explosion itself has its own event
            orbitalPos_    = at;
            orbitalActive_ = true;
            orbitalWeapon_ = DmWeaponKind::OrbitalStrike;
            if (tell) PushAnnouncer("CITERNE EN OR DETRUITE !", "LA FRAPPE ORBITALE EST A TERRE", Color{ 255, 214, 52, 255 }, 2.4f);
            break;
    }
}

void DeathmatchWorld::TellCityEvent(DmCityEvent e, Vector3 at, int byCarId) {
    if (!isMultiplayer_ || !isHost_) return;
    NetDmEventPacket ev{};
    ev.kind     = static_cast<uint8_t>(DmNetEventKind::CityEventStart);
    ev.targetId = static_cast<int32_t>(e);
    ev.actorId  = byCarId >= 0 ? static_cast<uint8_t>(byCarId) : 255;
    ev.px = at.x; ev.py = at.y; ev.pz = at.z;
    outgoingEvents_.push_back(ev);
}

void DeathmatchWorld::TriggerCityEvent(DmCityEvent e, CityArena& arena) {
    if (!IsAuthority()) return;
    if ((e == DmCityEvent::Convoy || e == DmCityEvent::StrikeTanker) && (overtimeActive_ || GetCarrier())) e = DmCityEvent::Overdrive;
    if (e == DmCityEvent::OrbitalDrop && orbitalActive_ && orbitalWeapon_ == DmWeaponKind::OrbitalStrike) e = DmCityEvent::Overdrive; // The loot of the convoy is still on the ground
    Vector3 at{ 0, 0, 0 };
    if (e == DmCityEvent::OrbitalDrop) at = arena.GetPlazaCenter(static_cast<int>(RngNext(rngState_) % 3u));
    if (e == DmCityEvent::Quake) {
        // The district with the most buildings still standing, rather close to one of the cars
        const Vector3 near = cars_[RngNext(rngState_) % cars_.size()].pos;
        float best = -1e9f;
        const auto& all = arena.GetBuildings();
        for (int ix = 2; ix <= 14; ++ix) for (int iz = 2; iz <= 14; ++iz) { // Centres of the blocks, streets and crossroads
            const float half = 0.5f * kDM.blockSize;
            const Vector3 c = arena.ToWorld(CityArena::BlockCenterCoord(0) + half * static_cast<float>(ix), CityArena::BlockCenterCoord(0) + half * static_cast<float>(iz), 0.0f);
            int standing = 0;
            for (const auto& b : all) if (b.state == CityBuildingState::Intact && std::hypot(b.center.x - c.x, b.center.z - c.z) < kDM.quakeRadius) ++standing;
            if (standing < 4) continue;
            const float s = 2.0f * static_cast<float>(std::min(standing, kDM.quakeBuildings)) - std::hypot(c.x - near.x, c.z - near.z) / 60.0f + RngRange(rngState_, 0.0f, 2.0f);
            if (s > best) { best = s; at = c; }
        }
        quakeQueue_.clear();
        if (best <= -1e8f) e = DmCityEvent::Blackout; // Nothing left to bring down
        else {
            std::vector<std::pair<float, int>> found;
            for (size_t i = 0; i < all.size(); ++i) {
                const float d = std::hypot(all[i].center.x - at.x, all[i].center.z - at.z);
                if (all[i].state == CityBuildingState::Intact && d < kDM.quakeRadius) found.push_back({ d, static_cast<int>(i) });
            }
            std::sort(found.begin(), found.end());
            for (size_t i = 0; i < found.size() && static_cast<int>(i) < kDM.quakeBuildings; ++i) quakeQueue_.push_back(found[i].second);
        }
    }
    if (e == DmCityEvent::Convoy) StartConvoy(arena);
    if (e == DmCityEvent::StrikeTanker) for (auto& u : traffic_) if (u.isTanker && u.carrier) { PlaceTrafficUnit(u, arena, 110.0f); u.life = kDM.convoyLife; }
    StartCityEvent(e, at);
    TellCityEvent(e, at, -1);
}

// ============================================================================
// Earthquake: a warning that grows, then the buildings of the district one after the other
// ============================================================================

void DeathmatchWorld::UpdateQuake(CityArena& arena, float dt) {
    if (dt <= 0.0f) return;
    const float reach = std::clamp(1.0f - (std::hypot(GetPlayer().pos.x - quakePos_.x, GetPlayer().pos.z - quakePos_.z) - kDM.quakeRadius) / 220.0f, 0.25f, 1.0f);
    if (quakeTimer_ > 0.0f) {
        quakeTimer_ = std::max(0.0f, quakeTimer_ - dt);
        const float k = 1.0f - quakeTimer_ / kDM.quakeWarnSec;
        postFx_.shakeIntensity = std::max(postFx_.shakeIntensity, (0.08f + 0.22f * k) * reach);
        if ((tick_ % 5u) == 0u && particles_.size() < 700) { // Dust rises from the streets of the district
            const float a = RngRange(rngState_, 0.0f, 2.0f * PI), r = kDM.quakeRadius * std::sqrt(RngRange(rngState_, 0.0f, 1.0f));
            const Vector3 p{ quakePos_.x + std::cos(a) * r, 0.0f, quakePos_.z + std::sin(a) * r };
            AddParticle(ParticleKind::Smoke, { p.x, arena.TerrainY(p.x, p.z) + 0.6f, p.z }, { 0.0f, RngRange(rngState_, 1.0f, 3.5f), 0.0f }, Color{ 152, 144, 132, 150 }, RngRange(rngState_, 1.4f, 2.8f), 2.2f, 1.6f);
        }
        if (quakeTimer_ > 0.0f) return;
        quakeShake_ = kDM.quakeStepSec * static_cast<float>(kDM.quakeBuildings) + 1.0f;
        quakeStep_  = 0.0f;
        FrightenPeds(quakePos_, kDM.quakeRadius + 20.0f);
        audioEvents_.quake = true;
        return;
    }
    if (quakeShake_ <= 0.0f) return;
    quakeShake_ = std::max(0.0f, quakeShake_ - dt);
    postFx_.shakeIntensity = std::max(postFx_.shakeIntensity, 0.42f * reach);
    if (!IsAuthority() || quakeQueue_.empty() || (quakeStep_ -= dt) > 0.0f) return;
    quakeStep_ = kDM.quakeStepSec;
    const int idx = quakeQueue_.front();
    quakeQueue_.erase(quakeQueue_.begin());
    arena.StartCollapse(idx, -1, { 0.0f, 0.0f }, 0, 1.2f);
}

// ============================================================================
// Armoured convoy: an invisible guide drives through the streets, the three vehicles follow its way
// ============================================================================

void DeathmatchWorld::StartConvoy(const CityArena& arena) {
    DmTrafficUnit guide{};
    PlaceTrafficUnit(guide, arena, 110.0f);
    convoyFrom_  = guide.curNode;
    convoyTo_    = guide.nextNode;
    convoyGuide_ = guide.pos;
    convoyTrail_.assign(1, convoyGuide_);
    convoyLife_  = 0.0f;
    for (auto& u : traffic_) if (u.convoy) { u.alive = true; u.hp = u.maxHp; }
    // Far enough for the last vehicle to be on the road
    for (int i = 0; i < 400 && static_cast<float>(convoyTrail_.size()) * 0.5f < 2.0f * kDM.convoyGap + 2.0f; ++i) UpdateConvoy(arena, 0.5f / kDM.convoySpeed);
    convoyLife_  = kDM.convoyLife;
}

void DeathmatchWorld::UpdateConvoy(const CityArena& arena, float dt) {
    if (!IsAuthority()) { convoyLife_ = std::max(0.0f, convoyLife_ - dt); return; }
    if (!GetConvoyTruck() || dt <= 0.0f) return;
    const auto& nodes = arena.GetNavNodes();
    const Vector3 target = nodes[static_cast<size_t>(convoyTo_)].pos;
    const float dx = target.x - convoyGuide_.x, dz = target.z - convoyGuide_.z, d = std::hypot(dx, dz);
    if (d < 4.0f) {
        const int from = convoyFrom_;
        convoyFrom_ = convoyTo_;
        convoyTo_   = PickTrafficNode(arena, convoyFrom_, from);
    } else {
        convoyGuide_.x += dx / d * kDM.convoySpeed * dt;
        convoyGuide_.z += dz / d * kDM.convoySpeed * dt;
    }
    const Vector3 last = convoyTrail_.back();
    if (std::hypot(convoyGuide_.x - last.x, convoyGuide_.z - last.z) >= 0.499f) convoyTrail_.push_back(convoyGuide_);
    if (convoyTrail_.size() > 80) convoyTrail_.erase(convoyTrail_.begin());
    auto behind = [&](float back) { // Point of the way at this distance behind the guide
        Vector3 p = convoyGuide_;
        for (size_t i = convoyTrail_.size(); i-- > 0;) {
            const Vector3 q = convoyTrail_[i];
            const float l = std::hypot(p.x - q.x, p.z - q.z);
            if (l >= back && l > 0.001f) return Vector3{ p.x + (q.x - p.x) * back / l, 0.0f, p.z + (q.z - p.z) * back / l };
            back -= l;
            p = q;
        }
        return p;
    };
    for (auto& u : traffic_) {
        if (!u.convoy || !u.alive) continue;
        const float   gap = kDM.convoyGap * static_cast<float>(u.convoy - 1);
        const Vector3 p = behind(gap), f = behind(std::max(0.0f, gap - 2.0f)), r = behind(gap + 2.0f);
        u.pos = { p.x, arena.TerrainY(p.x, p.z), p.z };
        if (std::hypot(f.x - r.x, f.z - r.z) > 0.2f) u.yaw = std::atan2(f.x - r.x, f.z - r.z);
    }
    if (convoyLife_ <= 0.0f) return;
    convoyLife_ -= dt;
    if (convoyLife_ > 0.0f) return;
    convoyLife_ = 0.05f; // Leaves as soon as nobody looks, or for good a little later
    for (const auto& c : cars_) if (c.human && c.alive && Vector3Distance(c.pos, GetConvoyTruck()->pos) < 90.0f) return;
    for (auto& u : traffic_) if (u.convoy) u.alive = false;
    convoyLife_ = 0.0f;
}

void DeathmatchWorld::ConvoyBlast(Vector3 at) {
    AddExplosionFx(at, 16.0f, Color{ 255, 150, 40, 255 }, 20);
    for (int k = 0; k < 3; ++k) {
        const float a = 2.0f * PI * static_cast<float>(k) / 3.0f;
        AddExplosionFx({ at.x + std::cos(a) * 5.0f, at.y + 0.6f, at.z + std::sin(a) * 5.0f }, 9.0f, Color{ 255, 190, 60, 255 }, 5);
    }
    AddShakeFrom(at, 0.9f);
    audioEvents_.explosion.Add(at);
    audioEvents_.chainExplosion.Add(at);
}

void DeathmatchWorld::ExplodeConvoy(int byCarId, CityArena& arena) {
    (void)arena;
    const DmTrafficUnit* truck = GetConvoyTruck();
    if (!truck || !IsAuthority()) return;
    const Vector3 at = truck->pos;
    for (auto& u : traffic_) if (u.convoy == 1 || u.convoy == 3) DestroyTrafficUnit(u, -1); // The escort goes with it
    StartCityEvent(DmCityEvent::ConvoyLoot, at);
    TellCityEvent(DmCityEvent::ConvoyLoot, at, byCarId);
    convoyLife_ = 0.0f;
    if (byCarId < 0 || byCarId >= static_cast<int>(cars_.size())) return;
    DmCar& c = cars_[static_cast<size_t>(byCarId)];
    const int pts = static_cast<int>(std::lround(static_cast<float>(kDM.ptsConvoy) * c.GetPointsMult()));
    c.score += pts;
    ++c.trafficKills;
    if (c.isPlayer && !attractMode_) PushAnnouncer("CONVOI PILLE !", "+" + std::to_string(pts) + " PTS, RAMASSEZ LA FRAPPE ORBITALE", Color{ 255, 214, 52, 255 }, 2.4f);
}

bool DeathmatchWorld::SeesCarrier(const DmCar& car, const CityArena& arena, const DmTrafficUnit& u) const {
    if (Vector3Distance(car.pos, u.pos) > kDM.carrierSeenDist) return false;
    float hd = 0.0f; int hb = -1;
    return !arena.RaycastLOS({ car.pos.x, car.pos.y + 1.55f, car.pos.z }, { u.pos.x, u.pos.y + 1.4f, u.pos.z }, hd, hb);
}

// The cannon helps with the carrier of the strike when it is roughly in front and no car is in the sights
bool DeathmatchWorld::CarrierTargetFor(const DmCar& shooter, const CityArena& arena, float cone, Vector3& outPos) const {
    const DmTrafficUnit* t = GetCarrier();
    if (!t) return false;
    const Vector3 f = shooter.GetForward(), eye{ shooter.pos.x, shooter.pos.y + 1.55f, shooter.pos.z }, at{ t->pos.x, t->pos.y + 1.4f, t->pos.z };
    const Vector3 to = Vector3Subtract(at, eye);
    const float   d  = std::hypot(to.x, to.z);
    if (d < 3.0f || Vector3Length(to) > kDM.gatlingRange - 2.0f || (to.x * f.x + to.z * f.z) / d < cone) return false;
    float hd = 0.0f; int hb = -1;
    if (arena.RaycastLOS(eye, at, hd, hb)) return false;
    outPos = at;
    return true;
}

} // namespace game
