#include "deathmatch.h"
#include "car_look.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace game {

namespace {


inline uint32_t DmRng(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

inline float DmRng01(uint32_t& s) {
    return static_cast<float>(DmRng(s) & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

inline float DmRngRange(uint32_t& s, float lo, float hi) {
    return lo + (hi - lo) * DmRng01(s);
}

const char* kBotNames[12] = {
    "VEX_2077", "ZERO_COOL", "NYX_VIPER", "KROM_TANK",
    "RAZOR_GT", "GHOST_99",  "PULSE_X",   "CYBER_REX",
    "IRON_JAW", "NEON_FURY", "VALKYRIE",  "OMEGA_BOT"
};

inline float WrapAngle(float a) {
    while (a >  PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}

inline Vector3 SafeDir(Vector3 v, Vector3 fallback) {
    float l = Vector3Length(v);
    return (l > 0.001f) ? Vector3Scale(v, 1.0f / l) : fallback;
}

// weaponId codes carried by the CarExploded event (on top of DmWeaponKind values, see also kWeaponBall and kWeaponTanker)
constexpr uint8_t kWeaponEnvCollapse = 254;
constexpr uint8_t kWeaponChainProp   = 253;
constexpr uint8_t kWeaponRam         = 252;
constexpr uint8_t kWeaponZone        = 251;

std::string WeaponCodeLabel(uint8_t code) {
    switch (code) {
        case kWeaponEnvCollapse: return "EFFONDREMENT";
        case kWeaponChainProp:   return "REACTION EN CHAINE";
        case kWeaponRam:         return "BELIER";
        case kWeaponZone:        return "ACCIDENT / ZONE";
        case kWeaponBall:        return "BOULE DE DEMOLITION";
        case kWeaponTanker:      return "CITERNE FOLLE";
        case kWeaponSlam:        return "PLAQUAGE MORTEL";
        case kWeaponSwitch:      return "SWITCH";
        default:                 return DmWeaponLabel(static_cast<DmWeaponKind>(code));
    }
}

int WeaponAmmo(DmWeaponKind wk) {
    switch (wk) {
        case DmWeaponKind::Rockets:        return kDM.rocketAmmo;
        case DmWeaponKind::HomingMissiles: return kDM.missileAmmo;
        case DmWeaponKind::Mines:          return kDM.mineAmmo;
        case DmWeaponKind::Emp:            return kDM.empAmmo;
        case DmWeaponKind::NitroRam:       return kDM.nitroRamAmmo;

        case DmWeaponKind::Switch:         return kDM.switchAmmo;
        case DmWeaponKind::SuperOrbital:
        case DmWeaponKind::OrbitalStrike:
        case DmWeaponKind::HotPotato:
        case DmWeaponKind::BlackHole:
        case DmWeaponKind::Ghost:          return 1;
        default:                           return 0;
    }
}

const char* kAwardTitles[5] = {
    "ARCHITECTE DE LA RUINE", "BELIER FOU", "POSEUR DE PIEGES", "INTOUCHABLE", "TERREUR DU TRAFIC"
};

} // namespace

float DmCar::FlipAngle() const {
    if (flipTimer <= 0.0f) return 0.0f;
    const float t = 1.0f - flipTimer / kDM.flipSec;
    auto ease = [](float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
    return PI * (ease(t / 0.30f) + ease((t - 0.72f) / 0.28f)); // Over, stays on the roof, back on its wheels
}

Matrix DmCar::BuildWorldMatrix() const {
    Matrix ry = MatrixRotateY(yaw);
    Matrix rx = MatrixRotateX(-pitch);
    Matrix rz = MatrixRotateZ(roll);
    if (flipTimer > 0.0f) rz = MatrixMultiply(MatrixMultiply(MatrixTranslate(0.0f, -0.72f, 0.0f), MatrixRotateZ(roll + FlipAngle())), MatrixTranslate(0.0f, 0.72f, 0.0f));
    Matrix tr = MatrixTranslate(pos.x, pos.y, pos.z);
    return MatrixMultiply(MatrixMultiply(MatrixMultiply(rz, rx), ry), tr);
}

VehicleVisualDamage DmCar::BuildVisualDamage(float animTime) const {
    VehicleVisualDamage vd{};
    vd.front           = visDmgFront;
    vd.rear            = visDmgRear;
    vd.left            = visDmgLeft;
    vd.right           = visDmgRight;
    vd.engine          = visDmgEngine;
    vd.frontDetached   = visFrontDet;
    vd.rearDetached    = visRearDet;
    vd.mirrorLDetached = visMirLDet;
    vd.mirrorRDetached = visMirRDet;
    float top = std::max(1.0f, kDM.archetypes[static_cast<int>(archetype)].topSpeed);
    vd.speedFrac       = std::clamp(std::fabs(forwardSpeed) / top, 0.0f, 1.0f);
    vd.animTime        = animTime;
    vd.seed            = static_cast<uint32_t>(id * 2654435761u);
    return vd;
}

const DmCar& DeathmatchWorld::GetPlayer() const {
    static DmCar dummy{};
    if (cars_.empty()) return dummy;
    int idx = std::clamp(localPlayerIdx_, 0, static_cast<int>(cars_.size()) - 1);
    return cars_[static_cast<size_t>(idx)];
}

DmCar& DeathmatchWorld::GetPlayerMutable() {
    static DmCar dummy{};
    if (cars_.empty()) return dummy;
    int idx = std::clamp(localPlayerIdx_, 0, static_cast<int>(cars_.size()) - 1);
    return cars_[static_cast<size_t>(idx)];
}

bool DeathmatchWorld::IsHighIntensityMusic() const {
    if (overtimeActive_) return true;
    if (format_ != DmWinFormat::KillsOnly && timeRemaining_ <= 30.0f && timeRemaining_ > 0.0f) return true;
    if (!cars_.empty()) {
        const DmCar& p = GetPlayer();
        if (p.mostWanted || p.killStreak >= 3) return true;
    }
    return false;
}

void DeathmatchWorld::PushAnnouncer(const std::string& text, const std::string& sub, Color col, float dur) {
    announcerText_  = text;
    announcerSub_   = sub;
    announcerColor_ = col;
    announcerTimer_ = dur;
}

void DeathmatchWorld::AddShakeFrom(Vector3 pos, float power) {
    if (cars_.empty()) return;
    const DmCar& p = GetPlayer();
    float dist = Vector3Distance(p.pos, pos);
    float fall = std::clamp(1.0f - dist / kDM.shakeMaxDist, 0.0f, 1.0f);
    float s = fall * power;
    if (s > postFx_.shakeIntensity) {
        postFx_.shakeIntensity = std::min(1.0f, s);
        Vector3 d = Vector3Subtract(p.pos, pos);
        float len = Vector3Length(d);
        postFx_.shakeDir = (len > 0.01f) ? Vector3Scale(d, 1.0f / len) : Vector3{ 0, 1, 0 };
    }
    if (dist < 42.0f) {
        postFx_.chromaSpike = std::max(postFx_.chromaSpike, fall * 0.9f);
        postFx_.bloomFlash  = std::max(postFx_.bloomFlash,  fall * 0.55f);
    }
}

Particle* DeathmatchWorld::AddParticle(ParticleKind kind, Vector3 pos, Vector3 vel, Color col, float size, float life, float grow) {
    if (particles_.size() >= (fxHigh_ ? 1700u : 1100u)) return nullptr;
    Particle pt{};
    pt.pos = pos; pt.vel = vel; pt.color = col; pt.size = size; pt.life = pt.maxLife = life; pt.kind = kind; pt.grow = grow;
    particles_.push_back(pt);
    return &particles_.back();
}

// EMP: electric dome, no fire and no smoke
void DeathmatchWorld::AddEmpFx(Vector3 pos, float radius, Color col) {
    DmShockwave sw{};
    sw.pos = pos; sw.radius = 0.8f; sw.maxRadius = radius; sw.color = col; sw.life = sw.maxLife = 0.70f; sw.electric = true;
    shockwaves_.push_back(sw);
    for (int i = 0; i < 46; ++i) {
        const float a = DmRngRange(rngState_, 0.0f, 2.0f * PI), sp = DmRngRange(rngState_, 10.0f, radius * 1.3f);
        AddParticle(ParticleKind::Spark, { pos.x, pos.y + 1.0f, pos.z }, { std::cos(a) * sp, DmRngRange(rngState_, 2.0f, 12.0f), std::sin(a) * sp },
                    (i & 1) ? col : Color{ 190, 240, 255, 255 }, DmRngRange(rngState_, 0.07f, 0.13f), DmRngRange(rngState_, 0.35f, 0.9f), 0.0f);
    }
}

// Signature of the driver who scored, on top of the explosion. Its own dice: the match does not depend on it
void DeathmatchWorld::AddKillFx(int effect, Vector3 pos) {
    if (effect <= 0) return;
    uint32_t dice = (tick_ + 1u) * 2654435761u ^ 0xF00Du;
    auto rnd = [&](float lo, float hi) { return DmRngRange(dice, lo, hi); };
    auto hue = [&](float s, float v) { return ColorFromHSV(rnd(0.0f, 360.0f), s, v); };
    auto ring = [&](float radius, Color col, float life) {
        DmShockwave sw{};
        sw.pos = pos; sw.radius = 0.8f; sw.maxRadius = radius; sw.color = col; sw.life = sw.maxLife = life;
        shockwaves_.push_back(sw);
    };
    auto ball = [&](Vector3 at, float speed, int n, float size, float life, auto color) { // Sphere of sparks
        for (int i = 0; i < n; ++i) {
            const float a = rnd(0.0f, 2.0f * PI), y = rnd(-1.0f, 1.0f), h = std::sqrt(1.0f - y * y), sp = speed * rnd(0.85f, 1.0f);
            AddParticle(ParticleKind::Spark, at, { std::cos(a) * h * sp, y * sp + 5.0f, std::sin(a) * h * sp }, color(), size, life * rnd(0.75f, 1.0f), 0.0f);
        }
    };
    const float k = fxHigh_ ? 1.0f : 0.6f;
    const int   many = static_cast<int>(90.0f * k);
    const Vector3 up{ pos.x, pos.y + 1.5f, pos.z };
    const float facing = std::atan2(pos.z - viewEye_.z, pos.x - viewEye_.x) + 0.5f * PI; // Flat drawings turn towards the player
    if (effect == 1) {        // Confetti: thrown high, they float down
        for (int i = 0; i < many * 2; ++i) {
            const float a = rnd(0.0f, 2.0f * PI), sp = rnd(3.0f, 17.0f);
            AddParticle(ParticleKind::Glow, { up.x + std::cos(a) * sp * 0.4f, up.y + rnd(0.0f, 9.0f), up.z + std::sin(a) * sp * 0.4f }, { std::cos(a) * sp, rnd(2.0f, 15.0f), std::sin(a) * sp }, hue(0.85f, 1.0f), rnd(0.34f, 0.60f), rnd(1.8f, 3.4f), 0.0f);
        }
    } else if (effect == 2) { // Green flames
        for (int i = 0; i < many / 2; ++i) {
            const float a = rnd(0.0f, 2.0f * PI), sp = rnd(1.0f, 8.0f);
            AddParticle(ParticleKind::Fire, { up.x + std::cos(a), up.y + rnd(-0.6f, 1.5f), up.z + std::sin(a) }, { std::cos(a) * sp, rnd(4.0f, 17.0f), std::sin(a) * sp }, (i & 1) ? Color{ 60, 255, 70, 255 } : Color{ 170, 255, 40, 255 }, rnd(1.0f, 2.2f), rnd(0.8f, 1.7f), 1.0f);
        }
        ring(16.0f, Color{ 90, 255, 70, 255 }, 0.7f);
    } else if (effect == 3) { // Lightning: broken lines from the sky
        for (int b = 0; b < 5; ++b) {
            Vector3 p{ pos.x + rnd(-7.0f, 7.0f), pos.y + 26.0f, pos.z + rnd(-7.0f, 7.0f) };
            for (int i = 0; i < 26; ++i) {
                const float t = static_cast<float>(i + 1) / 26.0f;
                p = { p.x + (pos.x - p.x) * t * 0.35f + rnd(-0.8f, 0.8f), pos.y + 26.0f * (1.0f - t), p.z + (pos.z - p.z) * t * 0.35f + rnd(-0.8f, 0.8f) };
                AddParticle(ParticleKind::Glow, p, { 0, 0, 0 }, (i & 1) ? Color{ 120, 190, 255, 255 } : Color{ 225, 240, 255, 255 }, rnd(0.8f, 1.4f), rnd(0.5f, 1.1f), 0.2f);
            }
        }
        ball(up, 20.0f, many / 2, 0.10f, 0.9f, [&] { return Color{ 130, 200, 255, 255 }; });
        ring(18.0f, Color{ 110, 180, 255, 255 }, 0.5f);
    } else if (effect == 4) { // Fireworks: four bursts above the street
        for (int b = 0; b < 4; ++b) {
            const Color c = hue(0.80f, 1.0f);
            const Vector3 at{ pos.x + rnd(-8.0f, 8.0f), pos.y + 9.0f + 4.0f * static_cast<float>(b), pos.z + rnd(-8.0f, 8.0f) };
            ball(at, 19.0f, many * 2 / 3, 0.26f, 1.9f, [&] { return c; });
            AddParticle(ParticleKind::Glow, at, { 0, 0, 0 }, c, 5.0f, 0.55f, 0.8f);
        }
    } else if (effect == 5) { // Fountain of gold
        for (int i = 0; i < many * 2; ++i) {
            const float a = rnd(0.0f, 2.0f * PI), sp = rnd(2.0f, 11.0f);
            AddParticle(ParticleKind::Spark, up, { std::cos(a) * sp, rnd(14.0f, 29.0f), std::sin(a) * sp }, (i % 3) ? Color{ 255, 196, 48, 255 } : Color{ 255, 236, 150, 255 }, rnd(0.18f, 0.32f), rnd(1.7f, 3.2f), 0.0f);
        }
        ring(12.0f, Color{ 255, 200, 60, 255 }, 0.7f);
    } else if (effect == 6) { // Ghost: a pale column that rises and thins out
        for (int i = 0; i < many; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(many), a = t * 26.0f, r = 2.0f + 5.0f * t;
            AddParticle((i % 3) ? ParticleKind::Glow : ParticleKind::Smoke, { pos.x + std::cos(a) * r, pos.y + 0.5f + 17.0f * t, pos.z + std::sin(a) * r }, { -std::sin(a) * 4.0f, 5.0f, std::cos(a) * 4.0f },
                        (i % 3) ? Color{ 150, 110, 255, 200 } : Color{ 196, 186, 235, 150 }, (i % 3) ? rnd(0.5f, 1.0f) : rnd(0.8f, 1.5f), rnd(1.3f, 2.4f), 1.2f);
        }
    } else if (effect == 8) { // Soap bubbles: thin rings of light that rise slowly
        for (int b = 0, n = static_cast<int>(20.0f * k); b < n; ++b) {
            const Vector3 c{ pos.x + rnd(-5.0f, 5.0f), pos.y + rnd(0.8f, 5.5f), pos.z + rnd(-5.0f, 5.0f) }, v{ rnd(-2.0f, 2.0f), rnd(3.0f, 8.0f), rnd(-2.0f, 2.0f) };
            const float r = rnd(0.55f, 1.30f), life = rnd(1.8f, 3.4f), turn = facing + rnd(-0.5f, 0.5f);
            for (int i = 0; i < 12; ++i) {
                const float a = 2.0f * PI * static_cast<float>(i) / 12.0f;
                AddParticle(ParticleKind::Glow, { c.x + std::cos(a) * r * std::cos(turn), c.y + std::sin(a) * r, c.z + std::cos(a) * r * std::sin(turn) }, v, ColorFromHSV(std::fmod(180.0f + 30.0f * static_cast<float>(i), 360.0f), 0.45f, 1.0f), 0.27f, life, 0.0f);
            }
            AddParticle(ParticleKind::Glow, { c.x + r * 0.35f, c.y + r * 0.45f, c.z }, v, WHITE, 0.36f, life, 0.0f);
        }
    } else if (effect == 9 || effect == 10) { // Pop-corn thrown up, or ducks falling from the sky: real objects that stay a while
        const size_t cap = static_cast<size_t>(fxHigh_ ? kDM.bitsMaxHigh : kDM.bitsMaxLow);
        const bool   duck = effect == 10;
        const float  floorY = FloorUnder(pos);
        for (int i = 0, n = static_cast<int>((duck ? 34.0f : 80.0f) * k); i < n; ++i) {
            SceneBit b{};
            const float a = rnd(0.0f, 2.0f * PI), sp = duck ? rnd(0.0f, 2.5f) : rnd(2.0f, 10.0f), r = duck ? 9.0f * std::sqrt(rnd(0.0f, 1.0f)) : 0.8f;
            b.kind   = duck ? kBitDuck : kBitPopcorn;
            b.pos    = { pos.x + std::cos(a) * r, pos.y + (duck ? rnd(9.0f, 26.0f) : rnd(0.6f, 2.0f)), pos.z + std::sin(a) * r };
            b.vel    = { std::cos(a) * sp, duck ? rnd(-6.0f, 0.0f) : rnd(9.0f, 21.0f), std::sin(a) * sp };
            b.rot    = { 0.0f, rnd(0.0f, 6.0f), 0.0f };
            b.angVel = { rnd(-3.0f, 3.0f), rnd(-3.0f, 3.0f), rnd(-3.0f, 3.0f) };
            b.size   = duck ? rnd(1.6f, 2.6f) : rnd(2.0f, 3.4f); // Giant: seen from the other end of the street
            b.rest   = duck ? 0.02f : 0.18f; b.life = rnd(5.0f, 9.0f); b.groundY = floorY;
            if (bits_.size() >= cap) bits_.erase(bits_.begin());
            bits_.push_back(b);
        }
        ring(11.0f, duck ? Color{ 255, 214, 60, 255 } : Color{ 255, 240, 200, 255 }, 0.6f);
    } else if (effect == 11) { // Dance floor: coloured tiles on the ground, beams above
        const float floorY = FloorUnder(pos) + 0.12f;
        for (int x = -4; x <= 4; ++x) for (int z = -4; z <= 4; ++z) {
            const Color c = hue(0.90f, 1.0f);
            for (int q = 0; q < 4; ++q) AddParticle(ParticleKind::Glow, { pos.x + 1.7f * static_cast<float>(x) + ((q & 1) ? 0.38f : -0.38f), floorY, pos.z + 1.7f * static_cast<float>(z) + ((q & 2) ? 0.38f : -0.38f) }, { 0, 0, 0 }, c, 0.62f, rnd(1.5f, 3.2f), 0.0f);
        }
        for (int b = 0; b < 6; ++b) {
            const Color c = hue(0.80f, 1.0f);
            const float a = PI * static_cast<float>(b) / 3.0f;
            for (int i = 0; i < 14; ++i) { const float u = static_cast<float>(i) / 13.0f; AddParticle(ParticleKind::Glow, { pos.x + std::cos(a) * 7.0f * u, pos.y + 12.0f * (1.0f - u), pos.z + std::sin(a) * 7.0f * u }, { -std::sin(a) * 5.0f * u, 0.0f, std::cos(a) * 5.0f * u }, c, 0.30f, 1.8f, 0.0f); }
        }
        AddParticle(ParticleKind::Glow, { pos.x, pos.y + 12.0f, pos.z }, { 0, 0, 0 }, WHITE, 1.8f, 2.4f, 0.0f);
    } else if (effect == 12) { // Rainbow: seven arcs across the street
        const float turn = facing;
        for (int c = 0; c < 7; ++c) {
            const float r = 13.0f - 0.55f * static_cast<float>(c);
            const Color col = ColorFromHSV(static_cast<float>(c) * 45.0f, 0.95f, 1.0f);
            for (int i = 0, n = static_cast<int>(44.0f * k); i <= n; ++i) {
                const float a = PI * static_cast<float>(i) / static_cast<float>(n);
                AddParticle(ParticleKind::Glow, { pos.x + std::cos(a) * r * std::cos(turn), pos.y + std::sin(a) * r, pos.z + std::cos(a) * r * std::sin(turn) }, { 0, 0, 0 }, col, 0.55f, 1.3f + 1.6f * std::sin(a) + rnd(0.0f, 0.3f), 0.0f);
            }
        }
        ball(up, 14.0f, many / 2, 0.14f, 1.4f, [&] { return hue(0.7f, 1.0f); });
    } else {                  // Supernova: three rings and a white heart
        ring(14.0f, Color{ 255, 255, 255, 255 }, 0.45f);
        ring(24.0f, Color{ 120, 170, 255, 255 }, 0.80f);
        ring(34.0f, Color{ 220, 90, 255, 255 }, 1.15f);
        AddParticle(ParticleKind::Glow, up, { 0, 0, 0 }, Color{ 235, 240, 255, 255 }, 7.0f, 0.65f, 1.0f);
        ball(up, 30.0f, many * 2, 0.24f, 1.3f, [&] { return rnd(0.0f, 1.0f) < 0.5f ? Color{ 170, 200, 255, 255 } : Color{ 236, 130, 255, 255 }; });
    }
}

void DeathmatchWorld::Honk(DmCar& car, bool broadcast) {
    if (!car.alive || tick_ < car.hornReady) return;
    car.hornReady = tick_ + static_cast<uint32_t>(kDM.hornPause / kPhysics.fixedDt);
    if (LookHorn(car.look) == kHornAnthem) car.hornReady += static_cast<uint32_t>(kDM.anthemPause / kPhysics.fixedDt);
    audioEvents_.horn.Add(car.pos, HornCode(car.look));
    if (!broadcast || !isMultiplayer_) return;
    NetDmFirePacket fp{};
    fp.shooterId  = static_cast<uint8_t>(car.id);
    fp.weaponKind = kFireHorn;
    fp.px = car.pos.x; fp.py = car.pos.y; fp.pz = car.pos.z;
    fp.dz = 1.0f; // A packet without direction is refused
    outgoingFires_.push_back(fp);
}

// Blast in several stages: flash and ring, fireball, thrown sparks, then heavy smoke that lingers
void DeathmatchWorld::AddExplosionFx(Vector3 pos, float radius, Color col, int debrisCount) {
    DmShockwave sw{};
    sw.pos       = pos;
    sw.radius    = 0.8f;
    sw.maxRadius = radius;
    sw.color     = col;
    sw.life      = 0.45f;
    sw.maxLife   = 0.45f;
    shockwaves_.push_back(sw);

    const float s = std::clamp(radius / 9.0f, 0.45f, 1.7f);
    auto rnd = [&](float lo, float hi) { return DmRngRange(rngState_, lo, hi); };
    for (int i = 0, n = static_cast<int>((fxHigh_ ? 22.0f : 15.0f) * s); i < n; ++i) {
        const float a = rnd(0.0f, 2.0f * PI), e = rnd(0.05f, 1.3f), sp = rnd(3.0f, 13.0f) * s;
        const Vector3 d{ std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e) };
        AddParticle(ParticleKind::Fire, { pos.x + d.x * 0.7f * s, pos.y + 0.5f + d.y * 0.8f * s, pos.z + d.z * 0.7f * s }, Vector3Scale(d, sp),
                    (i % 4 == 0) ? Color{ 255, 206, 110, 255 } : Color{ 255, static_cast<unsigned char>(118 + (i * 23) % 60), 34, 255 },
                    rnd(1.1f, 2.1f) * s, rnd(0.35f, 0.85f), 1.1f);
    }
    for (int i = 0, n = static_cast<int>(11.0f * s); i < n; ++i) {
        const float a = rnd(0.0f, 2.0f * PI), sp = rnd(1.0f, 6.5f) * s;
        const unsigned char g = static_cast<unsigned char>(rnd(24.0f, 62.0f));
        AddParticle(ParticleKind::Smoke, { pos.x + std::cos(a) * s, pos.y + rnd(0.6f, 2.2f) * s, pos.z + std::sin(a) * s },
                    { std::cos(a) * sp, rnd(2.5f, 7.0f), std::sin(a) * sp }, Color{ g, g, static_cast<unsigned char>(g + 4), 205 },
                    rnd(0.8f, 1.6f) * s, rnd(1.1f, 2.6f), 2.1f);
    }
    if (fxHigh_ && particles_.size() < 1150) { // Thick column that stays over the crater, dust rolling along the ground
        for (int i = 0, n = static_cast<int>(12.0f * s); i < n; ++i) {
            const float a = rnd(0.0f, 2.0f * PI), h = static_cast<float>(i) / static_cast<float>(std::max(1, n));
            const unsigned char g = static_cast<unsigned char>(rnd(20.0f, 46.0f));
            AddParticle(ParticleKind::Smoke, { pos.x + std::cos(a) * s * 0.8f, pos.y + 0.8f + 2.6f * h * s, pos.z + std::sin(a) * s * 0.8f }, { std::cos(a) * rnd(0.3f, 1.8f), rnd(1.6f, 3.2f) + 3.4f * h, std::sin(a) * rnd(0.3f, 1.8f) },
                        Color{ g, g, static_cast<unsigned char>(g + 3), 200 }, rnd(1.1f, 1.9f) * s, rnd(2.6f, 5.2f), 2.6f);
        }
        for (int i = 0, n = static_cast<int>(9.0f * s); i < n; ++i) {
            const float a = 2.0f * PI * (static_cast<float>(i) + rnd(0.0f, 1.0f)) / static_cast<float>(std::max(1, n)), sp = rnd(7.0f, 13.0f) * s;
            AddParticle(ParticleKind::Smoke, { pos.x + std::cos(a) * s, pos.y + 0.5f, pos.z + std::sin(a) * s }, { std::cos(a) * sp, rnd(0.2f, 0.9f), std::sin(a) * sp }, Color{ 112, 106, 98, 130 }, rnd(0.7f, 1.2f) * s, rnd(1.0f, 1.9f), 2.6f);
        }
    }
    for (int i = 0, n = static_cast<int>(24.0f * s); i < n; ++i) {
        const float a = rnd(0.0f, 2.0f * PI), sp = rnd(9.0f, 30.0f) * s;
        AddParticle(ParticleKind::Spark, { pos.x, pos.y + 0.6f, pos.z }, { std::cos(a) * sp, rnd(5.0f, 22.0f) * s, std::sin(a) * sp },
                    (i & 1) ? Color{ 255, 176, 66, 255 } : col, rnd(0.07f, 0.15f), rnd(0.35f, 1.1f), 0.0f);
    }
    FrightenPeds(pos, std::min(55.0f, 18.0f + radius * 2.0f));
    // Burnt ground
    const float floorY = FloorUnder(pos);
    if (std::fabs(pos.y - floorY) < 2.4f) {
        if (scorches_.size() >= (fxHigh_ ? 56u : 28u)) scorches_.erase(scorches_.begin());
        scorches_.push_back({ { pos.x, floorY + 0.045f + 0.0012f * static_cast<float>(scorches_.size()), pos.z }, 2.6f + 3.0f * s, fxHigh_ ? rnd(40.0f, 60.0f) : rnd(18.0f, 26.0f), std::floor(rnd(0.0f, 29.0f)) });
    }

    for (int i = 0; i < debrisCount; ++i) {
        if (static_cast<int>(debris_.size()) >= (fxHigh_ ? kDM.debrisMaxHigh : kDM.debrisMaxLow)) break;
        float a = DmRngRange(rngState_, 0.0f, 2.0f * PI);
        float sp = DmRngRange(rngState_, 6.0f, 22.0f);
        DmDebrisBlock db{};
        db.pos    = { pos.x + std::cos(a) * 1.2f, pos.y + 1.2f, pos.z + std::sin(a) * 1.2f };
        db.vel    = { std::cos(a) * sp, DmRngRange(rngState_, 8.0f, 22.0f), std::sin(a) * sp };
        db.angVel = { DmRngRange(rngState_, -6.0f, 6.0f), DmRngRange(rngState_, -6.0f, 6.0f), DmRngRange(rngState_, -6.0f, 6.0f) };
        db.size   = DmRngRange(rngState_, 0.25f, 0.95f);
        db.color  = (i % 2 == 0) ? Color{ 76, 82, 96, 255 } : Color{ 118, 108, 104, 255 };
        db.life   = DmRngRange(rngState_, 2.0f, 3.8f);
        db.groundY = floorY;
        debris_.push_back(db);
    }
}

float DeathmatchWorld::FloorUnder(Vector3 pos) const { return city_ ? city_->GroundHeightAt(pos) : 0.0f; }

void DeathmatchWorld::SetupMatch(CityArena& arena, const Settings& settings, bool attractMode) {
    arena.ResetDynamicState();
    *this = DeathmatchWorld{};
    city_ = &arena;

    attractMode_    = attractMode;
    format_         = settings.dmFormat;
    killLimit_      = settings.dmKillLimit;
    ambiance_       = settings.dmAmbiance;
    functionalDmg_  = settings.dmFunctionalDamage;
    difficulty_     = static_cast<int>(settings.difficulty);
    timeRemaining_  = static_cast<float>(settings.dmTimeLimitSec);
    overtimeRadius_ = kDM.overtimeStartRadius;
    skyClock_       = static_cast<float>((settings.dmMatchSeed ^ settings.dmCitySeed) % 9973u) * 0.41f; // Every match starts at another time of the day
    eventTimer_     = kDM.cityEventFirst;
    carrierTimer_   = kDM.carrierFirst;
    rngState_       = settings.dmCitySeed * 1664525u + 1013904223u;
    playerPedHits_  = 0;
    rngState_ ^= settings.dmMatchSeed * 2246822519u; // Other starting places, traffic and crates every match
    if (rngState_ == 0u) rngState_ = 0x2077C0DEu;

    uint32_t lookState = rngState_ ^ (settings.dmMatchSeed * 2654435761u) ^ 0x5EEDu; // New rivals every match
    if (lookState == 0u) lookState = 1u;
    const int total = std::clamp(settings.dmBotCount, 6, 12);
    cars_.reserve(static_cast<size_t>(total));
    for (int i = 0; i < total; ++i) {
        DmCar c{};
        c.id          = i;
        c.isPlayer    = (i == 0);
        c.human       = (i == 0);
        c.temper      = static_cast<DmTemper>((static_cast<uint32_t>(i) + settings.dmMatchSeed) % 4u); // Four rivals in a row: one of each
        c.archetype   = (i == 0) ? settings.dmVehicleArchetype
                                 : static_cast<DmArchetype>(i % kDmArchetypeCount);
        c.look        = (i == 0) ? settings.FullLook() : static_cast<LookCode>(DmRng(lookState) >> 7 & static_cast<uint32_t>(kLookShapeMask)); // One rival out of two has spikes, any silhouette
        if (i > 0) { // One out of three has an accessory
            const uint32_t luck = static_cast<uint32_t>(c.look) * 2654435761u >> 12;
            if (luck % 3u == 0u) c.look |= static_cast<LookCode>(1u + (luck / 3u) % static_cast<uint32_t>(kAccessoryCount - 1)) << kLookAccessoryShift;
        }
        c.driverName  = (i == 0) ? std::string(settings.playerName[0] ? settings.playerName : "PILOTE")
                                 : std::string(kBotNames[i % 12]);
        c.maxHp = kDM.archetypes[static_cast<int>(c.archetype)].maxHp;
        c.aiBurstTimer = DmRngRange(rngState_, 0.0f, 1.0f);
        c.alive = false; // Not on the map yet: ignored by the farthest-point placement below
        cars_.push_back(c);
    }
    for (auto& c : cars_) PlaceCarAtBestRespawn(c, arena);
    localPlayerIdx_ = 0;

    // Its own sequence: every machine of a match reads the same first weapons
    uint32_t padState = settings.dmCitySeed * 2654435761u ^ settings.dmMatchSeed ^ 0x9AD5u;
    if (padState == 0u) padState = 1u;
    for (auto& pd : arena.GetPads()) if (pd.kind == CityPadKind::Weapon) pd.weapon = RollWeightedWeapon(padState);

    blood_ = settings.showBlood;
    SpawnTrafficAndDrones(arena);
    SpawnPedestrians(arena);
    for (const auto& cr : arena.GetCranes()) {
        DmWreckingBall b{};
        b.hp = kDM.craneCableHp; b.pos = cr.ball;
        balls_.push_back(b);
    }
    UpdateStandingsAndMostWanted();
}

void DeathmatchWorld::SetupMultiplayerMatch(CityArena& arena, const Settings& settings,
                                            int localSlot, const std::vector<NetLobbyPlayer>& lobbyPlayers,
                                            bool isHost) {
    // Car id == lobby slot for humans (the network layer validates packets with the slot number)
    Settings mod = settings;
    int needed = std::clamp(settings.dmBotCount, 6, 12);
    for (const auto& lp : lobbyPlayers) {
        if (lp.connected) needed = std::max(needed, lp.slot + 1);
    }
    mod.dmBotCount         = needed;
    for (CarSetup& g : mod.garage) { g = CarSetup{}; g.look = 1; }
    mod.dmMatchSeed        = 0;                          // Same roster on every machine before
    mod.dmVehicleArchetype = DmArchetype::ArmoredMuscle; // the human slots are applied below
    std::snprintf(mod.playerName, sizeof(mod.playerName), "%s", kBotNames[0]);
    SetupMatch(arena, mod, false);
    isMultiplayer_  = true;
    isHost_         = isHost;
    localPlayerIdx_ = std::clamp(localSlot, 0, static_cast<int>(cars_.size()) - 1);

    for (auto& c : cars_) {
        c.isPlayer      = false;
        c.human         = false;
        c.isRemoteHuman = !isHost; // On a client, every other car is driven by the network
    }
    for (const auto& lp : lobbyPlayers) {
        if (!lp.connected || lp.slot < 0 || lp.slot >= static_cast<int>(cars_.size())) continue;
        DmCar& c = cars_[static_cast<size_t>(lp.slot)];
        c.driverName    = lp.name[0] ? lp.name : "PILOTE";
        c.look          = lp.look;
        c.archetype     = static_cast<DmArchetype>(std::clamp(static_cast<int>(lp.vehicle), 0, kDmArchetypeCount - 1));
        c.maxHp         = kDM.archetypes[static_cast<int>(c.archetype)].maxHp;
        c.hp            = c.maxHp;
        c.isPlayer      = (lp.slot == localSlot);
        c.human         = true;
        c.isRemoteHuman = !c.isPlayer;
    }
    cars_[static_cast<size_t>(localPlayerIdx_)].isPlayer      = true;
    cars_[static_cast<size_t>(localPlayerIdx_)].isRemoteHuman = false;
}

void DeathmatchWorld::ConvertToBot(int carId) {
    if (!IsAuthority() || carId < 0 || carId >= static_cast<int>(cars_.size())) return;
    DmCar& c = cars_[static_cast<size_t>(carId)];
    if (c.isPlayer || !c.isRemoteHuman) return;
    c.isRemoteHuman = false;
    c.human         = false;
    c.netHasTarget  = false;
    c.driverName    = kBotNames[carId % 12];
}

void DeathmatchWorld::SpawnTrafficAndDrones(const CityArena& arena) {
    traffic_.clear();
    static const Color kCivCols[5] = {
        Color{ 72, 188, 255, 255 }, Color{ 238, 208, 72, 255 },
        Color{ 188, 92, 255, 255 }, Color{ 240, 244, 248, 255 },
        Color{ 52, 232, 168, 255 }
    };
    for (int i = 0; i < kDM.civilCount + kDM.droneCount; ++i) {
        DmTrafficUnit u{};
        u.id      = i;
        u.isDrone = (i >= kDM.civilCount);
        u.isVan   = !u.isDrone && (i % 3 == 0);
        u.maxHp   = u.isDrone ? kDM.droneHp : kDM.civilHp;
        u.speed   = u.isDrone ? kDM.droneSpeed : DmRngRange(rngState_, kDM.civilSpeedMin, kDM.civilSpeedMax);
        u.color   = u.isDrone ? Color{ 255, 52, 92, 255 } : kCivCols[i % 5];
        PlaceTrafficUnit(u, arena, 0.0f);
        traffic_.push_back(u);
    }
    for (int k = 1; k <= 3; ++k) { // Armoured convoy, away until its event
        DmTrafficUnit u{};
        u.id = static_cast<int>(traffic_.size()); u.convoy = k; u.isVan = true; u.alive = false;
        u.maxHp = k == 2 ? kDM.convoyHp : 2.0f * kDM.civilHp;
        u.speed = kDM.convoySpeed;
        u.carrier = k == 2;
        u.color = k == 2 ? Color{ 66, 62, 52, 255 } : Color{ 40, 42, 48, 255 };
        traffic_.push_back(u);
    }
    DmTrafficUnit gold{}; // Carries the orbital strike when the convoy does not
    gold.id = static_cast<int>(traffic_.size()); gold.isTanker = gold.carrier = true; gold.alive = false;
    gold.maxHp = kDM.carrierTankerMult * kDM.tankerHp; gold.speed = kDM.tankerSpeed; gold.color = Color{ 255, 206, 72, 255 };
    traffic_.push_back(gold);
    DmTrafficUnit t{};
    t.id = static_cast<int>(traffic_.size()); t.isTanker = true; t.alive = false;
    t.maxHp = kDM.tankerHp; t.speed = kDM.tankerSpeed; t.color = Color{ 214, 218, 224, 255 };
    t.respawnTimer = kDM.tankerFirstSec;
    traffic_.push_back(t); // Always the last one
}

void DeathmatchWorld::PlaceTrafficUnit(DmTrafficUnit& u, const CityArena& arena, float minPlayerDist) {
    const auto& nodes = arena.GetNavNodes();
    if (nodes.empty()) return;
    int pick = 0;
    for (int tries = 0; tries < 24; ++tries) {
        pick = static_cast<int>(DmRng(rngState_) % static_cast<uint32_t>(nodes.size()));
        const auto& n = nodes[static_cast<size_t>(pick)];
        if (n.level != 0 || n.isRamp || n.neighbors.empty()) continue;
        if (minPlayerDist > 0.0f && !cars_.empty() && Vector3Distance(n.pos, GetPlayer().pos) < minPlayerDist) continue;
        break;
    }
    if (nodes[static_cast<size_t>(pick)].level != 0) pick = 0;
    u.alive   = true;
    u.hp      = u.maxHp;
    u.curNode = pick;
    u.nextNode = PickTrafficNode(arena, pick, -1);
    u.pos     = nodes[static_cast<size_t>(pick)].pos;
    if (u.isDrone) u.pos.y += kDM.droneHeightY;
}

int DeathmatchWorld::PickTrafficNode(const CityArena& arena, int from, int cameFrom) {
    // Civil traffic and drones stay on the street network (never on ramps, ring road or tunnels)
    const auto& nodes = arena.GetNavNodes();
    int options[12];
    int n = 0;
    for (int nb : nodes[static_cast<size_t>(from)].neighbors) {
        const auto& cand = nodes[static_cast<size_t>(nb)];
        if (cand.level != 0 || cand.isRamp || cand.isPlaza || nb == cameFrom) continue;
        if (n < 12) options[n++] = nb;
    }
    if (n == 0) return (cameFrom >= 0) ? cameFrom : from;
    return options[DmRng(rngState_) % static_cast<uint32_t>(n)];
}

void DeathmatchWorld::ResetCarAt(DmCar& car, Vector3 pos, float yaw) {
    car.pos          = pos;
    car.groundY      = pos.y;
    car.vel          = { 0, 0, 0 };
    car.impulse      = { 0, 0, 0 };
    car.forwardSpeed = 0.0f;
    car.lateralSpeed = 0.0f;
    car.verticalVel  = 0.0f;
    car.airborne     = false;
    car.pitch        = 0.0f;
    car.roll         = 0.0f;
    car.yaw          = yaw;
    car.aiPath.clear();
    car.aiRepathTimer = 0.0f;
    car.aiStuckTimer  = 0.0f;
    car.aiReverseTimer = 0.0f;
}

void DeathmatchWorld::RespawnCarAt(DmCar& car, Vector3 pos, float yaw) {
    if (!car.alive && car.wreckTimer > 0.2f) { // The burnt shell stays in the street
        CarWreck w{};
        w.pos = { car.pos.x, FloorUnder(car.pos), car.pos.z }; w.yaw = car.yaw;
        w.tilt = DmRngRange(rngState_, -0.05f, 0.05f);
        w.life = kDM.wreckLife; w.archetype = car.archetype; w.look = car.look;
        if (wrecks_.size() >= (fxHigh_ ? 8u : 3u)) wrecks_.erase(wrecks_.begin());
        wrecks_.push_back(w);
    }
    ResetCarAt(car, pos, yaw);
    car.hp            = car.maxHp;
    car.alive         = true;
    car.wreckTimer    = 0.0f;
    car.respawnTimer  = 0.0f;
    car.invulnTimer   = kDM.spawnInvulnDur;
    car.empTimer      = 0.0f;
    car.nitroRamTimer = 0.0f;
    car.nitro         = std::max(car.nitro, kDM.nitroStart);
    car.nitroOn       = false;
    car.gatlingHeat   = 0.0f;
    car.overheatTimer = 0.0f;
    car.secondaryWeapon = DmWeaponKind::None;
    car.secondaryAmmo   = 0;
    car.mortarLeft      = 0;
    car.missileLockId   = -1;
    car.missileLockProg = 0.0f;
    car.missileWarning  = false;
    car.empCharge = car.mountDeploy = car.launchKick = 0.0f;
    car.mountWeapon = DmWeaponKind::None;
    car.flipTimer = car.ccImmune = car.bulldozeTimer = car.abilityTell = car.hookArm = 0.0f;
    car.gatlingCooldown = car.aiSteer = 0.0f;
    car.slamBy = -1;
    car.slamTimer = car.driftTime = car.driftHold = 0.0f;
    car.swapBy = -1;
    car.swapTimer = 0.0f;
    car.swapArm = false;
    car.potatoTimer = car.potatoRest = car.ghostTimer = 0.0f;
    car.potatoBy = -1;
    car.aiBreach  = false;
    car.dmgHistory.fill(DmDamageRecord{});
    RepairBodywork(car);
    if (car.isPlayer) { killcamTimer_ = 0.0f; killcamKillerId_ = -1; }
}

void DeathmatchWorld::RepairBodywork(DmCar& car) {
    car.visDmgFront = car.visDmgRear = car.visDmgLeft = car.visDmgRight = car.visDmgEngine = 0.0f;
    car.visFrontDet = car.visRearDet = car.visMirLDet = car.visMirRDet = false;
    car.visHlLBroken = car.visHlRBroken = false;
}

void DeathmatchWorld::PlaceCarAtBestRespawn(DmCar& car, const CityArena& arena) {
    const auto& nodes = arena.GetNavNodes();
    if (nodes.empty()) return;

    // Random road node away from everybody, out of their sight if possible, and never where the car has just died
    std::vector<int> hidden, open;
    int   fallback = 0;
    float bestD    = -1.0f;
    const size_t samples = 60; // A random sample is enough; every node is tried only when nothing suits
    for (size_t t = 0; t < samples + nodes.size(); ++t) {
        if (t == samples && (!hidden.empty() || !open.empty())) break;
        const size_t i = (t < samples) ? DmRng(rngState_) % nodes.size() : t - samples;
        const auto& n = nodes[i];
        if (n.isRamp) continue;
        if (overtimeActive_ && std::hypot(n.pos.x, n.pos.z) > overtimeRadius_ - 20.0f) continue;
        float minD = 1e9f;
        bool  seen = false;
        for (const auto& o : cars_) {
            if (o.id == car.id || !o.alive) continue;
            const float d = Vector3Distance(n.pos, o.pos);
            minD = std::min(minD, d);
            float hitD = 0.0f; int hitB = -1;
            if (!seen && d >= kDM.minRespawnDist && d < 260.0f) {
                seen = !arena.RaycastLOS({ o.pos.x, o.pos.y + 1.4f, o.pos.z }, { n.pos.x, n.pos.y + 1.4f, n.pos.z }, hitD, hitB);
            }
        }
        if (minD > bestD) { bestD = minD; fallback = static_cast<int>(i); }
        if (minD < kDM.minRespawnDist) continue;
        if (car.deaths > 0 && Vector3Distance(n.pos, car.pos) < kDM.respawnMoveDist) continue;
        (seen ? open : hidden).push_back(static_cast<int>(i));
    }
    const std::vector<int>& pool = !hidden.empty() ? hidden : open;
    const auto& n = nodes[static_cast<size_t>(pool.empty() ? fallback : pool[DmRng(rngState_) % pool.size()])];
    float   yaw = 0.0f;
    Vector3 at  = n.pos;
    if (!n.neighbors.empty()) {
        const auto&   nb = nodes[static_cast<size_t>(n.neighbors[DmRng(rngState_) % n.neighbors.size()])];
        const Vector3 to = nb.pos;
        yaw = std::atan2(to.x - n.pos.x, to.z - n.pos.z);
        // Anywhere along the first half of the street, not only on the crossroads
        if (!nb.isRamp && nb.level == n.level) at = Vector3Lerp(n.pos, to, DmRngRange(rngState_, 0.0f, 0.45f));
    }
    RespawnCarAt(car, at, yaw);

    if (isMultiplayer_ && isHost_) {
        NetDmEventPacket ev{};
        ev.kind     = static_cast<uint8_t>(DmNetEventKind::Respawn);
        ev.actorId  = static_cast<uint8_t>(car.id);
        ev.targetId = static_cast<int32_t>(yaw * 1000.0f);
        ev.px = at.x; ev.py = at.y; ev.pz = at.z;
        outgoingEvents_.push_back(ev);
        car.netIgnoreTimer = 1.0f; // Drop the packets still describing the wreck
        car.netHasTarget   = false;
    }
}

DmWeaponKind DeathmatchWorld::RollWeightedWeapon(uint32_t& state) {
    static_assert(sizeof(kDM.padChance) / sizeof(float) == kDmWeaponKindCount);
    float sum = 0.0f;
    for (float w : kDM.padChance) sum += w;
    float r = DmRng01(state) * sum;
    for (int k = 1; k < kDmWeaponKindCount; ++k) if ((r -= kDM.padChance[k]) < 0.0f && kDM.padChance[k] > 0.0f) return static_cast<DmWeaponKind>(k);
    return DmWeaponKind::Rockets;
}

int DeathmatchWorld::FindSemiAimbotTarget(const DmCar& shooter, const CityArena& arena,
                                          float range, float coneCos, Vector3& outTargetPos) const {
    Vector3 fwd = shooter.GetForward();
    Vector3 eye{ shooter.pos.x, shooter.pos.y + 1.4f, shooter.pos.z };
    int bestId = -1;
    float bestDot = coneCos;

    for (const auto& c : cars_) {
        if (c.id == shooter.id || !c.alive || c.ghostTimer > 0.0f) continue;
        Vector3 tgt{ c.pos.x, c.pos.y + 1.0f, c.pos.z };
        Vector3 to = Vector3Subtract(tgt, eye);
        float d = Vector3Length(to);
        if (d < 2.0f || d > range) continue;
        float dot = (to.x * fwd.x + to.z * fwd.z) / std::max(0.01f, std::hypot(to.x, to.z));
        if (dot >= coneCos && dot > bestDot) {
            float hitDist = 0.0f;
            int hitBldg = -1;
            if (!arena.RaycastLOS(eye, tgt, hitDist, hitBldg)) {
                bestDot = dot;
                bestId  = c.id;
                outTargetPos = tgt;
            }
        }
    }
    return bestId;
}

void DeathmatchWorld::FireGatling(DmCar& shooter, CityArena& arena, bool broadcast) {
    // A remote shot was really fired: its owner alone knows its heat, a slightly different count here must not swallow bullets
    if (!shooter.alive || shooter.empTimer > 0.0f || (shooter.overheatTimer > 0.0f && !remoteShot_)) return;
    if (!remoteShot_) {
        if (shooter.gatlingCooldown > 0.0f) return;
        shooter.gatlingCooldown += kDM.gatlingCooldown;
    } else {
        // Remote shots arrive in small bursts: rate-limit with a budget instead of a strict cooldown
        if (shooter.netFireBudget < 1.0f) return;
        shooter.netFireBudget -= 1.0f;
    }

    shooter.invulnTimer = 0.0f; // Spawn protection is cancelled by the first shot
    shooter.ghostTimer  = 0.0f;
    shooter.gatlingHeat = std::min(100.0f, shooter.gatlingHeat + kDM.gatlingHeatPerSec * kDM.gatlingCooldown);
    shooter.sinceShot   = 0.0f;
    if (shooter.gatlingHeat >= 100.0f) shooter.overheatTimer = kDM.gatlingOverheatLock;

    const Vector3 fwd = shooter.GetForward();
    const Vector3 origin{ shooter.pos.x + fwd.x * 0.6f, shooter.pos.y + 1.55f, shooter.pos.z + fwd.z * 0.6f };
    Vector3 aimPos{};
    int lockedId = -1;
    if (remoteShot_) {
        // The remote shooter already ran its own aim assist: only check that the claim is plausible here
        if (remoteShot_->lockedTarget < cars_.size() && remoteShot_->lockedTarget != shooter.id) {
            const DmCar& t = cars_[remoteShot_->lockedTarget];
            aimPos = { t.pos.x, t.pos.y + 1.0f, t.pos.z };
            float hd = 0.0f; int hb = -1;
            if (t.alive && Vector3Distance(origin, aimPos) < kDM.gatlingRange * 1.15f &&
                !arena.RaycastLOS(origin, aimPos, hd, hb)) lockedId = t.id;
        }
    } else {
        lockedId = FindSemiAimbotTarget(shooter, arena, kDM.gatlingRange, kDM.gatlingConeCos, aimPos);
    }
    Vector3 cablePos{};
    bool atCable = lockedId < 0 && !remoteShot_ && BallTargetFor(shooter, arena, cablePos); // No car in sight: helps with the cable of a crane
    const bool atCarrier = lockedId < 0 && !remoteShot_ && !atCable && CarrierTargetFor(shooter, arena, IsBot(shooter) ? 0.94f : 0.985f, cablePos);
    if (atCarrier) atCable = true;
    else if (lockedId < 0 && !remoteShot_ && shooter.aiWall >= 0) {
        const CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(shooter.aiWall)];
        const float h = std::min(b.height * 0.6f, 4.0f + 0.10f * Vector3Distance(origin, b.center));
        cablePos = { b.center.x + DmRngRange(rngState_, -0.3f, 0.3f) * b.halfW, b.center.y + h + DmRngRange(rngState_, -1.2f, 1.2f), b.center.z + DmRngRange(rngState_, -0.3f, 0.3f) * b.halfD };
        atCable = true;
    }

    const Vector3 along = SafeDir({ fwd.x, std::tan(std::clamp(shooter.pitch, -0.35f, 0.35f)), fwd.z }, fwd); // Follows the slope of the street
    Vector3 targetPos = Vector3Add(origin, Vector3Scale(along, kDM.gatlingRange));
    if (remoteShot_ && lockedId < 0) {
        Vector3 d = SafeDir({ remoteShot_->dx, remoteShot_->dy, remoteShot_->dz }, fwd);
        targetPos = Vector3Add(origin, Vector3Scale(d, kDM.gatlingRange));
    }
    if (atCable) targetPos = cablePos;
    if (lockedId >= 0) {
        targetPos = {
            aimPos.x + DmRngRange(rngState_, -kDM.gatlingSpreadM, kDM.gatlingSpreadM),
            aimPos.y + DmRngRange(rngState_, -kDM.gatlingSpreadM * 0.5f, kDM.gatlingSpreadM * 0.5f),
            aimPos.z + DmRngRange(rngState_, -kDM.gatlingSpreadM, kDM.gatlingSpreadM)
        };
        if (IsBot(shooter)) {
            // Bots: the first bullets go wide, then the aim tightens; distance and speed across the line of fire keep it loose
            const DmBotSkill& sk = Skill();
            const DmCar& t = cars_[static_cast<size_t>(lockedId)];
            const Vector3 los = SafeDir({ aimPos.x - origin.x, 0.0f, aimPos.z - origin.z }, fwd);
            const float across = std::fabs((t.vel.x - shooter.vel.x) * los.z - (t.vel.z - shooter.vel.z) * los.x);
            const float k   = std::clamp((shooter.aiAimTime - sk.reaction) / sk.settle, 0.0f, 1.0f);
            const float err = (sk.startError + (sk.endError - sk.startError) * k) * (0.45f + 0.55f * Vector3Distance(origin, aimPos) / 45.0f) * (1.0f + across / 50.0f);
            float side = DmRngRange(rngState_, -1.0f, 1.0f);
            if (k < 0.25f) side = (side < 0.0f ? -0.75f : 0.75f) + side * 0.25f;
            targetPos.x += los.z * side * err; targetPos.z -= los.x * side * err;
            targetPos.y += DmRngRange(rngState_, -0.12f, 0.30f) * err;
        }
        shooter.turretYaw = WrapAngle(shooter.yaw - std::atan2(aimPos.x - origin.x, aimPos.z - origin.z));
    } else {
        shooter.turretYaw = atCable ? WrapAngle(shooter.yaw - std::atan2(cablePos.x - origin.x, cablePos.z - origin.z)) : 0.0f;
    }
    const Vector3 dir = SafeDir(Vector3Subtract(targetPos, origin), fwd);
    shooter.turretSpin += 0.8f;

    if (shooter.isPlayer && !attractMode_) audioEvents_.gatlingMine = true;
    else audioEvents_.gatling.Add(shooter.pos);
    if ((tick_ & 7u) == 0u) FrightenPeds(shooter.pos, 26.0f);

    if (broadcast && isMultiplayer_) {
        NetDmFirePacket fp{};
        fp.shooterId    = static_cast<uint8_t>(shooter.id);
        fp.weaponKind   = 0;
        fp.lockedTarget = (lockedId >= 0) ? static_cast<uint8_t>(lockedId) : 255;
        fp.px = origin.x; fp.py = origin.y; fp.pz = origin.z;
        fp.dx = dir.x;    fp.dy = dir.y;    fp.dz = dir.z;
        outgoingFires_.push_back(fp);
    }

    // Closest hit along the ray: city, explosive props, traffic, then the locked car
    int hitBldg = -1;
    const Vector3 rayEnd = Vector3Add(origin, Vector3Scale(dir, kDM.gatlingRange));
    float cityD = kDM.gatlingRange;
    const bool hitCity = arena.RaycastLOS(origin, rayEnd, cityD, hitBldg);
    float bestD = std::min(cityD, kDM.gatlingRange);
    auto rayHit = [&](Vector3 center, float radius, float& outD) {
        float proj = Vector3DotProduct(Vector3Subtract(center, origin), dir);
        if (proj <= 0.0f || proj >= bestD) return false;
        if (Vector3Distance(Vector3Add(origin, Vector3Scale(dir, proj)), center) > radius) return false;
        outD = proj;
        return true;
    };
    int hitProp = -1, hitUnit = -1, hitCar = -1;
    const auto& props = arena.GetExplosiveProps();
    for (size_t i = 0; i < props.size(); ++i) {
        float d = 0.0f;
        if (props[i].state == ExplosivePropState::Intact &&
            rayHit({ props[i].pos.x, props[i].pos.y + 1.2f, props[i].pos.z }, props[i].radius + 0.5f, d)) {
            bestD = d; hitProp = static_cast<int>(i);
        }
    }
    for (size_t i = 0; i < traffic_.size(); ++i) {
        float d = 0.0f;
        if (traffic_[i].alive && rayHit({ traffic_[i].pos.x, traffic_[i].pos.y + 0.9f, traffic_[i].pos.z }, 2.4f, d)) {
            bestD = d; hitUnit = static_cast<int>(i); hitProp = -1;
        }
    }
    for (const auto& c : cars_) {
        float d = 0.0f;
        if (c.alive && c.id != shooter.id && rayHit({ c.pos.x, c.pos.y + 1.0f, c.pos.z }, 2.1f, d)) {
            bestD = d; hitCar = c.id; hitUnit = -1; hitProp = -1;
        }
    }

    float ballD = 0.0f;
    const int hitBall = BallOnRay(origin, dir, bestD, arena, ballD);
    if (hitBall >= 0) { bestD = ballD; hitCar = hitUnit = hitProp = -1; }

    if (IsAuthority()) {
        if (hitBall >= 0) {
            DamageBall(hitBall, kDM.gatlingTrafficDmg, shooter.id, arena);
        } else if (hitCar >= 0) {
            const float far = std::clamp((bestD - kDM.gatlingFalloffStart) / (kDM.gatlingRange - kDM.gatlingFalloffStart), 0.0f, 1.0f);
            const float dmg = kDM.gatlingCarDmg * (1.0f - (1.0f - kDM.gatlingFarDmgFrac) * far);
            ApplyDamageToCar(cars_[static_cast<size_t>(hitCar)], dmg, shooter.id, DmWeaponKind::None, arena, dir);
        } else if (hitUnit >= 0) {
            DmTrafficUnit& u = traffic_[static_cast<size_t>(hitUnit)];
            DamageTraffic(u, kDM.gatlingTrafficDmg, shooter.id, arena);
        } else if (hitProp >= 0) {
            arena.DamageExplosiveProp(hitProp, kDM.gatlingBldgDmg, shooter.id);
        }
    }
    const Vector3 end = Vector3Add(origin, Vector3Scale(dir, bestD));
    if (hitBall < 0 && hitCar < 0 && hitUnit < 0 && hitProp < 0 && hitCity && hitBldg >= 0) GatlingOnFacade(arena, hitBldg, end, shooter.id);
    // Bullets that reach the player are red, and every hit on a car throws a shower of sparks
    const bool onPlayer = (hitCar >= 0 && hitCar == localPlayerIdx_ && !attractMode_);
    if (tracers_.size() < 160) tracers_.push_back({ origin, end, onPlayer ? Color{ 255, 92, 62, 255 } : Color{ 255, 206, 98, 255 }, 0.11f, 0.11f, shooter.id });
    if (Vector3DistanceSqr(shooter.pos, GetPlayer().pos) < 45.0f * 45.0f) {
        // Brass case thrown out on the right of the cannon
        const Vector3 r{ -fwd.z, 0.0f, fwd.x };
        const float side = DmRngRange(rngState_, 2.2f, 4.0f);
        if (Particle* pc = AddParticle(ParticleKind::Casing, { shooter.pos.x + r.x * 0.3f, shooter.pos.y + 1.75f, shooter.pos.z + r.z * 0.3f },
                                       { shooter.vel.x + r.x * side, DmRngRange(rngState_, 2.0f, 3.6f), shooter.vel.z + r.z * side },
                                       Color{ 226, 168, 62, 255 }, 0.075f, 0.9f, 0.0f)) pc->groundY = shooter.groundY;
    }
    if (hitCar < 0 && hitCity) AddParticle(ParticleKind::Smoke, end, { -dir.x * 2.0f, 1.2f, -dir.z * 2.0f }, Color{ 118, 114, 110, 130 }, 0.22f, 0.45f, 2.6f);
    if (hitCar >= 0) EmitSparks(end, 9, onPlayer ? Color{ 255, 150, 84, 255 } : Color{ 255, 226, 140, 255 });
    else if (hitCity || hitProp >= 0 || hitUnit >= 0 || hitBall >= 0) EmitSparks(end, 2, Color{ 255, 214, 110, 255 });
}

void DeathmatchWorld::EmitSparks(Vector3 pos, int count, Color col) {
    if (count >= 8) AddParticle(ParticleKind::Glow, pos, { 0, 0, 0 }, col, 0.55f, 0.07f, 0.6f);
    for (int i = 0; i < count && particles_.size() < 1000; ++i) {
        Particle pt{};
        pt.pos     = pos;
        pt.vel     = { DmRngRange(rngState_, -10.0f, 10.0f), DmRngRange(rngState_, 1.5f, 10.0f), DmRngRange(rngState_, -10.0f, 10.0f) };
        pt.color   = col;
        pt.size    = DmRngRange(rngState_, 0.07f, 0.14f);
        pt.maxLife = DmRngRange(rngState_, 0.18f, 0.45f);
        pt.life    = pt.maxLife;
        pt.kind    = ParticleKind::Spark;
        particles_.push_back(pt);
    }
}

void DeathmatchWorld::FireSecondary(DmCar& shooter, CityArena& arena, bool broadcast) {
    if (!shooter.alive || shooter.empTimer > 0.0f || shooter.secondaryCd > 0.0f) return;
    if (shooter.secondaryWeapon == DmWeaponKind::None || shooter.secondaryAmmo <= 0) return;
    if (shooter.secondaryWeapon == DmWeaponKind::Switch && !remoteShot_ && PickSwap(shooter) < 0) { // Nobody to exchange with: it is kept
        shooter.secondaryCd = 0.4f;
        if (shooter.id == localPlayerIdx_ && !attractMode_) PushAnnouncer("SWITCH IMPOSSIBLE", "PERSONNE N'EST DISPONIBLE", DmWeaponTint(DmWeaponKind::Switch), 1.2f);
        return;
    }
    if (!remoteShot_ && ((shooter.secondaryWeapon == DmWeaponKind::OrbitalStrike && !strike_.empty()) || (shooter.secondaryWeapon == DmWeaponKind::HotPotato && PickPotato(shooter) < 0))) { // Kept as well
        shooter.secondaryCd = 0.4f;
        const bool potato = shooter.secondaryWeapon == DmWeaponKind::HotPotato;
        if (shooter.id == localPlayerIdx_ && !attractMode_) PushAnnouncer(potato ? "PATATE CHAUDE" : "FRAPPE IMPOSSIBLE", potato ? "PERSONNE A PORTEE" : "UNE FRAPPE EST EN COURS", DmWeaponTint(shooter.secondaryWeapon), 1.2f);
        return;
    }
    if (const bool under = arena.RelativeY(shooter.pos) < -3.0f; shooter.secondaryWeapon == DmWeaponKind::SuperOrbital && !remoteShot_ && (under || PickMortar(shooter.id, shooter.pos, arena) < 0)) { // Kept too
        shooter.secondaryCd = 0.4f;
        if (shooter.id == localPlayerIdx_ && !attractMode_) PushAnnouncer("MORTIER ORBITAL", under ? "IMPOSSIBLE SOUS TERRE" : "PERSONNE A MOINS DE 250 M", DmWeaponTint(DmWeaponKind::SuperOrbital), 1.2f);
        return;
    }

    shooter.invulnTimer = 0.0f;
    shooter.ghostTimer  = 0.0f;
    const DmWeaponKind wk = shooter.secondaryWeapon;
    const int round = std::max(0, (wk == DmWeaponKind::Rockets ? kDM.rocketAmmo : kDM.missileAmmo) - shooter.secondaryAmmo); // Which tube
    --shooter.secondaryAmmo;

    Vector3 fwd = shooter.GetForward();
    // Follow the slope of the car, and level the shot with the target held by the aim assist
    Vector3 dir = SafeDir({ fwd.x, std::tan(std::clamp(shooter.pitch, -0.35f, 0.35f)), fwd.z }, fwd);
    Vector3 origin{ shooter.pos.x + fwd.x * 2.4f, shooter.pos.y + 1.15f, shooter.pos.z + fwd.z * 2.4f };
    if (shooter.aimbotHasTarget) {
        float hd = std::hypot(shooter.aimbotTargetPos.x - origin.x, shooter.aimbotTargetPos.z - origin.z);
        dir = SafeDir({ fwd.x, std::clamp((shooter.aimbotTargetPos.y - origin.y) / std::max(4.0f, hd), -0.5f, 0.5f), fwd.z }, fwd);
    }
    // A locked missile leaves its tube already turned towards the target, even at the edge of the screen
    if (wk == DmWeaponKind::HomingMissiles && shooter.missileLockProg >= 0.99f && shooter.missileLockId >= 0) {
        const Vector3 tp = cars_[static_cast<size_t>(shooter.missileLockId)].pos;
        dir = SafeDir({ tp.x - origin.x, tp.y + 1.0f - origin.y, tp.z - origin.z }, dir);
    }
    if (remoteShot_) {
        Vector3 po{ remoteShot_->px, remoteShot_->py, remoteShot_->pz };
        if (Vector3Distance(po, origin) < (wk == DmWeaponKind::BlackHole ? kDM.vortexMaxThrow + 25.0f : 25.0f)) origin = po;
        dir = SafeDir({ remoteShot_->dx, remoteShot_->dy, remoteShot_->dz }, dir);
    }
    int lockId = (shooter.missileLockProg >= 0.99f) ? shooter.missileLockId : -1;
    if (wk == DmWeaponKind::HotPotato && !remoteShot_) lockId = PickPotato(shooter);
    if (wk == DmWeaponKind::BlackHole && !remoteShot_) origin = VortexSpot(shooter, arena);

    if (broadcast && isMultiplayer_) {
        NetDmFirePacket fp{};
        fp.shooterId    = static_cast<uint8_t>(shooter.id);
        fp.weaponKind   = FireCode(wk);
        fp.lockedTarget = (lockId >= 0) ? static_cast<uint8_t>(lockId) : 255;
        fp.px = origin.x; fp.py = origin.y; fp.pz = origin.z;
        fp.dx = dir.x;    fp.dy = dir.y;    fp.dz = dir.z;
        outgoingFires_.push_back(fp);
    }

    switch (wk) {
        case DmWeaponKind::Rockets:
        case DmWeaponKind::HomingMissiles: {
            const bool homing = (wk == DmWeaponKind::HomingMissiles);
            shooter.secondaryCd = homing ? 0.65f : kDM.rocketCooldown;
            DmProjectile p{};
            p.id      = nextProjId_++;
            p.kind    = wk;
            p.ownerId = shooter.id;
            p.pos     = origin;
            p.vel     = Vector3Scale(dir, homing ? kDM.missileSpeed : kDM.rocketSpeed);
            p.life    = homing ? kDM.missileLife : 4.0f;
            p.targetCarId = homing ? lockId : -1;
            LaunchFx(shooter, p, round);
            projectiles_.push_back(p);
            if (homing) { shooter.missileLockProg = 0.0f; audioEvents_.missileFire.Add(shooter.pos); }
            else audioEvents_.rocketFire.Add(shooter.pos);
            break;
        }
        case DmWeaponKind::Mines: {
            shooter.secondaryCd = 0.45f;
            if (static_cast<int>(mines_.size()) >= kDM.mineMaxActive) mines_.erase(mines_.begin());
            DmMine m{};
            m.id       = nextMineId_++;
            m.ownerId  = shooter.id;
            m.pos      = { shooter.pos.x - fwd.x * 3.4f, shooter.pos.y + 0.4f, shooter.pos.z - fwd.z * 3.4f };
            m.pos.y    = arena.GroundHeightAt(m.pos) + 0.12f;
            m.armTimer = kDM.mineArmDelay;
            m.life     = kDM.mineLife;
            m.from     = LauncherMouth(shooter, DmWeaponKind::Mines, 0);
            m.age      = 0.0f;
            mines_.push_back(m);
            audioEvents_.mineDrop.Add(m.pos);
            break;
        }
        case DmWeaponKind::Emp:
            shooter.secondaryCd = 0.8f;
            shooter.empCharge   = kDM.empChargeSec;
            audioEvents_.abilityCharge.Add(shooter.pos);
            break;
        case DmWeaponKind::NitroRam:
            shooter.nitroRamTimer = kDM.nitroRamDuration;
            shooter.secondaryCd   = 0.5f;
            audioEvents_.nitroRamStart.Add(shooter.pos);
            break;
        case DmWeaponKind::Switch: // The host draws the other car
            shooter.secondaryCd = 0.5f;
            shooter.swapArm     = IsAuthority();
            break;
        case DmWeaponKind::OrbitalStrike: // The host draws the circles, and sends them
            shooter.secondaryCd = 0.8f;
            if (IsAuthority() && strike_.empty()) StartStrike(shooter.id, arena);
            break;
        case DmWeaponKind::HotPotato:
            shooter.secondaryCd = 0.5f;
            if (IsAuthority()) {
                int to = lockId;
                if (remoteShot_ && (to < 0 || to == shooter.id || !cars_[static_cast<size_t>(to)].alive || cars_[static_cast<size_t>(to)].potatoTimer > 0.0f || Vector3Distance(cars_[static_cast<size_t>(to)].pos, shooter.pos) > kDM.potatoRange * 1.3f)) to = PickPotato(shooter);
                if (to < 0) { shooter.secondaryAmmo = 1; break; } // Nobody left: kept
                GivePotato(cars_[static_cast<size_t>(to)], shooter.id, -1, kDM.potatoSec);
                TellPotato(cars_[static_cast<size_t>(to)], shooter.id, -1, kDM.potatoSec);
            }
            break;
        case DmWeaponKind::BlackHole:
            shooter.secondaryCd = 0.5f;
            if (IsAuthority()) OpenVortex(shooter.id, origin);
            audioEvents_.hookFire.Add(shooter.pos);
            break;
        case DmWeaponKind::Ghost:
            shooter.secondaryCd = 0.5f;
            StartGhost(shooter);
            break;
        case DmWeaponKind::SuperOrbital:
            shooter.secondaryCd = 0.8f;
            StartMortar(shooter);
            break;
        default:
            break;
    }
    if (shooter.secondaryAmmo <= 0) shooter.secondaryWeapon = DmWeaponKind::None;
}

// Seconds before the missile reaches this car, from the speed at which they get closer: a car running away has more time
float DeathmatchWorld::MissileEta(const DmProjectile& pr, const DmCar& car) {
    const Vector3 to = Vector3Subtract({ car.pos.x, car.pos.y + 1.0f, car.pos.z }, pr.pos);
    const float   d  = Vector3Length(to);
    if (d < 0.1f) return 0.0f;
    const float closing = Vector3DotProduct(Vector3Subtract(pr.vel, car.vel), Vector3Scale(to, 1.0f / d));
    return std::max(0.0f, d - 2.6f) / std::max(12.0f, closing);
}

void DeathmatchWorld::DeployFlares(DmCar& shooter, bool broadcast) {
    if (!shooter.alive || shooter.flaresCooldown > 0.0f || shooter.empTimer > 0.0f) return;
    shooter.flaresCooldown = kDM.archetypes[static_cast<int>(shooter.archetype)].flaresCooldown;
    audioEvents_.flaresDeploy.Add(shooter.pos);

    Vector3 fwd = shooter.GetForward();
    Vector3 right = shooter.GetRight();
    int firstFlareId = -1;
    for (int i = 0; i < kDM.flaresCount; ++i) {
        DmFlare fl{};
        fl.id      = nextFlareId_++;
        if (firstFlareId < 0) firstFlareId = fl.id;
        fl.ownerId = shooter.id;
        float side = (i % 2 == 0) ? 1.0f : -1.0f;
        fl.pos = LauncherMouth(shooter, DmWeaponKind::None, i);
        fl.vel = { -fwd.x * DmRngRange(rngState_, 8.0f, 16.0f) + right.x * side * DmRngRange(rngState_, 6.0f, 14.0f),
                   DmRngRange(rngState_, 5.0f, 11.0f),
                   -fwd.z * DmRngRange(rngState_, 8.0f, 16.0f) + right.z * side * DmRngRange(rngState_, 6.0f, 14.0f) };
        fl.life = kDM.flaresLife;
        flares_.push_back(fl);
    }

    // Every missile on its way is lured. The one about to hit goes back to the car that fired it, whose new owner gets the kill.
    // Online, the machine of the player who pressed decides (flag of the packet): the others only allow for the delay
    const bool  told   = remoteShot_ != nullptr;
    const float window = !told ? kDM.flaresReturnSec : ((remoteShot_->flags & 1) ? kDM.flaresReturnSec + 0.7f : 0.0f);
    bool returned = false;
    for (auto& pr : projectiles_) {
        if (!pr.active || pr.kind != DmWeaponKind::HomingMissiles) continue;
        if (pr.targetCarId != shooter.id || Vector3Distance(pr.pos, shooter.pos) > kDM.flaresBreakRadius) continue;
        const int from = pr.ownerId;
        if (MissileEta(pr, shooter) <= window && from >= 0 && from < static_cast<int>(cars_.size()) && from != shooter.id && cars_[static_cast<size_t>(from)].alive) {
            const Vector3 to = cars_[static_cast<size_t>(from)].pos;
            pr.ownerId     = shooter.id;
            pr.targetCarId = from;
            pr.life        = kDM.missileLife;
            pr.vel         = Vector3Scale(SafeDir({ to.x - pr.pos.x, to.y + 1.0f - pr.pos.y, to.z - pr.pos.z }, Vector3Negate(pr.vel)), kDM.missileSpeed);
            returned = true;
            AddExplosionFx(pr.pos, 3.0f, Color{ 120, 255, 190, 255 }, 3);
            if (shooter.id == localPlayerIdx_)  PushAnnouncer("RETOUR A L'ENVOYEUR !", cars_[static_cast<size_t>(from)].driverName, Color{ 90, 255, 160, 255 }, 1.4f);
            else if (from == localPlayerIdx_)   PushAnnouncer("MISSILE RENVOYE !", "par " + shooter.driverName, Color{ 255, 84, 66, 255 }, 1.4f);
        } else {
            pr.targetCarId  = -1;
            pr.decoyFlareId = firstFlareId;
        }
    }
    if (city_) LoseShells(shooter, *city_);

    if (broadcast && isMultiplayer_) {
        NetDmFirePacket fp{};
        fp.shooterId  = static_cast<uint8_t>(shooter.id);
        fp.weaponKind = 7; // Flares
        fp.flags      = returned ? 1 : 0;
        fp.px = shooter.pos.x; fp.py = shooter.pos.y; fp.pz = shooter.pos.z;
        outgoingFires_.push_back(fp);
    }
}

void DeathmatchWorld::TriggerEmpWave(DmCar& shooter, CityArena& arena) {
    audioEvents_.empPulse.Add(shooter.pos);
    AddEmpFx(shooter.pos, kDM.empRadius, Color{ 72, 224, 255, 255 });
    AddShakeFrom(shooter.pos, 0.75f);

    // Destroy nearby mines
    for (auto& m : mines_) {
        if (m.active && Vector3Distance(m.pos, shooter.pos) <= kDM.empRadius) {
            m.active = false;
        }
    }
    // Deflect nearby missiles
    for (auto& pr : projectiles_) {
        if (pr.active && pr.kind == DmWeaponKind::HomingMissiles && Vector3Distance(pr.pos, shooter.pos) <= kDM.empRadius) {
            pr.targetCarId = -1;
            Vector3 away = Vector3Normalize(Vector3Subtract(pr.pos, shooter.pos));
            pr.vel = Vector3Scale(away, kDM.missileSpeed);
        }
    }
    // Stun & slow all enemy cars in 22m radius for 3.0s
    for (auto& c : cars_) {
        if (c.id == shooter.id || !c.alive || c.invulnTimer > 0.0f) continue;
        if (Vector3Distance(c.pos, shooter.pos) <= kDM.empRadius) {
            c.empTimer = kDM.empDuration;
            c.missileLockProg = 0.0f;
            if (!isMultiplayer_ || isHost_) {
                Vector3 dir = Vector3Normalize(Vector3Subtract(c.pos, shooter.pos));
                ApplyDamageToCar(c, kDM.empDmg, shooter.id, DmWeaponKind::Emp, arena, dir);
            }
        }
    }
}

void DeathmatchWorld::DetachCarVisualPart(DmCar& car, DetachedPartKind kind, Vector3 hitDir) {
    bool* flag = nullptr;
    if (kind == DetachedPartKind::Front)   flag = &car.visFrontDet;
    if (kind == DetachedPartKind::Rear)    flag = &car.visRearDet;
    if (kind == DetachedPartKind::MirrorL) flag = &car.visMirLDet;
    if (kind == DetachedPartKind::MirrorR) flag = &car.visMirRDet;
    if (!flag || *flag) return;
    *flag = true;

    DetachedCarPart dp{};
    dp.pos         = { car.pos.x, car.pos.y + 1.0f, car.pos.z };
    dp.vel         = { hitDir.x * 10.0f + car.vel.x * 0.4f + DmRngRange(rngState_, -4.0f, 4.0f),
                       DmRngRange(rngState_, 6.0f, 12.0f),
                       hitDir.z * 10.0f + car.vel.z * 0.4f + DmRngRange(rngState_, -4.0f, 4.0f) };
    dp.yaw         = car.yaw;
    dp.angVel      = { DmRngRange(rngState_, -8.0f, 8.0f), DmRngRange(rngState_, -8.0f, 8.0f), DmRngRange(rngState_, -8.0f, 8.0f) };
    dp.maxLife     = 5.5f;
    dp.life        = dp.maxLife;
    dp.groundY     = car.groundY;
    dp.archetype   = car.archetype;
    dp.kind        = kind;
    dp.look        = car.look;
    detachedParts_.push_back(dp);
}

void DeathmatchWorld::ApplyVisualHit(DmCar& victim, float visInc, Vector3 hitDir) {
    // Directional bodywork damage: +0.03 per bullet, +0.45 (and a torn panel) per heavy hit
    const Vector3 fwd = victim.GetForward(), rgt = victim.GetRight();
    const float dFwd = hitDir.x * fwd.x + hitDir.z * fwd.z;
    const float dRgt = hitDir.x * rgt.x + hitDir.z * rgt.z;
    float* zone = &victim.visDmgLeft;
    if (dFwd < -0.35f)     zone = &victim.visDmgFront;
    else if (dFwd > 0.35f) zone = &victim.visDmgRear;
    else if (dRgt < 0.0f)  zone = &victim.visDmgRight; // Pushed to the left = hit on the right flank
    *zone = std::min(1.0f, *zone + visInc);
    // The engine sits under the hood: front hits hurt it the most
    victim.visDmgEngine = std::min(1.0f, victim.visDmgEngine + visInc * ((zone == &victim.visDmgFront) ? 0.75f : 0.35f));

    if (visInc >= 0.40f) {
        if (!victim.visFrontDet)     DetachCarVisualPart(victim, DetachedPartKind::Front,   hitDir);
        else if (!victim.visRearDet) DetachCarVisualPart(victim, DetachedPartKind::Rear,    hitDir);
        else if (!victim.visMirLDet) DetachCarVisualPart(victim, DetachedPartKind::MirrorL, hitDir);
        else if (!victim.visMirRDet) DetachCarVisualPart(victim, DetachedPartKind::MirrorR, hitDir);
    }
}

void DeathmatchWorld::ApplyImpulse(DmCar& car, Vector3 impulse) {
    car.impulse.x += impulse.x;
    car.impulse.z += impulse.z;
    float l = std::hypot(car.impulse.x, car.impulse.z);
    if (l > 40.0f) { car.impulse.x *= 40.0f / l; car.impulse.z *= 40.0f / l; }
    car.netHitImpulse = Vector3Add(car.netHitImpulse, impulse); // Forwarded to the owning client by the host
}

// Direction arc, red edges, light shake and metallic impact (host, solo and client alike)
void DeathmatchWorld::PresentPlayerHit(int attackerId, float dmg, bool bullet) {
    if (attractMode_ || attackerId < 0 || attackerId == localPlayerIdx_ || attackerId >= static_cast<int>(cars_.size())) return;
    DmHitIndicator* slot = nullptr;
    for (auto& h : hitIndicators_) if (h.attackerId == attackerId) slot = &h;
    if (!slot) {
        if (hitIndicators_.size() >= 6) hitIndicators_.erase(hitIndicators_.begin());
        hitIndicators_.push_back(DmHitIndicator{});
        slot = &hitIndicators_.back();
        slot->attackerId = attackerId;
    }
    slot->from  = cars_[static_cast<size_t>(attackerId)].pos;
    slot->life  = 1.0f;
    slot->power = std::min(1.0f, slot->power + 0.08f + dmg * 0.010f);
    postFx_.hitFlash = std::min(1.0f, postFx_.hitFlash + 0.10f + dmg * 0.012f);
    if (bullet) {
        postFx_.shakeIntensity = std::max(postFx_.shakeIntensity, kDM.bulletHitShake);
        if (bulletHitSfxCd_ <= 0.0f) { audioEvents_.bulletHit = true; bulletHitSfxCd_ = 0.075f; }
    }
}

void DeathmatchWorld::ApplyDamageToCar(DmCar& victim, float dmg, int attackerId, DmWeaponKind weapon,
                                       CityArena& arena, Vector3 hitDir, bool isEnvCollapse,
                                       bool isChainProp, bool isRam) {
    if (!IsAuthority() || matchOver_ || !victim.alive || dmg <= 0.0f || victim.invulnTimer > 0.0f) return;

    // Weak point: hits that come from behind
    const float rear = kDM.archetypes[static_cast<int>(victim.archetype)].rearDmgMult;
    if (rear > 1.0f && attackerId >= 0 && attackerId != victim.id && !isEnvCollapse && !isChainProp && weapon != DmWeaponKind::Emp) {
        const Vector3 vf = victim.GetForward();
        if (hitDir.x * vf.x + hitDir.z * vf.z > 0.6f * std::hypot(hitDir.x, hitDir.z) && std::hypot(hitDir.x, hitDir.z) > 0.2f) {
            dmg *= rear;
            if (attackerId == localPlayerIdx_) weakHitTimer_ = 0.25f;
        }
    }
    victim.hp = std::max(0.0f, victim.hp - dmg);
    const bool environment = (attackerId < 0) && !isEnvCollapse && !isChainProp;
    const bool light = (weapon == DmWeaponKind::None && !isRam && !isEnvCollapse && !isChainProp);
    ApplyVisualHit(victim, environment ? 0.004f * dmg : (light ? 0.03f : 0.45f), hitDir);

    if (victim.isPlayer) PresentPlayerHit(attackerId, dmg, light);
    victim.netHitDmg += dmg;
    if (attackerId >= 0) { victim.netHitBy = attackerId; victim.netHitWeapon = static_cast<uint8_t>(weapon); }
    if (attackerId >= 0 && attackerId == localPlayerIdx_ && attackerId != victim.id) hitMarkerTimer_ = 0.12f;

    // Damage history for assists: refresh the attacker's record, else take a free or the oldest slot
    if (attackerId >= 0 && attackerId != victim.id) {
        DmDamageRecord* slot = nullptr;
        for (auto& rec : victim.dmgHistory) {
            if (rec.attackerId == attackerId) { slot = &rec; break; }
        }
        if (!slot) {
            slot = &victim.dmgHistory[0];
            for (auto& rec : victim.dmgHistory) {
                if (rec.attackerId < 0) { slot = &rec; break; }
                if (rec.lastHitAge > slot->lastHitAge) slot = &rec;
            }
            *slot = DmDamageRecord{ attackerId, 0.0f, 0.0f };
        }
        slot->dmgAccum  += dmg;
        slot->lastHitAge = 0.0f;
    }

    if (victim.hp <= 0.0f) ExplodeCar(victim, attackerId, weapon, arena, isEnvCollapse, isChainProp, isRam);
}

void DeathmatchWorld::ExplodeCar(DmCar& victim, int killerId, DmWeaponKind weapon, CityArena& arena,
                                 bool isEnvCollapse, bool isChainProp, bool isRam) {
    (void)arena;
    if (!victim.alive) return;
    if (killerId >= static_cast<int>(cars_.size())) killerId = -1;
    // Whoever has just sent this car there with a Switch gets the kill, whatever the cause
    const bool bySwitch = victim.swapTimer > 0.0f && victim.swapBy >= 0 && victim.swapBy < static_cast<int>(cars_.size()) && victim.swapBy != killerId && victim.swapBy != victim.id;
    if (bySwitch) { killerId = victim.swapBy; isEnvCollapse = isChainProp = isRam = false; }
    const bool isSuicide = (killerId == victim.id);
    const bool isBounty  = victim.mostWanted && !isSuicide && killerId >= 0;
    int  pts = 0, assistId = -1, multi = 0;
    bool revenge = false;

    // Assist: >= 15 HP dealt during the last 8 s by somebody else than the killer (best contributor)
    float bestAssist = kDM.assistMinDmg;
    for (const auto& rec : victim.dmgHistory) {
        if (rec.attackerId >= 0 && rec.attackerId != killerId && rec.attackerId != victim.id &&
            rec.attackerId < static_cast<int>(cars_.size()) &&
            rec.lastHitAge <= kDM.assistWindowSec && rec.dmgAccum >= bestAssist) {
            bestAssist = rec.dmgAccum;
            assistId   = rec.attackerId;
        }
    }
    if (assistId >= 0) {
        cars_[static_cast<size_t>(assistId)].score += kDM.ptsAssist;
        ++cars_[static_cast<size_t>(assistId)].assists;
    }

    ++victim.deaths;
    victim.killStreak   = 0;
    victim.respawnTimer = kDM.respawnDelay;

    if (isSuicide) {
        pts = kDM.ptsSuicide;
        victim.score += pts;
    } else if (killerId >= 0) {
        DmCar& killer = cars_[static_cast<size_t>(killerId)];
        ++killer.kills;
        ++killer.killStreak;
        killer.bestStreak = std::max(killer.bestStreak, killer.killStreak);

        if (isBounty)                          pts = kDM.ptsMostWanted;
        else if (isEnvCollapse || isChainProp) pts = kDM.ptsEnvironmental;
        else if (isRam)                        pts = kDM.ptsRamKill;
        else                                   pts = kDM.ptsKill;
        if (isRam)                         ++killer.ramKills;
        if (weapon == DmWeaponKind::Mines) ++killer.mineKills;

        multi = (matchTime_ - killer.lastKillTime <= kDM.multiKillWindowSec) ? killer.multiKillCount + 1 : 1;
        killer.multiKillCount = multi;
        killer.lastKillTime   = matchTime_;
        revenge = (killer.lastKillerId == victim.id);
        if (multi >= 2 || revenge) pts += kDM.ptsMultiOrRevenge;
        if (revenge) killer.lastKillerId = -1;
        pts = static_cast<int>(std::lround(static_cast<float>(pts) * killer.GetPointsMult())); // Pedestrians on the spikes
        killer.score += pts;
        killer.nitro = std::min(1.0f, killer.nitro + kDM.nitroKill);
    }
    if (!isSuicide) victim.lastKillerId = killerId;

    const uint8_t code = bySwitch ? kWeaponSwitch
                       : (envCode_ != 0 && killerId >= 0) ? envCode_
                       : isEnvCollapse ? kWeaponEnvCollapse
                       : isChainProp   ? kWeaponChainProp
                       : isRam         ? kWeaponRam
                       : (killerId < 0) ? kWeaponZone
                                        : static_cast<uint8_t>(weapon);
    NetDmEventPacket ev{};
    ev.kind     = static_cast<uint8_t>(DmNetEventKind::CarExploded);
    ev.actorId  = (killerId >= 0) ? static_cast<uint8_t>(killerId) : 255;
    ev.victimId = static_cast<uint8_t>(victim.id);
    ev.assistId = (assistId >= 0) ? static_cast<uint8_t>(assistId) : 255;
    ev.weaponId = code;
    ev.flags    = static_cast<uint8_t>((isBounty ? 1 : 0) | (revenge ? 2 : 0) | (isSuicide ? 4 : 0));
    ev.points   = static_cast<int16_t>(pts);
    ev.targetId = std::min(multi, 255);
    if (victim.secondaryWeapon != DmWeaponKind::None && victim.secondaryAmmo > 0) // Weapon and rounds left
        ev.targetId |= (static_cast<int>(victim.secondaryWeapon) << 8) | (std::clamp(victim.secondaryAmmo, 1, 255) << 16);
    ev.px = victim.pos.x; ev.py = victim.pos.y; ev.pz = victim.pos.z;
    PresentCarExplosion(ev);
    if (isMultiplayer_) outgoingEvents_.push_back(ev);

    if (overtimeActive_) ResolveOvertimeKill(killerId, victim.id);
    UpdateStandingsAndMostWanted();
    if (!matchOver_ && !overtimeActive_ && format_ != DmWinFormat::TimeOnly && killerId >= 0 && !isSuicide &&
        cars_[static_cast<size_t>(killerId)].kills >= killLimit_) {
        FinishMatch();
    }
}

// Everything the player sees and hears when a car blows up (shared by the host, the clients and solo)
void DeathmatchWorld::PresentCarExplosion(const NetDmEventPacket& ev) {
    if (ev.victimId >= cars_.size()) return;
    DmCar& victim = cars_[ev.victimId];
    const int killerId = (ev.actorId < cars_.size()) ? static_cast<int>(ev.actorId) : -1;
    const bool bounty = (ev.flags & 1) != 0, revenge = (ev.flags & 2) != 0, suicide = (ev.flags & 4) != 0;

    if (isMultiplayer_ && killerId >= 0 && !suicide) kills_.push_back({ killerId, victim.id });
    victim.alive      = false;
    victim.hp         = 0.0f;
    victim.wreckTimer = 0.0f;
    victim.mostWanted = false;
    victim.nitroRamTimer  = 0.0f;
    victim.empTimer       = 0.0f;
    victim.mortarLeft     = 0;
    victim.potatoTimer = victim.ghostTimer = 0.0f;
    victim.missileWarning = false;
    victim.vel.y      = 9.0f; // Launch the wreck
    victim.airborne   = true;
    victim.dmgHistory.fill(DmDamageRecord{});

    const Vector3 at{ ev.px, ev.py, ev.pz };
    wreckOrbs_.push_back({ { at.x, victim.groundY + 0.9f, at.z }, kDM.wreckOrbLife, true });
    if (const int left = (ev.targetId >> 8) & 0xFF; left != 0 && left < kDmWeaponKindCount) { // Its weapon is left on the road
        wreckOrbs_.push_back({ { at.x, victim.groundY + 0.9f, at.z }, kDM.wreckOrbLife, true, static_cast<DmWeaponKind>(left), std::max(1, (ev.targetId >> 16) & 0xFF) });
    }
    victim.secondaryAmmo = 0;
    AddExplosionFx(at, 14.0f, Color{ 255, 118, 32, 255 }, 0);
    if (killerId >= 0 && !suicide) {
        AddKillFx(LookKillFx(cars_[static_cast<size_t>(killerId)].look), at);
        cars_[static_cast<size_t>(killerId)].sinceKill = 0.0f;
    }
    ThrowCarBits(victim, at);
    AddShakeFrom(at, 0.95f);
    audioEvents_.explosion.Add(at);

    const std::string label = WeaponCodeLabel(ev.weaponId);
    DmKillfeedEntry kf{ (killerId >= 0) ? cars_[static_cast<size_t>(killerId)].driverName : std::string("LA VILLE"),
                        victim.driverName, label, bounty,
                        ev.weaponId == kWeaponEnvCollapse || ev.weaponId == kWeaponChainProp, 6.0f };
    killfeed_.insert(killfeed_.begin(), kf);
    if (killfeed_.size() > 4) killfeed_.pop_back();

    ReleasePeds(victim.id, 0, { 0.0f, 9.0f, 0.0f }); // The skewer is lost
    victim.slamBy = -1;
    victim.nitroOn = false;
    if (killerId >= 0 && !IsAuthority()) cars_[static_cast<size_t>(killerId)].nitro = std::min(1.0f, cars_[static_cast<size_t>(killerId)].nitro + kDM.nitroKill);

    if (killerId == localPlayerIdx_ && !suicide && !attractMode_) {
        if (ev.weaponId < localKills_.size()) ++localKills_[ev.weaponId];
        const int multi = ev.targetId & 0xFF;
        audioEvents_.killConfirm = true;
        postFx_.hitstopTimer     = kDM.hitstopKillSec;
        const std::string pts = "+" + std::to_string(static_cast<int>(ev.points)) + " PTS";
        if (bounty)                                  PushAnnouncer("PRIME EMPOCHEE !",       pts, Color{ 255, 208, 42, 255 });
        else if (multi >= 4)                         PushAnnouncer("CARNAGE !",              pts, Color{ 255, 42, 62, 255 });
        else if (multi == 3)                         PushAnnouncer("TRIPLE KILL !",          pts, Color{ 255, 58, 168, 255 });
        else if (multi == 2)                         PushAnnouncer("DOUBLE KILL !",          pts, Color{ 255, 138, 32, 255 });
        else if (ev.weaponId == kWeaponEnvCollapse)  PushAnnouncer("DEMOLITION !",           pts, Color{ 255, 186, 42, 255 });
        else if (ev.weaponId == kWeaponChainProp)    PushAnnouncer("REACTION EN CHAINE !",   pts, Color{ 255, 108, 36, 255 });
        else if (ev.weaponId == kWeaponBall)         PushAnnouncer("BOULE DE DEMOLITION !", pts, Color{ 255, 186, 42, 255 });
        else if (ev.weaponId == kWeaponTanker)       PushAnnouncer("CITERNE FOLLE !",       pts, Color{ 255, 108, 36, 255 });
        else if (ev.weaponId == kWeaponSwitch)       PushAnnouncer("SWITCH MORTEL !",       pts, DmWeaponTint(DmWeaponKind::Switch));
        else if (ev.weaponId == kWeaponSlam)         PushAnnouncer("PLAQUAGE MORTEL !",     pts, Color{ 255, 120, 60, 255 });
        else if (ev.weaponId == kWeaponRam)          PushAnnouncer("BELIER MORTEL !",        pts, Color{ 56, 232, 255, 255 });
        else if (revenge)                            PushAnnouncer("VENGEANCE !",            pts, Color{ 196, 86, 255, 255 });
        else                                         PushAnnouncer("ELIMINATION", pts + "  " + victim.driverName, Color{ 235, 242, 255, 255 }, 1.6f);
    } else if (ev.assistId == localPlayerIdx_ && !attractMode_) {
        PushAnnouncer("ASSISTANCE", "+40 PTS", Color{ 150, 210, 255, 255 }, 1.4f);
    }

    if (victim.isPlayer) {
        audioEvents_.playerDied = true;
        killcamTimer_    = kDM.killcamDuration;
        killcamKillerId_ = suicide ? -1 : killerId;
        killcamWeapon_   = label;
    }
}

void DeathmatchWorld::ApplySplashDamage(Vector3 center, float radius, float carDmg, float bldgDmg,
                                        int ownerId, DmWeaponKind weapon, CityArena& arena,
                                        bool isChainProp, int ignoreCarId, int ignoreBuildingIdx) {
    if (bldgDmg > 0.0f && arena.RelativeY(center) > -1.0f) { // Tunnel blasts spare the surface
        auto& bldgs = arena.GetBuildings();
        for (size_t i = 0; i < bldgs.size(); ++i) {
            auto& b = bldgs[i];
            if (b.state != CityBuildingState::Intact || static_cast<int>(i) == ignoreBuildingIdx) continue;
            if (center.y > b.center.y + b.height + radius) continue;
            const float d = b.DistanceTo(center.x, center.z);
            if (d > radius) continue;
            HitFacade(arena, static_cast<int>(i), { center.x, center.y + 1.5f, center.z }, 0.20f * radius, 2);
            // Over, away from the blast; away from the shooter for its rounds, so that the fall can be aimed
            Vector3 from = center;
            if (!isChainProp && (weapon == DmWeaponKind::Rockets || weapon == DmWeaponKind::HomingMissiles || weapon == DmWeaponKind::SuperOrbital) &&
                ownerId >= 0 && ownerId < static_cast<int>(cars_.size())) from = cars_[static_cast<size_t>(ownerId)].pos;
            const Vector3 to = SafeDir({ b.center.x - from.x, 0.0f, b.center.z - from.z }, { 0, 0, 1 });
            DamageBuilding(arena, static_cast<int>(i), bldgDmg * (1.0f - 0.35f * (d / radius)), ownerId, { to.x, to.z });
        }
    }
    if (!IsAuthority()) return;

    // Chain reaction on nearby explosive props
    for (auto& ep : arena.GetExplosiveProps()) {
        if (ep.state != ExplosivePropState::Intact) continue;
        if (Vector3Distance(center, ep.pos) <= radius + ep.radius) {
            ep.hp          = 0.0f;
            ep.state       = ExplosivePropState::Fused;
            ep.fuseTimer   = kDM.propChainDelay;
            ep.initiatorId = ownerId;
        }
    }

    if (carDmg > 0.0f) for (auto& c : cars_) {
        if (!c.alive || c.id == ignoreCarId) continue;
        if (weapon == DmWeaponKind::NitroRam && c.id == ownerId) continue; // The ram never hurts its user
        float d = Vector3Distance(center, c.pos);
        if (d > radius) continue;
        // No splash through a floor or a tunnel ceiling
        if (std::fabs(center.y - c.pos.y) > 4.5f) continue;
        float fall = 1.0f - 0.55f * (d / std::max(0.1f, radius));
        Vector3 push = SafeDir({ c.pos.x - center.x, 0.0f, c.pos.z - center.z }, { 0, 0, 1 });
        if (c.invulnTimer <= 0.0f && c.nitroRamTimer <= 0.0f) ApplyImpulse(c, Vector3Scale(push, 10.0f * fall));
        ApplyDamageToCar(c, carDmg * fall, ownerId, weapon, arena, push, false, isChainProp, weapon == DmWeaponKind::NitroRam);
    }

    for (auto& u : traffic_) {
        if (u.alive && Vector3Distance(center, u.pos) <= radius) DamageTraffic(u, u.isTanker ? 0.6f * bldgDmg : (u.convoy == 2 ? 1.1f * bldgDmg : u.maxHp), ownerId, arena);
    }
    for (size_t i = 0; i < balls_.size(); ++i) {
        const DmWreckingBall& b = balls_[i];
        if (b.state == DmWreckingBall::State::Hanging && Vector3Distance(center, b.pos) <= radius) DamageBall(static_cast<int>(i), b.hp, ownerId, arena);
    }
    for (auto& p : peds_) {
        const Vector3 d = Vector3Subtract(p.pos, center);
        if (p.state <= PedState::Panic && Vector3Length(d) < radius * 0.8f) {
            const Vector3 n = SafeDir({ d.x, 0.0f, d.z }, { 0, 0, 1 });
            ThrowPed(p, { n.x * 13.0f, 11.0f, n.z * 13.0f });
        }
    }
}

void DeathmatchWorld::DestroyTrafficUnit(DmTrafficUnit& u, int byCarId) {
    if (!u.alive) return;
    u.alive        = false;
    u.hp           = 0.0f;
    u.respawnTimer = kDM.trafficRespawnSec;
    AddExplosionFx(u.pos, 6.5f, Color{ 255, 200, 48, 255 }, 6);
    EmitSparks({ u.pos.x, u.pos.y + 0.8f, u.pos.z }, 14, Color{ 255, 220, 120, 255 });
    AddShakeFrom(u.pos, 0.35f);
    audioEvents_.explosion.Add(u.pos);
    if (!IsAuthority() || byCarId < 0 || byCarId >= static_cast<int>(cars_.size())) return;
    DmCar& c = cars_[static_cast<size_t>(byCarId)];
    c.score += static_cast<int>(std::lround(static_cast<float>(kDM.trafficKillPts) * c.GetPointsMult()));
    ++c.trafficKills;
    if (c.alive) c.hp = std::min(c.maxHp, c.hp + kDM.trafficKillHeal);
    c.gatlingHeat = std::max(0.0f, c.gatlingHeat - kDM.trafficKillCoolPct);
    if (c.isPlayer && !attractMode_ && announcerTimer_ <= 0.0f) {
        PushAnnouncer(u.isDrone ? "DRONE ABATTU" : "TRAFIC PULVERISE", "+15 PTS  +10 HP", Color{ 120, 236, 190, 255 }, 1.1f);
    }
}

void DeathmatchWorld::ExplodeProp(CityArena& arena, int propIdx) {
    auto& ep = arena.GetExplosiveProps()[static_cast<size_t>(propIdx)];
    ep.state = ExplosivePropState::Exploded;
    audioEvents_.chainExplosion.Add(ep.pos);
    AddExplosionFx(ep.pos, kDM.propBlastRadius, Color{ 255, 148, 32, 255 }, 14);
    AddShakeFrom(ep.pos, 0.85f);
    if (!IsAuthority()) return;
    if (isMultiplayer_) {
        NetDmEventPacket ev{};
        ev.kind     = static_cast<uint8_t>(DmNetEventKind::PropExploded);
        ev.actorId  = (ep.initiatorId >= 0) ? static_cast<uint8_t>(ep.initiatorId) : 255;
        ev.targetId = propIdx;
        ev.px = ep.pos.x; ev.py = ep.pos.y; ev.pz = ep.pos.z;
        outgoingEvents_.push_back(ev);
    }
    ApplySplashDamage(ep.pos, kDM.propBlastRadius, kDM.propBlastCarDmg, kDM.propBlastBldgDmg,
                      ep.initiatorId, DmWeaponKind::Rockets, arena, true, -1);
}

// Timers, heat, salvo and wreck physics: runs for every car, whoever drives it
void DeathmatchWorld::TickCombatTimers(DmCar& car, CityArena& arena, bool firing, float dt) {
    if (!car.alive) {
        car.wreckTimer += dt;
        car.vel.y -= 22.0f * dt;
        car.pos = Vector3Add(car.pos, Vector3Scale(car.vel, dt));
        car.pitch += car.airborne ? 2.2f * dt : 0.0f;
        CityArenaSample s = arena.SampleGroundAndWalls(car.pos, 1.8f, car.groundY);
        car.pos = Vector3Add(car.pos, s.wallPush);
        car.groundY = s.groundY;
        if (car.pos.y <= s.groundY) {
            car.pos.y = s.groundY;
            car.vel   = { car.vel.x * 0.90f, 0.0f, car.vel.z * 0.90f };
            car.airborne = false;
            car.pitch *= 0.85f;
        }
        if (car.wreckTimer < 5.0f && particles_.size() < 800 && DmRng01(rngState_) < dt * 26.0f) {
            // Burning wreck: flames licking the shell, column of black smoke above
            const bool flame = (DmRng(rngState_) & 1u) != 0u;
            const Vector3 at{ car.pos.x + DmRngRange(rngState_, -0.9f, 0.9f), car.pos.y + DmRngRange(rngState_, 0.6f, 1.3f), car.pos.z + DmRngRange(rngState_, -1.3f, 1.3f) };
            if (flame) AddParticle(ParticleKind::Fire, at, { DmRngRange(rngState_, -0.5f, 0.5f), DmRngRange(rngState_, 1.8f, 3.4f), DmRngRange(rngState_, -0.5f, 0.5f) },
                                   Color{ 255, 142, 44, 255 }, DmRngRange(rngState_, 0.6f, 1.1f), DmRngRange(rngState_, 0.45f, 0.8f), 0.3f);
            else       AddParticle(ParticleKind::Smoke, { at.x, at.y + 0.9f, at.z }, { DmRngRange(rngState_, -0.7f, 0.7f), DmRngRange(rngState_, 3.4f, 5.4f), DmRngRange(rngState_, -0.7f, 0.7f) },
                                   Color{ 30, 30, 34, 200 }, DmRngRange(rngState_, 0.6f, 1.0f), DmRngRange(rngState_, 1.4f, 2.3f), 2.4f);
        }
        if (IsAuthority() && !overtimeActive_ && car.respawnTimer > 0.0f) {
            car.respawnTimer -= dt;
            if (car.respawnTimer <= 0.0f) PlaceCarAtBestRespawn(car, arena);
        }
        return;
    }

    car.gatlingCooldown = std::max(firing ? -dt : 0.0f, car.gatlingCooldown - dt); // Keeps the exact 14 Hz cadence
    car.secondaryCd     = std::max(0.0f, car.secondaryCd - dt);
    car.flaresCooldown  = std::max(0.0f, car.flaresCooldown - dt);
    car.resetCooldown   = std::max(0.0f, car.resetCooldown - dt);
    car.hitCooldown     = std::max(0.0f, car.hitCooldown - dt);
    if ((car.swapTimer = std::max(0.0f, car.swapTimer - dt)) <= 0.0f) car.swapBy = -1;
    if ((car.slamTimer = std::max(0.0f, car.slamTimer - dt)) <= 0.0f) car.slamBy = -1;
    car.slamRest        = std::max(0.0f, car.slamRest - dt);
    car.invulnTimer     = std::max(0.0f, car.invulnTimer - dt);
    car.empTimer        = std::max(0.0f, car.empTimer - dt);
    car.nitroRamTimer   = std::max(0.0f, car.nitroRamTimer - dt);
    car.abilityCd       = std::max(0.0f, car.abilityCd - dt);
    car.flipTimer       = std::max(0.0f, car.flipTimer - dt);
    car.ccImmune        = std::max(0.0f, car.ccImmune - dt);
    car.bulldozeTimer   = std::max(0.0f, car.bulldozeTimer - dt);
    car.netFireBudget   = std::min(6.0f, car.netFireBudget + kDM.gatlingRateHz * 1.1f * dt);
    car.sinceShot      += dt;
    car.sinceKill      += dt;
    car.warnTime        = car.missileWarning ? car.warnTime + dt : 0.0f;
    car.missileEta      = car.missileWarning ? car.missileEta + dt : 99.0f;
    car.missileWarning  = false; // Raised again by the projectile update when still chased

    if (car.overheatTimer > 0.0f) {
        car.overheatTimer = std::max(0.0f, car.overheatTimer - dt);
        car.gatlingHeat   = 100.0f * (car.overheatTimer / kDM.gatlingOverheatLock);
    } else if (car.sinceShot > 0.12f) {
        car.gatlingHeat = std::max(0.0f, car.gatlingHeat - kDM.gatlingCoolPerSec * kDM.archetypes[static_cast<int>(car.archetype)].gatlingCool * dt);
    }

    UpdateLauncher(car, arena, dt);

    UpdateMortar(car, dt);

    for (auto& rec : car.dmgHistory) {
        if (rec.attackerId < 0) continue;
        rec.lastHitAge += dt;
        if (rec.lastHitAge > kDM.assistWindowSec) rec = DmDamageRecord{};
    }

    // Damage smoke below 40 % HP (or black smoke from a broken engine), flames below 20 %
    const float hpf = car.GetHpFrac();
    const bool engineSmoke = functionalDmg_ && car.visDmgEngine > kDM.funcEngineThresh;
    if (hpf < 0.40f || engineSmoke) {
        car.smokeAccum += dt * (hpf < 0.20f ? 18.0f : 8.0f);
        const Vector3 fwd = car.GetForward();
        while (car.smokeAccum >= 1.0f) {
            car.smokeAccum -= 1.0f;
            if (particles_.size() >= 850) continue;
            const bool flame = (hpf < 0.20f && (DmRng(rngState_) & 1u) == 0u);
            Particle pt{};
            pt.pos     = { car.pos.x + fwd.x * 1.6f, car.pos.y + 1.0f, car.pos.z + fwd.z * 1.6f };
            pt.vel     = { car.vel.x * 0.25f + DmRngRange(rngState_, -1.2f, 1.2f), DmRngRange(rngState_, 2.5f, 5.0f),
                           car.vel.z * 0.25f + DmRngRange(rngState_, -1.2f, 1.2f) };
            pt.color   = flame ? Color{ 255, 118, 28, 240 } : (engineSmoke ? Color{ 34, 34, 40, 200 } : Color{ 96, 100, 112, 170 });
            pt.kind    = flame ? ParticleKind::Fire : ParticleKind::Smoke;
            pt.grow    = flame ? 0.4f : 2.2f;
            pt.size    = flame ? 0.62f : 0.42f;
            pt.maxLife = flame ? 0.40f : 1.10f;
            pt.life    = pt.maxLife;
            particles_.push_back(pt);
        }
    }
}

void DeathmatchWorld::UpdateCarPhysics(DmCar& car, const ControlInput& input, CityArena& arena, float dt) {
    ControlInput in = input;
    if (car.flipTimer > 0.0f) { in = ControlInput{}; in.firePrimary = input.firePrimary; } // On the roof: wheels in the air, only the cannon answers
    TickCombatTimers(car, arena, in.firePrimary, dt);
    if (!car.alive) return;

    // Anti-stuck reset (R): back on the closest road node
    if (in.resetCar && car.resetCooldown <= 0.0f) {
        car.resetCooldown = kDM.resetCooldown;
        int n = arena.NearestNavNode(car.pos);
        if (n >= 0) {
            const auto& node = arena.GetNavNodes()[static_cast<size_t>(n)];
            float yaw = car.yaw;
            if (!node.neighbors.empty()) {
                const Vector3 to = arena.GetNavNodes()[static_cast<size_t>(node.neighbors[0])].pos;
                yaw = std::atan2(to.x - node.pos.x, to.z - node.pos.z);
            }
            ResetCarAt(car, node.pos, yaw);
        }
        return;
    }

    const auto& spec = kDM.archetypes[static_cast<int>(car.archetype)];
    const bool ram = (car.nitroRamTimer > 0.0f);
    UpdateNitro(car, in.nitro && !ram, dt);

    // Functional damage, EMP and Nitro Ram modifiers
    float vmax = spec.topSpeed;
    float grip = spec.lateralGrip;
    if (functionalDmg_) {
        if (car.visDmgEngine > kDM.funcEngineThresh) vmax *= (1.0f - kDM.funcEngineVmaxLoss);
        if (car.visDmgRear   > kDM.funcRearThresh)   grip *= (1.0f - kDM.funcRearGripLoss);
    }
    if (ram)                 vmax *= kDM.nitroRamSpeedMult;
    else if (car.nitroOn)    vmax *= kDM.nitroSpeedMult;
    if (car.empTimer > 0.0f) vmax *= kDM.empSpeedCapFrac;

    const float steerIn = std::clamp(in.steer, -1.0f, 1.0f) * ((car.empTimer > 0.0f) ? 0.55f : 1.0f);
    car.steer      = steerIn;
    car.steerAngle = steerIn * 0.52f;

    // Longitudinal: throttle, brake then reverse, coasting
    const float throttle = (ram || car.nitroOn) ? 1.0f : in.throttle;
    if (throttle > 0.05f && in.brake < 0.5f) {
        const float acc = (car.forwardSpeed < 0.0f) ? spec.brakeDecel : spec.accel * (ram ? 1.55f : (car.nitroOn ? kDM.nitroAccelMult : 1.0f)) *
                          (1.0f - 0.45f * std::clamp(car.forwardSpeed / vmax, 0.0f, 1.0f));
        car.forwardSpeed += acc * throttle * dt;
    } else if (in.brake > 0.05f) {
        if (car.forwardSpeed > 0.5f) car.forwardSpeed = std::max(0.0f, car.forwardSpeed - spec.brakeDecel * in.brake * dt);
        else                         car.forwardSpeed -= 24.0f * in.brake * dt;
    } else {
        car.forwardSpeed -= car.forwardSpeed * 0.55f * dt;
    }
    if (in.handbrake) car.forwardSpeed *= (1.0f - 0.55f * dt);
    // A lowered cap (EMP, end of the ram) slows the car down firmly instead of teleporting its speed
    if (car.forwardSpeed > vmax) car.forwardSpeed = std::max(vmax, car.forwardSpeed - 90.0f * dt);
    car.forwardSpeed = std::max(-24.0f, car.forwardSpeed);

    // Steering (right = negative yaw, like the racing physics) & arcade drift
    const float absV     = std::fabs(car.forwardSpeed);
    const float lowSpeed = std::clamp(absV / 12.0f, 0.0f, 1.0f);
    const float highDamp = 1.0f - 0.38f * std::clamp(absV / spec.topSpeed, 0.0f, 1.0f);
    const float dirSign  = (car.forwardSpeed >= -0.2f) ? 1.0f : -1.0f;
    const float airCtl   = car.airborne ? 0.35f : 1.0f;
    const float pivot    = (car.wallTimer > 0.0f && throttle > 0.05f) ? std::max(lowSpeed, 0.45f) : lowSpeed; // The nose can always slide off a wall
    const float yawRate  = steerIn * spec.turnRate * (in.handbrake ? 1.40f : 1.0f) * pivot * highDamp * dirSign * airCtl;
    car.yaw = WrapAngle(car.yaw - yawRate * dt);

    // The body slides towards the outside of the turn; the handbrake releases the rear axle
    const float slide = in.handbrake ? 0.34f : 0.07f;
    const float latTarget = -steerIn * absV * slide * dirSign;
    car.lateralSpeed += (latTarget - car.lateralSpeed) * std::min(1.0f, (in.handbrake ? spec.driftGrip : grip) * dt);
    car.driftAmount = std::clamp((std::fabs(car.lateralSpeed) - 3.0f) / 12.0f, 0.0f, 1.0f);

    const Vector3 fwd = car.GetForward(), rgt = car.GetRight();
    const float decay = std::exp(-3.2f * dt);
    car.impulse.x *= decay; car.impulse.z *= decay;
    car.vel.x = fwd.x * car.forwardSpeed + rgt.x * car.lateralSpeed + car.impulse.x;
    car.vel.z = fwd.z * car.forwardSpeed + rgt.z * car.lateralSpeed + car.impulse.z;
    car.wheelSpin = std::fmod(car.wheelSpin + (car.forwardSpeed / 0.44f) * dt, 2.0f * PI);

    // Horizontal move, then surface tracking on the 3-level city
    const float prevY = car.pos.y;
    car.pos.x += car.vel.x * dt;
    car.pos.z += car.vel.z * dt;
    const float hStep = std::hypot(car.vel.x, car.vel.z) * dt;
    Bulldoze(car, arena);
    const float through = car.bulldozeTimer > 0.0f ? kDM.buildingTallThreshH : 0.0f;
    CityArenaSample s = arena.SampleGroundAndWalls(car.pos, kDM.carRadius, prevY, through);

    // A wall gives back at most the distance just travelled plus a small slide: a car caught between two solids is never thrown out
    const float pushLen = std::hypot(s.wallPush.x, s.wallPush.z), pushMax = hStep + kDM.wallSlideOut * dt;
    if (s.hitWall && pushLen > pushMax) s.wallPush = Vector3Scale(s.wallPush, pushMax / pushLen);
    car.wallTimer = s.hitWall ? 0.25f : std::max(0.0f, car.wallTimer - dt);

    if (s.hitWall) {
        car.pos = Vector3Add(car.pos, s.wallPush);
        const Vector3 n = SafeDir(s.wallPush, { -fwd.x, 0.0f, -fwd.z });
        const float into = -(car.vel.x * n.x + car.vel.z * n.z);
        if (into > 0.0f) {
            const float impactSpeed = std::hypot(car.vel.x, car.vel.z);
            // Soft bounce along the wall normal, tangential speed is kept
            const float keep = (into > 12.0f) ? 0.90f : (1.0f - 0.8f * dt);
            const float bounce = (into > 4.0f) ? 1.18f : 1.0f; // A light touch slides along the wall instead of sticking to it
            Vector3 v{ car.vel.x + n.x * into * bounce, 0.0f, car.vel.z + n.z * into * bounce };
            car.forwardSpeed = (v.x * fwd.x + v.z * fwd.z) * keep;
            car.lateralSpeed = (v.x * rgt.x + v.z * rgt.z) * keep;
            car.impulse = { 0, 0, 0 };
            car.vel.x = v.x; car.vel.z = v.z;
            // Glancing hits steer the nose back along the wall
            const float side = fwd.x * n.x + fwd.z * n.z;
            if (side < 0.0f && side > -0.75f) {
                Vector3 tan{ fwd.x - n.x * side, 0.0f, fwd.z - n.z * side };
                car.yaw = WrapAngle(car.yaw + WrapAngle(std::atan2(tan.x, tan.z) - car.yaw) * std::min(1.0f, 7.0f * dt));
                if (car.forwardSpeed > 0.0f) {
                    car.forwardSpeed = std::max(car.forwardSpeed, std::hypot(v.x, v.z) * keep);
                    car.lateralSpeed = 0.0f; // Already counted in the speed along the wall
                }
            }
            // A wall never gives more speed than the car had: repeated bounces used to add up until the car was shot away
            const float after = std::hypot(car.forwardSpeed, car.lateralSpeed);
            if (after > impactSpeed) {
                car.forwardSpeed *= impactSpeed / after;
                car.lateralSpeed *= impactSpeed / after;
            }
            if (into > 12.0f) {
                EmitSparks({ car.pos.x - n.x * 1.9f, car.pos.y + 0.7f, car.pos.z - n.z * 1.9f }, 8, Color{ 255, 206, 96, 255 });
                if (car.isPlayer) AddShakeFrom(car.pos, std::clamp(into / 80.0f, 0.1f, 0.5f));
            }
            if (!ram && car.hitCooldown <= 0.0f && s.hitBuildingIdx >= 0 && into > kDM.facadeCarMinSpeed) { // At full speed the wall suffers too
                HitFacade(arena, s.hitBuildingIdx, { car.pos.x - n.x * 2.2f, car.pos.y + 0.9f, car.pos.z - n.z * 2.2f }, 1.3f, 4);
                DamageBuilding(arena, s.hitBuildingIdx, (into - kDM.facadeCarMinSpeed) * kDM.facadeCarDmg + 10.0f, car.id);
            }
            if (!ram && car.slamBy >= 0 && into > kDM.slamMinSpeed) SlamIntoWall(car, into, n, arena);
            if (car.alive && car.hitCooldown <= 0.0f) {
                if (ram && s.hitBuildingIdx >= 0 && into > 6.0f) {
                    car.hitCooldown = 0.5f; // The ram damages the building and never its user
                    HitFacade(arena, s.hitBuildingIdx, { car.pos.x - n.x * 2.2f, car.pos.y + 1.0f, car.pos.z - n.z * 2.2f }, 2.0f, 6);
                    DamageBuilding(arena, s.hitBuildingIdx, kDM.nitroRamBldgDmg, car.id);
                } else if (car.hookedBy >= 0 && into > kDM.hookWallMinSpeed) { // Swung by the harpoon
                    car.hitCooldown = 0.45f;
                    ApplyDamageToCar(car, 8.0f + (into - kDM.hookWallMinSpeed) * kDM.hookWallDmg, car.hookedBy, DmWeaponKind::None, arena, n, false, false, true);
                } else if (!ram && into > kDM.wallDmgMinSpeed) {
                    car.hitCooldown = 0.45f;
                    // Walls wear a car out but never finish it off
                    ApplyDamageToCar(car, std::min(car.hp - 1.0f, (into - kDM.wallDmgMinSpeed + 2.0f) * kDM.wallDmgScale), -1, DmWeaponKind::None, arena, n);
                }
            }
        }
        if (!car.alive) return;
        s = arena.SampleGroundAndWalls(car.pos, kDM.carRadius, prevY, through);
    }

    // Not moving after a few seconds of throttle: back on the closest road, no key needed
    const bool pinned = (throttle > 0.4f || in.brake > 0.4f) && !car.isRemoteHuman &&
                        std::hypot(car.pos.x - car.pinPos.x, car.pos.z - car.pinPos.z) < 1.5f;
    if (!pinned) { car.pinTimer = 0.0f; car.pinPos = car.pos; }
    else if ((car.pinTimer += dt) > (car.wallTimer > 0.0f ? kDM.pinnedResetSec : kDM.stuckResetSec)) {
        car.pinTimer = 0.0f;
        ControlInput back{};
        back.resetCar     = true;
        car.resetCooldown = 0.0f;
        UpdateCarPhysics(car, back, arena, dt);
        return;
    }

    if (!car.airborne) {
        const float drop = prevY - s.groundY;
        if (drop <= 0.25f * hStep + 0.03f) {
            // Glued to the road; remember the climb rate so that a broken ramp launches the car
            const float climb = (dt > 0.0f && -drop < 0.3f) ? -drop / dt : 1.5f;
            car.verticalVel = std::clamp(climb, -14.0f, 16.0f);
            car.pos.y = s.groundY;
        } else {
            car.airborne = true;
            car.verticalVel = std::max(0.0f, car.verticalVel);
        }
    }
    if (car.airborne) {
        car.verticalVel -= 26.0f * dt;
        car.pos.y = prevY + car.verticalVel * dt;
        if (car.pos.y <= s.groundY) {
            car.pos.y = s.groundY;
            car.airborne = false;
            if (car.verticalVel < -8.0f) {
                EmitSparks({ car.pos.x, car.pos.y + 0.3f, car.pos.z }, 12, Color{ 255, 210, 120, 255 });
                if (car.isPlayer) AddShakeFrom(car.pos, std::clamp(-car.verticalVel / 40.0f, 0.15f, 0.6f));
            }
            car.verticalVel = 0.0f;
        }
    }
    car.vel.y       = car.airborne ? car.verticalVel : 0.0f;
    car.groundY     = s.groundY;
    car.surfaceUp   = s.groundNormal;
    car.isUnderRoof = s.isUnderRoof;

    // Into the canal: heavy damage, then back on the closest street
    if (s.inWater) {
        const Vector3 splash = car.pos;
        for (int i = 0; i < 40; ++i) {
            const float a = DmRngRange(rngState_, 0.0f, 2.0f * PI), sp = DmRngRange(rngState_, 2.0f, 9.0f);
            AddParticle(ParticleKind::Smoke, { splash.x + std::cos(a), splash.y + 1.0f, splash.z + std::sin(a) }, { std::cos(a) * sp, DmRngRange(rngState_, 5.0f, 14.0f), std::sin(a) * sp },
                        Color{ 214, 236, 244, 190 }, DmRngRange(rngState_, 0.5f, 1.3f), DmRngRange(rngState_, 0.5f, 1.1f), 1.2f);
        }
        if (car.isPlayer) AddShakeFrom(car.pos, 0.6f);
        ApplyDamageToCar(car, kDM.canalDmg, -1, DmWeaponKind::None, arena, { 0, 1, 0 });
        if (!car.alive) return;
        ControlInput back{};
        back.resetCar     = true;
        car.resetCooldown = 0.0f;
        UpdateCarPhysics(car, back, arena, dt);
        return;
    }

    CollideWithProps(car, arena, dt);
    if (!car.alive) return;
    UpdateNearMiss(car, arena, dt);
    UpdateDrift(car, dt);
    if (absV > 4.0f) arena.KnockLightProps(car.pos, 2.4f, car.vel);

    // Body attitude
    const float slopeF = -(s.groundNormal.x * fwd.x + s.groundNormal.z * fwd.z);
    const float targetPitch = car.airborne ? std::clamp(car.verticalVel * 0.012f, -0.18f, 0.18f)
                                           : std::clamp(std::atan2(slopeF, s.groundNormal.y), -0.35f, 0.35f);
    car.pitch += (targetPitch - car.pitch) * std::min(1.0f, 12.0f * dt);
    const float targetRoll = std::clamp(-steerIn * absV * 0.0016f, -0.10f, 0.10f);
    car.roll += (targetRoll - car.roll) * std::min(1.0f, 9.0f * dt);

    // Aim assist & homing missile lock
    car.aimbotTargetId  = FindSemiAimbotTarget(car, arena, kDM.gatlingRange, kDM.gatlingConeCos, car.aimbotTargetPos);
    car.aimbotHasTarget = (car.aimbotTargetId >= 0);
    if (car.secondaryWeapon == DmWeaponKind::HomingMissiles && car.empTimer <= 0.0f) {
        Vector3 lockPos{};
        // Keep the current lock as long as that target stays valid, to avoid flickering between two cars
        int lt = -1;
        if (car.missileLockId >= 0 && IsLockable(car, arena, car.missileLockId)) lt = car.missileLockId;
        else if (playerView_.valid && car.id == localPlayerIdx_) {
            // Player: whatever is visible on the screen can be locked, the closest to the crosshair first
            float best = -1.0f;
            for (const auto& t : cars_) {
                const float dot = Vector3DotProduct(SafeDir(Vector3Subtract(t.pos, playerView_.eye), { 0, 1, 0 }), playerView_.fwd);
                if (dot > best && IsLockable(car, arena, t.id)) { best = dot; lt = t.id; }
            }
        }
        else lt = FindSemiAimbotTarget(car, arena, kDM.missileLockRange, kDM.missileLockConeCos, lockPos);
        if (lt >= 0 && lt == car.missileLockId) {
            car.missileLockProg = std::min(1.0f, car.missileLockProg + dt / (IsBot(car) ? Skill().lockTime : kDM.missileLockTime));
            car.lockTickTimer -= dt;
            if (car.isPlayer && car.lockTickTimer <= 0.0f) {
                audioEvents_.lockOnTick = true;
                car.lockTickTimer = (car.missileLockProg >= 0.99f) ? 0.14f : 0.28f;
            }
        } else {
            car.missileLockId   = lt;
            car.missileLockProg = 0.0f;
        }
    } else {
        car.missileLockId   = -1;
        car.missileLockProg = 0.0f;
    }
    if (car.sinceShot > 0.4f && !car.aimbotHasTarget) car.turretYaw *= std::max(0.0f, 1.0f - 6.0f * dt);
    else if (car.aimbotHasTarget) {
        float want = WrapAngle(car.yaw - std::atan2(car.aimbotTargetPos.x - car.pos.x, car.aimbotTargetPos.z - car.pos.z));
        car.turretYaw += WrapAngle(want - car.turretYaw) * std::min(1.0f, 14.0f * dt);
    }

    if (in.firePrimary)   FireGatling(car, arena);
    if (in.fireSecondary) FireSecondary(car, arena);
    if (in.useFlares) DeployFlares(car);
    if (in.horn)      Honk(car);
}

void DeathmatchWorld::SetPlayerView(Vector3 eye, Vector3 target, float fovyDeg, float aspect) {
    viewEye_ = eye;
    playerView_.valid = true;
    playerView_.eye   = eye;
    playerView_.fwd   = SafeDir(Vector3Subtract(target, eye), { 0, 0, 1 });
    playerView_.tanV  = std::tan(fovyDeg * 0.5f * DEG2RAD);
    playerView_.tanH  = playerView_.tanV * aspect;
}

bool DeathmatchWorld::IsLockable(const DmCar& shooter, const CityArena& arena, int targetId) const {
    if (targetId < 0 || targetId >= static_cast<int>(cars_.size())) return false;
    const DmCar& t = cars_[static_cast<size_t>(targetId)];
    if (!t.alive || t.id == shooter.id || t.ghostTimer > 0.0f) return false;
    const Vector3 eye{ shooter.pos.x, shooter.pos.y + 1.4f, shooter.pos.z }, tp{ t.pos.x, t.pos.y + 1.0f, t.pos.z };
    const Vector3 to = Vector3Subtract(tp, eye), fwd = shooter.GetForward();
    if (Vector3Length(to) > kDM.missileLockRange) return false;
    if (playerView_.valid && shooter.id == localPlayerIdx_) {
        const Vector3 v = Vector3Subtract(tp, playerView_.eye), right = SafeDir(Vector3CrossProduct(playerView_.fwd, { 0, 1, 0 }), { 1, 0, 0 });
        const float   z = Vector3DotProduct(v, playerView_.fwd);
        if (z < 1.0f || std::fabs(Vector3DotProduct(v, right)) > z * playerView_.tanH ||
            std::fabs(Vector3DotProduct(v, Vector3CrossProduct(right, playerView_.fwd))) > z * playerView_.tanV) return false;
    } else if ((to.x * fwd.x + to.z * fwd.z) / std::max(0.01f, std::hypot(to.x, to.z)) < kDM.missileLockConeCos) return false;
    float hd = 0.0f; int hb = -1;
    return !arena.RaycastLOS(eye, tp, hd, hb);
}

// Fuel tankers, pumps and transformers are solid; a violent crash sets them off
void DeathmatchWorld::CollideWithProps(DmCar& car, CityArena& arena, float dt) {
    const auto& props = arena.GetExplosiveProps();
    for (size_t i = 0; i < props.size(); ++i) {
        const auto& ep = props[i];
        if (ep.state == ExplosivePropState::Exploded || std::fabs(ep.pos.y - car.pos.y) > 3.0f) continue;
        const float dx = car.pos.x - ep.pos.x, dz = car.pos.z - ep.pos.z;
        const float d = std::hypot(dx, dz), rMin = ep.radius * 0.8f + 1.6f;
        if (d >= rMin || d < 0.001f) continue;
        const Vector3 n{ dx / d, 0.0f, dz / d };
        const float into = -(car.vel.x * n.x + car.vel.z * n.z);
        const float push = std::min(rMin - d, std::hypot(car.vel.x, car.vel.z) * dt + kDM.wallSlideOut * dt);
        car.pos.x += n.x * push;
        car.pos.z += n.z * push;
        car.wallTimer = 0.25f;
        if (into <= 0.0f) continue;
        if (IsAuthority() && into > kDM.propCrashSpeed) arena.DamageExplosiveProp(static_cast<int>(i), kDM.propHp, car.id);
        if (car.nitroRamTimer <= 0.0f) car.forwardSpeed *= 0.55f;
    }
}

void DeathmatchWorld::MarkSlam(DmCar& vic, const DmCar& by) {
    if (vic.slamRest > 0.0f || vic.invulnTimer > 0.0f || vic.nitroRamTimer > 0.0f) return;
    vic.slamBy    = by.id;
    vic.slamTimer = kDM.slamWindowSec;
}

// Pushed into a wall by another car: real damage, credited to the pusher. Once for each push
void DeathmatchWorld::SlamIntoWall(DmCar& vic, float into, Vector3 n, CityArena& arena) {
    const int by = vic.slamBy;
    vic.slamBy = -1;
    vic.slamTimer = 0.0f;
    vic.slamRest  = 1.6f;
    if (!IsAuthority() || by < 0 || by >= static_cast<int>(cars_.size()) || by == vic.id || vic.invulnTimer > 0.0f || vic.bulldozeTimer > 0.0f) return;
    vic.hitCooldown = std::max(vic.hitCooldown, 0.45f);
    const float dmg = std::min(kDM.slamMaxDmg, kDM.slamBaseDmg + (into - kDM.slamMinSpeed) * kDM.slamDmgPerMs);
    EmitSparks({ vic.pos.x - n.x * 1.9f, vic.pos.y + 0.7f, vic.pos.z - n.z * 1.9f }, 26, Color{ 255, 190, 84, 255 });
    AddShakeFrom(vic.pos, 0.55f);
    audioEvents_.slam.Add(vic.pos);
    const uint8_t before = envCode_;
    envCode_ = kWeaponSlam;
    ApplyDamageToCar(vic, dmg, by, DmWeaponKind::None, arena, n, false, false, true);
    envCode_ = before;
    vic.netHitWeapon = kWeaponSlam;
    if (by == localPlayerIdx_ && vic.alive && !attractMode_) PushAnnouncer("PLAQUAGE !", "-" + std::to_string(static_cast<int>(dmg)) + " PV", Color{ 255, 150, 72, 255 }, 1.1f);
}

void DeathmatchWorld::UpdateCarCollisions(CityArena& arena) {
    const float rMin = 3.8f;
    for (size_t i = 0; i < cars_.size(); ++i) {
        for (size_t j = i + 1; j < cars_.size(); ++j) {
            DmCar& a = cars_[i];
            DmCar& b = cars_[j];
            if (!a.alive || !b.alive || std::fabs(a.pos.y - b.pos.y) > 3.2f) continue;

            const float dx = b.pos.x - a.pos.x, dz = b.pos.z - a.pos.z;
            const float d = std::hypot(dx, dz);
            if (d < kDM.potatoTouch && IsAuthority()) PassPotato(a, b);
            if (d < 0.001f || d >= rMin) continue;
            if (a.flipTimer > 0.0f || b.flipTimer > 0.0f) continue; // Above the others
            const bool bladeA = CanBlade(a, b);
            if (bladeA || CanBlade(b, a)) {
                if (IsAuthority()) FlipCar(bladeA ? b : a, bladeA ? a : b, arena);
                continue; // Slides under the other car
            }
            const Vector3 n{ dx / d, 0.0f, dz / d };
            const float pen = rMin - d;
            const float mA = kDM.archetypes[static_cast<int>(a.archetype)].mass;
            const float mB = kDM.archetypes[static_cast<int>(b.archetype)].mass;
            // Network-driven cars are positioned by their owner: the local one takes the whole correction
            float shareA = mB / (mA + mB);
            if (a.isRemoteHuman && !b.isRemoteHuman) shareA = 0.0f;
            if (b.isRemoteHuman && !a.isRemoteHuman) shareA = 1.0f;
            a.pos.x -= n.x * pen * shareA;          a.pos.z -= n.z * pen * shareA;
            b.pos.x += n.x * pen * (1.0f - shareA); b.pos.z += n.z * pen * (1.0f - shareA);

            const float closing = (a.vel.x - b.vel.x) * n.x + (a.vel.z - b.vel.z) * n.z;
            if (closing <= 0.0f || !IsAuthority()) continue;
            if (closing > kDM.slamPushSpeed || a.slamBy == b.id || b.slamBy == a.id) {
                const float aPush = a.vel.x * n.x + a.vel.z * n.z, bPush = -(b.vel.x * n.x + b.vel.z * n.z);
                DmCar& by  = aPush >= bPush ? a : b;
                DmCar& vic = aPush >= bPush ? b : a;
                MarkSlam(vic, by);
                // Already against the wall: crushed on the spot
                const Vector3 to = aPush >= bPush ? n : Vector3{ -n.x, 0.0f, -n.z };
                if (vic.slamBy >= 0 && vic.wallTimer > 0.0f && vic.hitCooldown <= 0.0f && closing > 14.0f) {
                    const CityArenaSample w = arena.SampleGroundAndWalls({ vic.pos.x + to.x * 0.8f, vic.pos.y, vic.pos.z + to.z * 0.8f }, kDM.carRadius, vic.pos.y);
                    const Vector3 wn = SafeDir({ w.wallPush.x, 0.0f, w.wallPush.z }, { -to.x, 0.0f, -to.z });
                    const float square = -(wn.x * to.x + wn.z * to.z);
                    if (w.hitWall && square > 0.4f) { SlamIntoWall(vic, closing * square, wn, arena); if (!vic.alive) continue; vic.hitCooldown = 0.0f; }
                }
            }

            const bool aRam = (a.nitroRamTimer > 0.0f), bRam = (b.nitroRamTimer > 0.0f);
            if (aRam != bRam) {
                DmCar& att = aRam ? a : b;
                DmCar& vic = aRam ? b : a;
                if (vic.hitCooldown > 0.0f || vic.invulnTimer > 0.0f) continue;
                vic.hitCooldown = 0.6f;
                const Vector3 push = aRam ? n : Vector3{ -n.x, 0.0f, -n.z };
                vic.forwardSpeed *= 0.35f;
                ApplyImpulse(vic, Vector3Scale(push, kDM.nitroRamKnockback));
                AddExplosionFx(vic.pos, kDM.nitroRamSplashRadius, Color{ 56, 224, 255, 255 }, 8);
                AddShakeFrom(vic.pos, 0.6f);
                audioEvents_.explosion.Add(vic.pos);
                const Vector3 at = vic.pos;
                const int vicId = vic.id, attId = att.id;
                ApplyDamageToCar(vic, kDM.nitroRamImpactDmg, attId, DmWeaponKind::NitroRam, arena, push, false, false, true);
                ApplySplashDamage(at, kDM.nitroRamSplashRadius, kDM.nitroRamSplashDmg, kDM.nitroRamBldgDmg,
                                  attId, DmWeaponKind::NitroRam, arena, false, vicId);
                continue;
            }
            if (a.hitCooldown > 0.0f || b.hitCooldown > 0.0f) continue;
            if (closing > 14.0f) {
                a.hitCooldown = b.hitCooldown = 0.40f;
                const Vector3 mid{ (a.pos.x + b.pos.x) * 0.5f, a.pos.y + 0.8f, (a.pos.z + b.pos.z) * 0.5f };
                EmitSparks(mid, 14, Color{ 255, 214, 120, 255 });
                // The car carrying the momentum rams the other one; both are thrown back according to their mass
                const float aInto = std::max(0.0f, a.vel.x * n.x + a.vel.z * n.z);
                const float bInto = std::max(0.0f, -(b.vel.x * n.x + b.vel.z * n.z));
                const float sum   = std::max(1.0f, aInto + bInto);
                const float scale = std::clamp((closing - 10.0f) / 35.0f, 0.25f, 1.4f);
                const float toB = kDM.archetypes[static_cast<int>(a.archetype)].baseRamDmg * (mA / mB) * scale * (0.25f + 0.75f * aInto / sum);
                const float toA = kDM.archetypes[static_cast<int>(b.archetype)].baseRamDmg * (mB / mA) * scale * (0.25f + 0.75f * bInto / sum);
                ApplyImpulse(b, Vector3Scale(n,  closing * 0.45f * (mA / (mA + mB))));
                ApplyImpulse(a, Vector3Scale(n, -closing * 0.45f * (mB / (mA + mB))));
                a.forwardSpeed *= 0.72f;
                b.forwardSpeed *= 0.72f;
                if (!aRam) {
                    ApplyDamageToCar(b, toB, a.id, DmWeaponKind::None, arena, n, false, false, true);
                    ApplyDamageToCar(a, toA, b.id, DmWeaponKind::None, arena, { -n.x, 0.0f, -n.z }, false, false, true);
                }
            }
        }
    }
}

void DeathmatchWorld::DetonateMine(DmMine& m, CityArena& arena, int directCarId) {
    m.active = false;
    AddExplosionFx(m.pos, kDM.mineSplashRadius, Color{ 255, 62, 62, 255 }, 10);
    AddShakeFrom(m.pos, 0.65f);
    audioEvents_.explosion.Add(m.pos);
    if (!IsAuthority()) return;
    if (isMultiplayer_) {
        NetDmEventPacket ev{};
        ev.kind = static_cast<uint8_t>(DmNetEventKind::MineExploded);
        ev.px = m.pos.x; ev.py = m.pos.y; ev.pz = m.pos.z;
        outgoingEvents_.push_back(ev);
    }
    if (directCarId >= 0) {
        DmCar& c = cars_[static_cast<size_t>(directCarId)];
        ApplyDamageToCar(c, kDM.mineDirectDmg, m.ownerId, DmWeaponKind::Mines, arena, Vector3Negate(c.GetForward()));
    }
    ApplySplashDamage(m.pos, kDM.mineSplashRadius, kDM.mineSplashDmg, kDM.mineBldgDmg,
                      m.ownerId, DmWeaponKind::Mines, arena, false, directCarId);
}

void DeathmatchWorld::UpdateProjectilesAndMines(CityArena& arena, float dt) {
    // Update flares
    for (auto& fl : flares_) {
        if (!fl.active) continue;
        fl.life -= dt;
        fl.vel.y -= 9.5f * dt;
        fl.pos = Vector3Add(fl.pos, Vector3Scale(fl.vel, dt));
        if (fl.life <= 0.0f) fl.active = false;
    }
    flares_.erase(std::remove_if(flares_.begin(), flares_.end(),
                                 [](const DmFlare& f) { return !f.active; }), flares_.end());

    // Update projectiles
    for (size_t idx = 0; idx < projectiles_.size(); ++idx) {
        DmProjectile& pr = projectiles_[idx];
        if (!pr.active) continue;
        pr.life -= dt;
        if (pr.life <= 0.0f) { pr.active = false; continue; }
        if (pr.kind == DmWeaponKind::SuperOrbital) { UpdateShell(pr, arena, dt); continue; }

        if (pr.kind == DmWeaponKind::HomingMissiles) {
            Vector3 targetPos{};
            bool hasTgt = false;
            if (pr.decoyFlareId >= 0) {
                for (const auto& fl : flares_) {
                    if (fl.id != pr.decoyFlareId) continue;
                    targetPos = fl.pos;
                    hasTgt = true;
                    if (Vector3Distance(pr.pos, fl.pos) < 3.0f) {
                        pr.active = false; // Explodes harmlessly on the decoy
                        AddExplosionFx(pr.pos, 5.0f, Color{ 255, 224, 128, 255 }, 4);
                        audioEvents_.explosion.Add(pr.pos);
                    }
                    break;
                }
            } else if (pr.targetCarId >= 0 && pr.targetCarId < static_cast<int>(cars_.size())) {
                DmCar& tc = cars_[static_cast<size_t>(pr.targetCarId)];
                const Vector3 tp{ tc.pos.x, tc.pos.y + 1.0f, tc.pos.z };
                float hd = 0.0f; int hb = -1;
                const Vector3 to = Vector3Subtract(tp, pr.pos);
                if (!tc.alive || Vector3DotProduct(to, pr.vel) < -0.2f * kDM.missileSpeed * Vector3Length(to) || arena.RaycastLOS(pr.pos, tp, hd, hb)) {
                    pr.targetCarId = -1; // Tunnel ceiling, building or death broke the lock, or the car dodged: it never comes back
                } else {
                    targetPos = tp;
                    hasTgt = true;
                    const float eta = MissileEta(pr, tc);
                    tc.missileEta     = tc.missileWarning ? std::min(tc.missileEta, eta) : eta;
                    tc.missileWarning = true;
                }
            }
            if (!pr.active) continue;
            if (hasTgt) {
                // Constant-rate turn
                const Vector3 cur = SafeDir(pr.vel, { 0, 0, 1 });
                const Vector3 des = SafeDir(Vector3Subtract(targetPos, pr.pos), cur);
                const float ang = std::acos(std::clamp(Vector3DotProduct(cur, des), -1.0f, 1.0f));
                const float t = (ang > 0.0001f) ? std::min(1.0f, kDM.missileTurnRate * dt / ang) : 1.0f;
                pr.vel = Vector3Scale(SafeDir(Vector3Lerp(cur, des, t), des), kDM.missileSpeed);
            }
        }

        Vector3 nextPos = Vector3Add(pr.pos, Vector3Scale(pr.vel, dt));
        float hitDist = 0.0f;
        int hitBldg = -1, directCar = -1;
        bool exploded = false;
        for (const auto& c : cars_) {
            if (!c.alive || c.id == pr.ownerId) continue;
            if (Vector3Distance(nextPos, { c.pos.x, c.pos.y + 1.0f, c.pos.z }) <= (c.archetype == DmArchetype::Juggernaut ? 3.0f : 2.6f)) {
                exploded = true;
                directCar = c.id;
                break;
            }
        }
        if (!exploded && arena.RaycastLOS(pr.pos, nextPos, hitDist, hitBldg)) {
            nextPos = Vector3Add(pr.pos, Vector3Scale(SafeDir(pr.vel, { 0, 0, 1 }), std::max(0.0f, hitDist - 0.05f)));
            exploded = true;
        }
        if (!exploded && nextPos.y <= arena.GroundHeightAt(nextPos) + 0.08f) exploded = true;
        if (!exploded && !arena.InsideArena(nextPos, 0.5f)) exploded = true;
        if (!exploded) {
            const auto& props = arena.GetExplosiveProps();
            for (size_t pi = 0; pi < props.size() && !exploded; ++pi) {
                if (props[pi].state != ExplosivePropState::Intact) continue;
                if (Vector3Distance(nextPos, { props[pi].pos.x, props[pi].pos.y + 1.2f, props[pi].pos.z }) <= props[pi].radius + 0.6f) {
                    if (IsAuthority()) arena.DamageExplosiveProp(static_cast<int>(pi), 999.0f, pr.ownerId);
                    exploded = true;
                }
            }
            for (size_t ti = 0; ti < traffic_.size() && !exploded; ++ti) {
                if (traffic_[ti].alive && Vector3Distance(nextPos, { traffic_[ti].pos.x, traffic_[ti].pos.y + 0.8f, traffic_[ti].pos.z }) <= (traffic_[ti].isTanker || traffic_[ti].convoy == 2 ? 3.6f : 2.4f)) exploded = true;
            }
            for (size_t bi = 0; bi < balls_.size() && !exploded; ++bi) {
                if (balls_[bi].state == DmWreckingBall::State::Hanging && Vector3Distance(nextPos, balls_[bi].pos) <= kDM.craneBallRadius + 1.0f) exploded = true;
            }
        }

        TrailFx(pr, nextPos, dt);
        pr.pos = nextPos;
        if (!exploded) continue;

        const DmProjectile shot = pr; // Copy: the damage code below may grow the vectors
        pr.active = false;
        const bool  hom = (shot.kind == DmWeaponKind::HomingMissiles);
        const float directDmg = hom ? kDM.missileDirectDmg    : kDM.rocketDirectDmg;
        const float splashDmg = hom ? kDM.missileSplashDmg    : kDM.rocketSplashDmg;
        const float splashRad = hom ? kDM.missileSplashRadius : kDM.rocketSplashRadius;
        const float bldgDmg   = hom ? kDM.missileBldgDmg      : kDM.rocketBldgDmg;
        ProjectileBlastFx(shot, splashRad);
        AddShakeFrom(shot.pos, 0.72f);
        audioEvents_.explosion.Add(shot.pos);
        if (hitBldg >= 0) {
            HitFacade(arena, hitBldg, shot.pos, hom ? 2.1f : 2.6f, 6);
            const Vector3 over = SafeDir({ shot.vel.x, 0.0f, shot.vel.z }, { 0, 0, 1 });
            DamageBuilding(arena, hitBldg, bldgDmg, shot.ownerId, { over.x, over.z });
        }
        if (directCar >= 0 && IsAuthority()) {
            DmCar& c = cars_[static_cast<size_t>(directCar)];
            const Vector3 d = SafeDir(shot.vel, { 0, 0, 1 });
            if (c.invulnTimer <= 0.0f && c.nitroRamTimer <= 0.0f) ApplyImpulse(c, Vector3Scale({ d.x, 0.0f, d.z }, 15.0f));
            ApplyDamageToCar(c, directDmg, shot.ownerId, shot.kind, arena, d);
        }
        // The building already hit directly is left out of the splash
        ApplySplashDamage(shot.pos, splashRad, splashDmg, bldgDmg * 0.5f, shot.ownerId, shot.kind, arena, false, directCar, hitBldg);
    }
    projectiles_.erase(std::remove_if(projectiles_.begin(), projectiles_.end(),
                                      [](const DmProjectile& p) { return !p.active; }), projectiles_.end());

    // Proximity mines (clients only show them: the host decides when they blow up)
    for (size_t mi = 0; mi < mines_.size(); ++mi) {
        DmMine& m = mines_[mi];
        if (!m.active) continue;
        m.life -= dt;
        m.age  += dt;
        if (m.life <= 0.0f) { m.active = false; continue; }
        if (m.armTimer > 0.0f) { m.armTimer -= dt; continue; }
        if (!IsAuthority()) continue;
        for (size_t ci = 0; ci < cars_.size(); ++ci) {
            const DmCar& c = cars_[ci];
            if (!c.alive || c.id == m.ownerId || c.invulnTimer > 0.0f) continue;
            if (Vector3Distance(c.pos, m.pos) <= kDM.mineTriggerRadius) { DetonateMine(m, arena, c.id); break; }
        }
    }
    mines_.erase(std::remove_if(mines_.begin(), mines_.end(),
                                [](const DmMine& m) { return !m.active; }), mines_.end());
}

void DeathmatchWorld::UpdateBuildingsAndProps(CityArena& arena, float dt) {
    // 1. Collapsing buildings
    for (size_t i = 0; i < arena.GetBuildings().size(); ++i) {
        const CityBuilding& b = arena.GetBuildings()[i];
        if (b.state == CityBuildingState::Intact && b.hp < b.maxHp) UpdateFacade(arena, static_cast<int>(i), dt);
        if (b.state == CityBuildingState::Collapsing) UpdateCollapse(arena, static_cast<int>(i), dt);
    }

    // 2. Explosive props fuse countdown (host / solo only: clients wait for the PropExploded event)
    auto& props = arena.GetExplosiveProps();
    for (size_t i = 0; i < props.size(); ++i) {
        if (props[i].state != ExplosivePropState::Fused || !IsAuthority()) continue;
        props[i].fuseTimer -= dt;
        if (props[i].fuseTimer <= 0.0f) ExplodeProp(arena, static_cast<int>(i));
    }

    // 3. Knocked light props physics
    for (auto& lp : arena.GetLightProps()) {
        if (!lp.knocked || lp.life <= 0.0f) continue;
        lp.life -= dt;
        lp.vel.y -= 20.0f * dt;
        lp.pos = Vector3Add(lp.pos, Vector3Scale(lp.vel, dt));
        lp.pitch += lp.angVel.x * dt;
        lp.roll  += lp.angVel.z * dt;
        const float floorY = arena.TerrainY(lp.pos.x, lp.pos.z);
        if (lp.pos.y < floorY) {
            lp.pos.y = floorY;
            lp.vel.y *= -0.35f;
            lp.vel.x *= 0.72f;
            lp.vel.z *= 0.72f;
        }
    }
}


void DeathmatchWorld::UpdateTrafficAndDrones(CityArena& arena, float dt) {
    const auto& nodes = arena.GetNavNodes();
    if (nodes.empty()) return;
    UpdateConvoy(arena, dt);

    for (auto& u : traffic_) {
        if (u.isTanker) UpdateTanker(u, arena, dt);
        if ((u.isTanker || u.convoy) && !u.alive) continue;
        if (!IsAuthority()) {
            // Clients only smooth the positions received from the host
            if (!u.alive || !u.netHasTarget) continue;
            Vector3 to = Vector3Subtract(u.netTargetPos, u.pos);
            float d = std::hypot(to.x, to.z);
            if (d > 30.0f) { u.pos = u.netTargetPos; continue; }
            if (d > 0.2f) u.yaw = std::atan2(to.x, to.z);
            u.pos = Vector3Lerp(u.pos, u.netTargetPos, std::min(1.0f, 5.0f * dt));
            continue;
        }
        if (!u.alive) {
            u.respawnTimer -= dt;
            if (u.respawnTimer <= 0.0f) PlaceTrafficUnit(u, arena, 90.0f);
            continue;
        }

        if (!u.convoy) {
        Vector3 target = nodes[static_cast<size_t>(u.nextNode)].pos;
        if (u.isDrone) target.y += kDM.droneHeightY;
        const Vector3 to = Vector3Subtract(target, u.pos);
        const float d = std::hypot(to.x, to.z);
        if (d < 4.0f) {
            const int from = u.curNode;
            u.curNode  = u.nextNode;
            u.nextNode = PickTrafficNode(arena, u.curNode, from);
        } else {
            u.yaw = std::atan2(to.x, to.z);
            u.pos.x += (to.x / d) * u.speed * dt;
            u.pos.z += (to.z / d) * u.speed * dt;
            u.pos.y = arena.TerrainY(u.pos.x, u.pos.z) + (u.isDrone ? kDM.droneHeightY + std::sin(matchTime_ * 3.0f + static_cast<float>(u.id)) * 0.35f : 0.0f);
        }
        }
        if (u.isDrone) continue;

        // Civilian cars are crushed at speed, and simply block a slow car
        for (auto& c : cars_) {
            if (!c.alive || std::fabs(c.pos.y - u.pos.y) > 2.6f) continue;
            const float dx = c.pos.x - u.pos.x, dz = c.pos.z - u.pos.z;
            const float dist = std::hypot(dx, dz), reach = u.isTanker ? 4.6f : (u.convoy == 2 ? 4.4f : 3.6f);
            if (dist > reach || dist < 0.001f) continue;
            const bool truck = u.convoy == 2;
            if (truck && (std::fabs(c.forwardSpeed) >= 20.0f || c.nitroRamTimer > 0.0f) && c.hitCooldown <= 0.0f) {
                c.hitCooldown = 0.6f;
                EmitSparks({ 0.5f * (c.pos.x + u.pos.x), u.pos.y + 1.0f, 0.5f * (c.pos.z + u.pos.z) }, 16, Color{ 255, 214, 120, 255 });
                DamageTraffic(u, kDM.convoyCrashDmg * (c.nitroRamTimer > 0.0f ? 3.0f : 1.0f), c.id, arena);
                if (!u.alive) break;
            }
            if (u.isTanker && std::fabs(c.forwardSpeed) >= kDM.civilCrushMinSpeed && c.hitCooldown <= 0.0f) {
                c.hitCooldown = 0.5f;
                DamageTraffic(u, 0.5f * kDM.tankerHp, c.id, arena);
                if (!u.alive) break;
            }
            if (!u.isTanker && !truck && (std::fabs(c.forwardSpeed) >= kDM.civilCrushMinSpeed || c.nitroRamTimer > 0.0f)) {
                DestroyTrafficUnit(u, c.id);
                break;
            }
            if (!c.isRemoteHuman) {
                c.pos.x += dx / dist * (reach - dist);
                c.pos.z += dz / dist * (reach - dist);
                c.forwardSpeed *= 1.0f - std::min(1.0f, 2.5f * dt);
            }
        }
    }
}

// Host side: apply a pickup, then tell the clients (weapon, ammo and resulting HP travel in the event)
void DeathmatchWorld::GivePickup(DmCar& car, int pickupId, DmWeaponKind weapon, float heal, Vector3 at, int ammo, DmWeaponKind next) {
    if (weapon != DmWeaponKind::None) {
        car.secondaryWeapon = weapon;
        car.secondaryAmmo   = ammo > 0 ? ammo : WeaponAmmo(weapon);
        car.secondaryCd     = std::max(car.secondaryCd, 0.25f);
        car.missileLockId   = -1;
        car.missileLockProg = 0.0f;
    }
    const float before = car.hp;
    car.hp = std::min(car.maxHp, car.hp + heal);
    NetDmEventPacket ev{};
    ev.kind     = static_cast<uint8_t>(DmNetEventKind::PickupTaken);
    ev.actorId  = static_cast<uint8_t>(car.id);
    ev.victimId = static_cast<uint8_t>(next); // What the pad will offer next
    ev.targetId = pickupId;
    ev.weaponId = static_cast<uint8_t>(car.secondaryWeapon);
    ev.flags    = static_cast<uint8_t>(car.secondaryAmmo);
    ev.points   = static_cast<int16_t>(std::lround(car.hp));
    ev.px = at.x; ev.py = at.y; ev.pz = at.z;
    PresentPickup(car, pickupId, car.hp - before);
    if (isMultiplayer_) outgoingEvents_.push_back(ev);
}

void DeathmatchWorld::PresentPickup(DmCar& car, int pickupId, float healed) {
    if (pickupId == kPickupOrbital) orbitalActive_ = false;
    if (!car.isPlayer || attractMode_) return;
    audioEvents_.pickup = true;
    const bool repair = pickupId != kPickupOrbital && pickupId != kPickupWeaponDrop && pickupId >= kDM.weaponPadCount;
    pickupToast_ = { repair ? DmWeaponKind::None : car.secondaryWeapon, car.secondaryAmmo, healed, pickupId == kPickupWreckOrb, kDM.pickupToastSec };
    if (pickupId == kPickupOrbital) {
        PushAnnouncer("SUPER-ARME OBTENUE !", std::string(DmWeaponLabel(orbitalWeapon_)) + "  +80 PV", Color{ 255, 214, 52, 255 });
    }
}

bool DeathmatchWorld::WantsDrop(const DmCar& car, const DmWreckOrb& orb) const {
    if (orb.weapon == DmWeaponKind::None) return true;
    if (car.secondaryWeapon == DmWeaponKind::None || car.secondaryAmmo <= 0) return car.mortarLeft <= 0;
    if (IsSuperWeapon(car.secondaryWeapon)) return false;
    return IsSuperWeapon(orb.weapon) || (orb.weapon == car.secondaryWeapon && orb.ammo > car.secondaryAmmo);
}

void DeathmatchWorld::UpdatePadsAndOrbs(CityArena& arena, float dt) {
    auto touches = [](const DmCar& c, Vector3 p, float r) {
        return c.alive && std::fabs(c.pos.y - p.y) <= 2.6f && std::hypot(c.pos.x - p.x, c.pos.z - p.z) <= r;
    };
    for (auto& pd : arena.GetPads()) {
        if (pd.cooldown > 0.0f) { pd.cooldown = std::max(0.0f, pd.cooldown - dt); continue; }
        if (!IsAuthority()) continue;
        for (auto& c : cars_) {
            if (!touches(c, pd.pos, 4.2f)) continue;
            // Leave a repair pad available when it would be useless
            if (pd.kind == CityPadKind::Repair && c.hp >= c.maxHp && c.visDmgEngine < 0.05f && c.visDmgRear < 0.05f &&
                c.visDmgFront < 0.05f && c.gatlingHeat < 5.0f) continue;
            // A super weapon is never replaced by accident
            if (pd.kind == CityPadKind::Weapon && IsSuperWeapon(c.secondaryWeapon)) continue;
            pd.cooldown = pd.maxCd;
            if (pd.kind == CityPadKind::Weapon) {
                const DmWeaponKind taken = pd.weapon;
                pd.weapon = RollWeightedWeapon(rngState_); // Known right away: shown as soon as the pad is ready again
                GivePickup(c, pd.id, taken, 0.0f, pd.pos, 0, pd.weapon);
            } else {
                RepairBodywork(c);
                c.gatlingHeat = 0.0f;
                c.overheatTimer = 0.0f;
                GivePickup(c, pd.id, DmWeaponKind::None, kDM.repairHeal, pd.pos);
            }
            break;
        }
    }

    // Wreck loot orbs
    for (auto& orb : wreckOrbs_) {
        orb.life -= dt;
        if (orb.life <= 0.0f) { orb.active = false; continue; }
        if (!IsAuthority() || orb.life > kDM.wreckOrbLife - 0.6f) continue;
        for (auto& c : cars_) {
            if (!touches(c, orb.pos, 3.6f)) continue;
            if (orb.weapon != DmWeaponKind::None) { // Never swaps a loaded weapon by accident, except for the super weapon
                if (!WantsDrop(c, orb)) continue;
                orb.active = false;
                GivePickup(c, kPickupWeaponDrop, orb.weapon, 0.0f, orb.pos, orb.ammo);
                break;
            }
            orb.active = false;
            GivePickup(c, kPickupWreckOrb, DmWeaponKind::None, kDM.wreckOrbHeal, orb.pos);
            break;
        }
    }
    wreckOrbs_.erase(std::remove_if(wreckOrbs_.begin(), wreckOrbs_.end(),
                                    [](const DmWreckOrb& o) { return !o.active; }), wreckOrbs_.end());

    if (orbitalActive_ && IsAuthority()) {
        for (auto& c : cars_) {
            if (!touches(c, orbitalPos_, 5.2f)) continue;
            GivePickup(c, kPickupOrbital, orbitalWeapon_, kDM.repairHeal, orbitalPos_);
            break;
        }
    }
}

void DeathmatchWorld::StartOvertime(CityArena& arena) {
    overtimeActive_ = true;
    overtimeTimer_  = 0.0f;
    overtimeRadius_ = kDM.overtimeStartRadius;
    if (!attractMode_) PushAnnouncer("MORT SUBITE !", "PROCHAIN KILL GAGNE", Color{ 255, 42, 168, 255 }, 3.5f);
    if (!IsAuthority()) return;

    int top = -999999;
    for (const auto& c : cars_) top = std::max(top, c.score);
    tiedMask_ = 0u;
    for (const auto& c : cars_) if (c.score == top) tiedMask_ |= (1u << c.id);
    if (isMultiplayer_) {
        NetDmEventPacket ev{};
        ev.kind = static_cast<uint8_t>(DmNetEventKind::OvertimeStart);
        outgoingEvents_.push_back(ev);
    }
    // Nobody starts the sudden death as a wreck; afterwards there is no respawn any more
    for (auto& c : cars_) if (!c.alive) PlaceCarAtBestRespawn(c, arena);
}

void DeathmatchWorld::ResolveOvertimeKill(int killerId, int victimId) {
    if (matchOver_ || !IsAuthority()) return;
    cars_[static_cast<size_t>(victimId)].eliminatedOT = true;
    auto tied = [&](int id) { return id >= 0 && (tiedMask_ & (1u << id)) != 0u; };
    if (killerId != victimId && tied(killerId)) {
        otWinnerId_ = killerId;
    } else if (tied(victimId)) {
        tiedMask_ &= ~(1u << victimId);
        int last = -1, left = 0;
        for (const auto& c : cars_) if (tied(c.id)) { last = c.id; ++left; }
        if (left == 1) otWinnerId_ = last;
        if (left == 0) otWinnerId_ = victimId;
    }
    if (otWinnerId_ >= 0) FinishMatch();
}

void DeathmatchWorld::UpdateCityEventsAndOvertime(CityArena& arena, float dt) {
    blackoutTimer_ = std::max(0.0f, blackoutTimer_ - dt);
    if (overdriveTimer_ > 0.0f) {
        overdriveTimer_ = std::max(0.0f, overdriveTimer_ - dt);
        for (auto& c : cars_) if (c.alive) c.nitro = 1.0f;
    }
    UpdateQuake(arena, dt);

    if (IsAuthority()) {
        eventTimer_ -= dt;
        if (eventTimer_ <= 0.0f) {
            eventTimer_ = kDM.cityEventInterval;
            const DmCityEvent last = lastEvent_;
            if (eventBag_.empty()) { // Every event once before any of them comes back
                for (int k = 0; k < kDmCityEventCount; ++k) if (static_cast<DmCityEvent>(k) != DmCityEvent::Convoy) eventBag_.push_back(static_cast<DmCityEvent>(k));
                for (size_t k = eventBag_.size() - 1; k > 0; --k) std::swap(eventBag_[k], eventBag_[DmRng(rngState_) % (k + 1)]);
                if (eventBag_.back() == last) std::swap(eventBag_.front(), eventBag_.back());
            }
            lastEvent_ = eventBag_.back();
            eventBag_.pop_back();
            TriggerCityEvent(lastEvent_, arena);
        }
        carrierTimer_ -= dt;
        if (carrierTimer_ <= 0.0f && !overtimeActive_) {
            if (GetCarrier()) carrierTimer_ = 2.0f; // The last one is still followed by a player
            else {
                carrierTimer_ = kDM.carrierInterval;
                TriggerCityEvent((DmRng(rngState_) >> 7) % 2u ? DmCityEvent::Convoy : DmCityEvent::StrikeTanker, arena);
            }
        }
    }

    // Overtime ring shrink & electric damage
    if (!overtimeActive_) return;
    overtimeTimer_ += dt;
    const float t = std::clamp(overtimeTimer_ / kDM.overtimeShrinkDur, 0.0f, 1.0f);
    overtimeRadius_ = kDM.overtimeStartRadius + (kDM.overtimeEndRadius - kDM.overtimeStartRadius) * t;
    arena.TriggerOvertimeRingCollapse(overtimeRadius_);
    for (size_t i = 0; i < cars_.size() && !matchOver_; ++i) {
        DmCar& c = cars_[i];
        if (!c.alive || std::hypot(c.pos.x, c.pos.z) <= overtimeRadius_) continue;
        if (c.isPlayer) postFx_.outOfZoneArc = std::min(1.0f, postFx_.outOfZoneArc + dt * 5.0f);
        ApplyDamageToCar(c, kDM.overtimeDmgPerSec * dt, -1, DmWeaponKind::None, arena, { 0, 1, 0 });
    }
}

void DeathmatchWorld::UpdateStandingsAndMostWanted() {
    std::vector<int> order(cars_.size());
    for (size_t i = 0; i < cars_.size(); ++i) order[i] = static_cast<int>(i);
    std::sort(order.begin(), order.end(), [&](int ia, int ib) {
        const DmCar& a = cars_[static_cast<size_t>(ia)];
        const DmCar& b = cars_[static_cast<size_t>(ib)];
        if ((ia == otWinnerId_) != (ib == otWinnerId_)) return ia == otWinnerId_;
        if (a.score  != b.score)  return a.score > b.score;
        if (a.kills  != b.kills)  return a.kills > b.kills;
        if (a.deaths != b.deaths) return a.deaths < b.deaths;
        return ia < ib;
    });
    for (size_t r = 0; r < order.size(); ++r) cars_[static_cast<size_t>(order[r])].rank = static_cast<int>(r) + 1;
    if (!IsAuthority()) return; // The bounty holder is chosen by the host

    // Most Wanted: the longest living streak (>= 3), otherwise the leader once at 3 kills
    int mw = -1;
    for (const auto& c : cars_) {
        if (c.alive && c.killStreak >= kDM.mostWantedMinStreak &&
            (mw < 0 || c.killStreak > cars_[static_cast<size_t>(mw)].killStreak)) mw = c.id;
    }
    if (mw < 0 && !order.empty()) {
        const DmCar& lead = cars_[static_cast<size_t>(order[0])];
        if (lead.alive && lead.kills >= kDM.mostWantedMinKills) mw = lead.id;
    }
    if (mw != mostWantedId_ && mw == localPlayerIdx_ && !attractMode_ && !matchOver_ && announcerTimer_ <= 0.0f) {
        PushAnnouncer("MOST WANTED !", "VOTRE TETE EST MISE A PRIX", Color{ 255, 208, 42, 255 }, 2.0f);
    }
    mostWantedId_ = mw;
    for (auto& c : cars_) c.mostWanted = (c.id == mostWantedId_);
}

void DeathmatchWorld::ComputeAwards() {
    awards_.clear();
    auto addBest = [&](const char* title, auto getter) {
        int bestId = -1, bestVal = 0;
        for (const auto& c : cars_) {
            int v = getter(c);
            if (v > bestVal) { bestVal = v; bestId = c.id; }
        }
        if (bestId < 0) return;
        DmAwardResult aw{};
        aw.title      = title;
        aw.winnerId   = bestId;
        aw.winnerName = cars_[static_cast<size_t>(bestId)].driverName;
        aw.statValue  = bestVal;
        aw.playerWon  = (bestId == localPlayerIdx_);
        awards_.push_back(aw);
    };
    addBest(kAwardTitles[0], [](const DmCar& c) { return c.buildingsCollapsed; });
    addBest(kAwardTitles[1], [](const DmCar& c) { return c.ramKills; });
    addBest(kAwardTitles[2], [](const DmCar& c) { return c.mineKills; });
    addBest(kAwardTitles[3], [](const DmCar& c) { return c.bestStreak; });
    addBest(kAwardTitles[4], [](const DmCar& c) { return c.trafficKills; });
}

void DeathmatchWorld::FinishMatch() {
    if (matchOver_) return;
    matchOver_ = true;
    UpdateStandingsAndMostWanted();
    ComputeAwards();
    PushAnnouncer("PARTIE TERMINEE", GetPlayer().rank == 1 ? "VICTOIRE !" : "", GetPlayer().rank == 1 ? Color{ 255, 208, 42, 255 } : Color{ 255, 42, 168, 255 }, kDM.endDelaySec);
    if (isMultiplayer_ && isHost_) {
        NetDmEventPacket ev{};
        ev.kind    = static_cast<uint8_t>(DmNetEventKind::MatchEnd);
        ev.actorId = (otWinnerId_ >= 0) ? static_cast<uint8_t>(otWinnerId_) : 255;
        outgoingEvents_.push_back(ev);
    }
}

// ============================================================================
// Combat AI
// ============================================================================

void DeathmatchWorld::ChooseAIGoal(DmCar& car, const CityArena& arena) {
    auto cost = [&](Vector3 p) {
        return std::hypot(p.x - car.pos.x, p.z - car.pos.z) + 9.0f * std::fabs(p.y - car.pos.y);
    };
    auto safe = [&](Vector3 p) { return !overtimeActive_ || std::hypot(p.x, p.z) < overtimeRadius_ - 15.0f; };
    auto bestPad = [&](CityPadKind kind, float maxCost, Vector3& out) {
        float best = maxCost;
        bool found = false;
        for (const auto& pd : arena.GetPads()) {
            if (pd.kind != kind || pd.cooldown > 1.5f || !safe(pd.pos)) continue;
            float c = cost(pd.pos);
            if (kind == CityPadKind::Weapon) { // Everybody has a favourite, and the weapon is now seen from afar
                const DmWeaponKind w = pd.weapon;
                if ((car.temper == DmTemper::Kamikaze && w == DmWeaponKind::NitroRam) || (car.temper == DmTemper::Demolisher && w == DmWeaponKind::Rockets) ||
                    (car.temper == DmTemper::Hunter && (w == DmWeaponKind::HomingMissiles || w == DmWeaponKind::Rockets)) || (car.temper == DmTemper::Scavenger && w == DmWeaponKind::Mines)) c *= 0.55f;
            }
            if (c < best) { best = c; out = pd.pos; found = true; }
        }
        return found;
    };

    car.aiToCarrier = false;
    if (overtimeActive_ && std::hypot(car.pos.x, car.pos.z) > overtimeRadius_ - 40.0f) {
        car.aiState = DmCar::AIState::Roam;
        car.aiGoal  = arena.GetPlazaCenter(0);
        return;
    }
    float strikePace = 200.0f;
    const bool inCircle = BotFleesStrike(car, arena, strikePace);
    if (inCircle || (car.potatoTimer > 0.0f && car.potatoRest <= 0.0f)) { // Bomb on the roof: straight to the closest car. Red circle: anywhere else
        const bool potato = car.potatoTimer > 0.0f && !inCircle;
        float best = 1e9f;
        int   goal = -1;
        for (const auto& o : cars_) if (o.id != car.id && o.alive && o.invulnTimer <= 0.0f && (potato || Vector3Distance(o.pos, car.pos) > 35.0f) && cost(o.pos) < best) { best = cost(o.pos); goal = o.id; }
        if (goal >= 0) { car.aiState = DmCar::AIState::Hunt; car.aiTargetCarId = goal; car.aiGoal = cars_[static_cast<size_t>(goal)].pos; return; }
    }
    if (car.missileWarning && car.flaresCooldown > 0.0f && std::hypot(car.pos.x, car.pos.z) < 380.0f) {
        car.aiState = DmCar::AIState::Evade; // No flares left: break the lock underground
        car.aiGoal  = arena.ToWorld(0.0f, 0.0f, kDM.tunnelY);
        return;
    }
    if (quakeTimer_ > 0.0f && std::hypot(car.pos.x - quakePos_.x, car.pos.z - quakePos_.z) < kDM.quakeRadius) { // Out of the district before it falls
        const Vector3 out = SafeDir({ car.pos.x - quakePos_.x, 0.0f, car.pos.z - quakePos_.z }, { 0, 0, 1 });
        const int nn = arena.NearestNavNode({ quakePos_.x + out.x * (kDM.quakeRadius + 45.0f), car.pos.y, quakePos_.z + out.z * (kDM.quakeRadius + 45.0f) });
        if (nn >= 0) { car.aiState = DmCar::AIState::Roam; car.aiGoal = arena.GetNavNodes()[static_cast<size_t>(nn)].pos; return; }
    }
    if (car.GetHpFrac() < (car.temper == DmTemper::Kamikaze ? 0.12f : 0.35f)) { // The kamikaze never goes home
        Vector3 goal{};
        bool found = bestPad(CityPadKind::Repair, 1e9f, goal);
        for (const auto& orb : wreckOrbs_) {
            if (orb.weapon != DmWeaponKind::None) continue;
            if (cost(orb.pos) < 80.0f && safe(orb.pos)) { goal = orb.pos; found = true; }
        }
        if (found) { car.aiState = DmCar::AIState::SeekRepair; car.aiGoal = goal; return; }
    }
    if (orbitalActive_ && safe(orbitalPos_) && cost(orbitalPos_) < 180.0f) {
        car.aiState = DmCar::AIState::SeekOrbitalDrop;
        car.aiGoal  = orbitalPos_;
        return;
    }
    if (const DmTrafficUnit* carrier = GetCarrier(); carrier && !overtimeActive_) { // Only for those who see it, or just did
        if (SeesCarrier(car, arena, *carrier)) { car.aiCarrierAt = carrier->pos; car.aiCarrierUntil = matchTime_ + kDM.carrierMemorySec; }
        if (matchTime_ < car.aiCarrierUntil) {
            car.aiState     = DmCar::AIState::Roam;
            car.aiGoal      = car.aiCarrierAt;
            car.aiToCarrier = true;
            return;
        }
    }
    for (const auto& orb : wreckOrbs_) { // What the dead leave behind: the scavenger comes from far away for it
        const bool scav = car.temper == DmTemper::Scavenger;
        if (!safe(orb.pos) || cost(orb.pos) > (scav ? 170.0f : 45.0f) || !WantsDrop(car, orb)) continue;
        if (orb.weapon == DmWeaponKind::None && (!scav || car.GetHpFrac() > 0.85f)) continue;
        car.aiState = orb.weapon == DmWeaponKind::None ? DmCar::AIState::SeekRepair : DmCar::AIState::SeekWeapon;
        car.aiGoal  = orb.pos;
        return;
    }
    if (car.secondaryWeapon == DmWeaponKind::None) {
        Vector3 goal{};
        if (bestPad(CityPadKind::Weapon, 130.0f, goal)) {
            car.aiState = DmCar::AIState::SeekWeapon;
            car.aiGoal  = goal;
            return;
        }
    }
    int bestEnemy = -1;
    float bestScore = 1e9f;
    for (const auto& o : cars_) {
        if (o.id == car.id || !o.alive) continue;
        float s = cost(o.pos) + 45.0f * std::sin(static_cast<float>(car.id * 7 + o.id * 13) + matchTime_ * 0.11f); // Not always the closest one: everybody has their own target
        for (const auto& rec : car.dmgHistory) if (rec.attackerId == o.id && rec.lastHitAge < 3.0f) s *= 0.65f; // Shoots back
        if (o.mostWanted)             s *= 0.6f;
        if (car.temper == DmTemper::Scavenger) s *= 0.25f + 1.0f * o.GetHpFrac(); // Finishes the wounded
        if (o.id == car.aiTargetCarId) s *= 0.8f; // Do not switch target all the time
        if (o.invulnTimer > 0.0f)     s += 120.0f;
        if (o.ghostTimer > 0.0f && Vector3Distance(o.pos, car.pos) > kDM.ghostSeenDist) continue; // Lost from sight
        if (!safe(o.pos))             s += 200.0f;
        if (s < bestScore) { bestScore = s; bestEnemy = o.id; }
    }
    car.aiTargetCarId = bestEnemy;
    if (bestEnemy >= 0) {
        car.aiState = DmCar::AIState::Hunt;
        car.aiGoal  = cars_[static_cast<size_t>(bestEnemy)].pos;
    } else {
        car.aiState = DmCar::AIState::Roam;
        car.aiGoal  = arena.GetPlazaCenter(car.id % 3);
    }
}

Vector3 DeathmatchWorld::FollowAIPath(DmCar& car, const CityArena& arena, float dt, float& outMaxSpeed) {
    outMaxSpeed = 200.0f;
    if (car.bulldozeTimer > 0.0f) return car.aiGoal; // Straight ahead, whatever stands there
    car.aiRepathTimer -= dt;
    if (car.aiRepathTimer <= 0.0f) {
        car.aiRepathTimer = DmRngRange(rngState_, 0.40f, 0.60f); // Staggered so that bots never think on the same step
        const Vector3 eye{ car.pos.x, car.pos.y + 0.8f, car.pos.z };
        const Vector3 goalEye{ car.aiGoal.x, car.aiGoal.y + 0.8f, car.aiGoal.z };
        float hd = 0.0f; int hb = -1;
        car.aiDirect = std::fabs(car.aiGoal.y - car.pos.y) < 2.5f && Vector3Distance(eye, goalEye) < 90.0f &&
                       !arena.RaycastLOS(eye, goalEye, hd, hb);
        // Juggernaut with its bulldozer ready: the shortest way goes through the building
        car.aiBreach = !car.aiDirect && car.archetype == DmArchetype::Juggernaut && car.aiState == DmCar::AIState::Hunt && car.abilityCd <= 0.0f &&
                       car.nitro > 0.30f && hb >= 0 && hd > 8.0f && hd < 60.0f && Vector3Distance(eye, goalEye) < 90.0f &&
                       arena.GetBuildings()[static_cast<size_t>(hb)].height < kDM.buildingTallThreshH;
        if (car.aiBreach) car.aiDirect = true;
        car.aiPath.clear();
        car.aiPathIdx = 0;
        if (!car.aiDirect) {
            const float safeR = overtimeActive_ ? overtimeRadius_ - 10.0f : 1e9f;
            arena.FindNavPath(arena.NearestNavNode(car.pos), arena.NearestNavNode(car.aiGoal), safeR, car.aiPath);
            if (car.aiPath.size() >= 2) {
                // Already between the first two nodes: do not turn back to the first one
                const auto& nodes = arena.GetNavNodes();
                const Vector3 a = nodes[static_cast<size_t>(car.aiPath[0])].pos, b = nodes[static_cast<size_t>(car.aiPath[1])].pos;
                const Vector3 bEye{ b.x, b.y + 0.8f, b.z };
                if (Vector3Distance(car.pos, b) < Vector3Distance(a, b) + 1.0f && !arena.RaycastLOS(eye, bEye, hd, hb)) car.aiPathIdx = 1;
            }
        }
    }
    if (car.aiDirect || car.aiPath.empty()) return car.aiGoal;

    const auto& nodes = arena.GetNavNodes();
    const size_t n = car.aiPath.size();
    auto nodePos = [&](size_t i) { return nodes[static_cast<size_t>(car.aiPath[i])].pos; };
    // The narrow slip roads are entered straight, without cutting the corner
    auto onRamp = [&](size_t i) { return i < n && nodes[static_cast<size_t>(car.aiPath[i])].isRamp; };
    auto reach  = [&](size_t i) { return (onRamp(i) || onRamp(i + 1)) ? 8.0f : kDM.aiWaypointRadius; };
    while (car.aiPathIdx < n) {
        const Vector3 p = nodePos(car.aiPathIdx);
        if (std::hypot(p.x - car.pos.x, p.z - car.pos.z) > reach(car.aiPathIdx)) break;
        ++car.aiPathIdx;
    }
    if (car.aiPathIdx >= n) return car.aiGoal;

    const Vector3 wp   = nodePos(car.aiPathIdx);
    const Vector3 next = (car.aiPathIdx + 1 < n) ? nodePos(car.aiPathIdx + 1) : car.aiGoal;
    const float dWp  = std::hypot(wp.x - car.pos.x, wp.z - car.pos.z);
    const float turn = std::fabs(WrapAngle(std::atan2(next.x - wp.x, next.z - wp.z) - std::atan2(wp.x - car.pos.x, wp.z - car.pos.z)));
    const float corner = std::max(18.0f, 90.0f - (90.0f - kDM.aiCornerSpeed) * std::min(turn / (PI * 0.5f), 1.2f));
    const float decel  = kDM.archetypes[static_cast<int>(car.archetype)].brakeDecel * 0.7f;
    outMaxSpeed = std::sqrt(corner * corner + 2.0f * decel * std::max(0.0f, dWp - reach(car.aiPathIdx)));
    return wp;
}

// Reaction time on every new target, and never more than a few bots on the same human
void DeathmatchWorld::UpdateBotAim(DmCar& car, float dt) {
    if (car.aimbotTargetId < 0) {
        if ((car.aiAimLost += dt) > 0.7f) { car.aiAimId = -1; car.aiAimTime = 0.0f; car.aiMayShoot = false; }
        return;
    }
    car.aiAimLost = 0.0f;
    if (car.aimbotTargetId != car.aiAimId) { car.aiAimId = car.aimbotTargetId; car.aiAimTime = 0.0f; car.aiMayShoot = false; }
    const DmCar& t = cars_[static_cast<size_t>(car.aiAimId)];
    if (!car.aiMayShoot) {
        int busy = 0;
        for (const auto& o : cars_) if (o.id != car.id && o.alive && o.aiMayShoot && o.aiAimId == t.id) ++busy;
        car.aiMayShoot = IsBot(t) || busy < Skill().maxOnHuman;
    }
    if (car.aiMayShoot) car.aiAimTime += dt;
}

ControlInput DeathmatchWorld::ComputeCombatAI(DmCar& car, CityArena& arena, float dt) {
    ControlInput in{};
    if (!car.alive) return in;

    // Flares: seen, understood, pressed. Sometimes a little too late
    if (!car.missileWarning && car.missileEta > 90.0f) car.aiFlareDelay = -1.0f;
    else if (car.aiFlareDelay < 0.0f) car.aiFlareDelay = kDM.botFlaresSec * DmRngRange(rngState_, 0.3f, 1.6f);
    in.useFlares = car.aiFlareDelay > 0.0f && car.missileEta < car.aiFlareDelay;

    // Anti-stuck: < 2 m/s during 1.8 s -> 1.2 s of reverse; back on the road after three failures
    if (car.aiReverseTimer > 0.0f) {
        car.aiReverseTimer -= dt;
        in.brake = 1.0f;
        in.steer = car.aiReverseSteer;
        return in;
    }
    if (std::fabs(car.forwardSpeed) < 2.0f) {
        car.aiStuckTimer += dt;
        if (car.aiStuckTimer >= 1.8f) {
            car.aiStuckTimer = 0.0f;
            if (++car.aiStuckCount >= 3) { car.aiStuckCount = 0; in.resetCar = true; return in; }
            car.aiReverseTimer = DmRngRange(rngState_, 0.9f, 1.6f);
            car.aiReverseSteer = ((car.steer >= 0.0f) ? -1.0f : 1.0f) * DmRngRange(rngState_, 0.55f, 1.0f);
            car.aiSteer        = 0.0f;
        }
    } else {
        car.aiStuckTimer = 0.0f;
        if (std::fabs(car.forwardSpeed) > 20.0f) car.aiStuckCount = 0;
    }

    car.aiDecisionTimer -= dt;
    if (car.aiDecisionTimer <= 0.0f) {
        car.aiDecisionTimer = DmRngRange(rngState_, 0.25f, 0.70f);
        ChooseAIGoal(car, arena);
    }
    if (car.aiState == DmCar::AIState::Hunt && car.aiTargetCarId >= 0 &&
        cars_[static_cast<size_t>(car.aiTargetCarId)].alive) {
        car.aiGoal = cars_[static_cast<size_t>(car.aiTargetCarId)].pos;
    }

    // Driving. Each bot keeps its own place on the road and its own pace, both change now and then
    if ((car.aiLaneTimer -= dt) <= 0.0f) {
        car.aiLaneTimer = DmRngRange(rngState_, 1.8f, 5.0f);
        car.aiLaneGoal  = DmRngRange(rngState_, -kDM.aiLane, kDM.aiLane);
        car.aiPace      = DmRngRange(rngState_, 0.86f, 1.06f);
    }
    if ((car.aiFlankTimer -= dt) <= 0.0f) {
        car.aiFlankTimer = DmRngRange(rngState_, 2.5f, 5.5f);
        car.aiFlankSide  = DmRng01(rngState_) < 0.5f ? -1.0f : 1.0f;
    }
    car.aiLane += (car.aiLaneGoal - car.aiLane) * std::min(1.0f, 0.8f * dt);
    float maxSpeed = 200.0f;
    Vector3 to = Vector3Subtract(FollowAIPath(car, arena, dt, maxSpeed), car.pos);
    float dist = std::hypot(to.x, to.z);
    const Vector3 ahead = car.GetForward(), side = car.GetRight();
    const bool hunting  = car.aiDirect && car.aiState == DmCar::AIState::Hunt && car.aiTargetCarId >= 0;
    const float targetD = hunting ? Vector3Distance(car.pos, cars_[static_cast<size_t>(car.aiTargetCarId)].pos) : 1e9f;
    const bool suicidal = hunting && (car.temper == DmTemper::Kamikaze || car.potatoTimer > 0.0f) && targetD < 75.0f && cars_[static_cast<size_t>(car.aiTargetCarId)].invulnTimer <= 0.0f; // Straight into the target
    if (suicidal) {
        const DmCar& t = cars_[static_cast<size_t>(car.aiTargetCarId)];
        const float lead = std::min(0.8f, targetD / 70.0f);
        to.x += t.vel.x * lead; to.z += t.vel.z * lead;
        dist = std::hypot(to.x, to.z);
    }
    const bool charging = suicidal || car.aiBreach || car.abilityTell > 0.0f || car.bulldozeTimer > 0.0f || car.secondaryWeapon == DmWeaponKind::NitroRam;
    const bool attack = car.aiDirect && car.aiState == DmCar::AIState::Hunt && car.aiTargetCarId >= 0 && !charging;
    const float road = std::fabs(arena.RelativeY(car.pos)); // Full width on the streets only: ramps, tunnels and the ring road are narrow
    if (!charging && dist > 12.0f && (road < 1.5f || attack)) {
        const Vector3 across{ to.z / dist, 0.0f, -to.x / dist };
        float shift = car.aiLane;
        if (attack && road < 1.5f) { // Aims where the target will be, and passes beside it
            const DmCar& t = cars_[static_cast<size_t>(car.aiTargetCarId)];
            const float lead = std::min(0.6f, dist / 90.0f);
            to.x += t.vel.x * lead; to.z += t.vel.z * lead;
            shift += car.aiFlankSide * kDM.aiFlank * std::clamp((60.0f - dist) / 40.0f, 0.0f, 1.0f);
        }
        const Vector3 goal{ car.pos.x + to.x + across.x * shift, car.pos.y + 0.8f, car.pos.z + to.z + across.z * shift };
        float hd = 0.0f; int hb = -1;
        if (!attack || !arena.RaycastLOS({ car.pos.x, car.pos.y + 0.8f, car.pos.z }, goal, hd, hb)) { to.x += across.x * shift; to.z += across.z * shift; }
        else to = Vector3Subtract(car.aiGoal, car.pos);
        dist = std::hypot(to.x, to.z);
    }
    float diff = (dist > 1.0f) ? WrapAngle(std::atan2(to.x, to.z) - car.yaw) : 0.0f;
    // Goes around a mine or a car on its way instead of driving into it
    if (!charging && car.forwardSpeed > 8.0f) {
        float dodge = 0.0f, nearest = 9.0f + car.forwardSpeed * 0.45f;
        auto avoid = [&](Vector3 p, float width) {
            const float dx = p.x - car.pos.x, dz = p.z - car.pos.z, f = dx * ahead.x + dz * ahead.z, s = dx * side.x + dz * side.z;
            if (f < 2.0f || f > nearest || std::fabs(s) > width || std::fabs(p.y - car.pos.y) > 3.0f) return;
            nearest = f;
            dodge   = (s >= 0.0f ? 1.0f : -1.0f) * (width - std::fabs(s)) / width * 0.42f; // Positive yaw error = to the left
        };
        for (const auto& mi : mines_) if (mi.active && mi.ownerId != car.id) avoid(mi.pos, 5.0f);
        for (const auto& o : cars_) if (o.id != car.id && o.alive && !(attack && o.id == car.aiTargetCarId) && o.forwardSpeed < car.forwardSpeed) avoid(o.pos, 3.4f);
        for (const auto& u : traffic_) if (u.alive && !u.isDrone) avoid(u.pos, 3.6f);
        diff += dodge;
    }
    const float wish = std::clamp(-diff * 2.3f, -1.0f, 1.0f), turnBy = kDM.aiSteerRate * (wish * car.aiSteer < 0.0f ? 2.0f : 1.0f) * dt; // Positive yaw error = target on the left
    car.aiSteer += std::clamp(wish - car.aiSteer, -turnBy, turnBy);
    in.steer = car.aiSteer;
    if (dist < 11.0f && std::fabs(diff) > 1.1f) in.steer = 0.0f; // Inside the turning circle: move away first instead of orbiting
    if (std::fabs(diff) > 0.6f) maxSpeed = std::min(maxSpeed, std::fabs(diff) > 1.4f ? 11.0f : 26.0f); // Tight enough for a U-turn on the ring road
    if (car.aiDirect && car.aiState == DmCar::AIState::Hunt && dist < 16.0f && car.secondaryWeapon != DmWeaponKind::NitroRam && !suicidal) {
        maxSpeed = std::min(maxSpeed, 26.0f);
    }
    if (hunting && car.temper == DmTemper::Hunter && targetD < 60.0f && !charging) { // Follows at a distance and shoots from there
        const DmCar& t = cars_[static_cast<size_t>(car.aiTargetCarId)];
        const float away = std::max(0.0f, t.vel.x * ahead.x + t.vel.z * ahead.z);
        maxSpeed = std::min(maxSpeed, std::max(12.0f, away + (targetD - 40.0f) * 0.7f));
    }
    if (const DmTrafficUnit* u = car.aiToCarrier ? GetCarrier() : nullptr; u && u->isTanker) { // Follows the golden tanker from outside its blast
        const float d = Vector3Distance(car.pos, u->pos);
        if (d < 80.0f) maxSpeed = std::min(maxSpeed, std::max(8.0f, u->speed + (d - kDM.carrierKeepAway) * 0.7f));
    }
    const bool dodging = BotDodgesShell(car, maxSpeed, in.useFlares);
    const bool fleeing = BotFleesStrike(car, arena, maxSpeed) || dodging;
    if (fleeing && std::fabs(diff) < 1.4f) maxSpeed = 200.0f;
    else if (maxSpeed > 100.0f) maxSpeed = std::min(maxSpeed, kDM.archetypes[static_cast<int>(car.archetype)].topSpeed * car.aiPace); // Cruising, not always flat out
    const float over = car.forwardSpeed - maxSpeed; // Pedals pressed as much as needed, instead of all or nothing
    if (over > 2.0f)      in.brake    = std::clamp((over - 2.0f) / 7.0f, 0.15f, 1.0f);
    else if (over < 0.0f) in.throttle = std::clamp(-over / 5.0f, 0.25f, 1.0f);
    in.handbrake = std::fabs(diff) > 1.1f && car.forwardSpeed > 24.0f;
    in.nitro = in.throttle > 0.5f && std::fabs(diff) < 0.12f && maxSpeed > 70.0f && dist > 45.0f && car.nitro > (car.nitroOn ? 0.05f : 0.45f);
    if (suicidal) in.nitro = std::fabs(diff) < 0.15f && targetD > 10.0f && car.nitro > (car.nitroOn ? 0.02f : 0.20f);

    if (fleeing) in.nitro = std::fabs(diff) < 0.6f && car.nitro > 0.02f;

    // Ability: half a second of visible charge, then the nitro
    if (BotWantsAbility(car, arena, dist, diff)) {
        if (car.abilityTell <= 0.0f) audioEvents_.abilityCharge.Add(car.pos);
        car.abilityTell = std::min(1.0f, car.abilityTell + dt);
        in.nitro = false;
    } else if (!car.nitroOn) car.abilityTell = std::max(0.0f, car.abilityTell - 2.0f * dt);
    if (car.abilityTell >= kDM.botTellSec || car.bulldozeTimer > 0.0f) {
        in.nitro = car.nitro > 0.02f;
        in.brake = 0.0f; in.handbrake = false; in.throttle = 1.0f;
    }

    // Weapons: short bursts, with the reaction time of a human
    UpdateBotAim(car, dt);
    const bool aiming = car.aiMayShoot && car.aimbotHasTarget && car.aiAimTime >= Skill().reaction;
    if (car.aiBurstTimer > 0.0f) {
        if ((car.aiBurstTimer -= dt) <= 0.0f) car.aiBurstTimer = -DmRngRange(rngState_, kDM.aiPauseMin, kDM.aiPauseMax);
    } else if ((car.aiBurstTimer += dt) >= 0.0f) car.aiBurstTimer = DmRngRange(rngState_, kDM.aiBurstMin, kDM.aiBurstMax);
    in.firePrimary = aiming && car.gatlingHeat < 86.0f && car.aiBurstTimer > 0.0f;
    PickBotWall(car, arena, dt);
    if (car.aiWall >= 0) in.firePrimary = car.gatlingHeat < 92.0f;
    if (Vector3 at{}; !car.aimbotHasTarget && CarrierTargetFor(car, arena, 0.94f, at)) in.firePrimary = car.gatlingHeat < 86.0f;
    if (car.secondaryWeapon == DmWeaponKind::None || car.secondaryCd > 0.0f) return in;

    const float dT = car.aimbotHasTarget ? Vector3Distance(car.pos, car.aimbotTargetPos) : 1e9f;
    switch (car.secondaryWeapon) {
        case DmWeaponKind::Emp: {
            for (const auto& o : cars_) {
                if (o.id != car.id && o.alive && Vector3Distance(o.pos, car.pos) < kDM.empRadius * 0.85f) in.fireSecondary = true;
            }
            break;
        }
        case DmWeaponKind::Mines: {
            const Vector3 fwd = car.GetForward();
            for (const auto& o : cars_) {
                if (o.id == car.id || !o.alive) continue;
                const Vector3 d = Vector3Subtract(o.pos, car.pos);
                const float l = Vector3Length(d);
                if (l < 45.0f && l > 6.0f && (d.x * fwd.x + d.z * fwd.z) / l < -0.5f && DmRng01(rngState_) < dt * 1.6f) in.fireSecondary = true;
            }
            break;
        }
        case DmWeaponKind::Switch: { // A way out: missile without flares, or about to die under fire
            bool hurt = false;
            for (const auto& rec : car.dmgHistory) hurt = hurt || (rec.attackerId >= 0 && rec.lastHitAge < 1.0f);
            in.fireSecondary = (car.missileWarning && car.missileEta < 1.3f && car.flaresCooldown > 0.0f) || (hurt && car.GetHpFrac() < 0.35f) || DmRng01(rngState_) < 0.02f * dt;
            break;
        }
        case DmWeaponKind::SuperOrbital:   in.fireSecondary = PickMortar(car.id, car.pos, arena) >= 0 && DmRng01(rngState_) < 0.5f * dt; break;
        case DmWeaponKind::OrbitalStrike:  in.fireSecondary = strike_.empty() && DmRng01(rngState_) < 0.5f * dt; break; // Two seconds on average
        case DmWeaponKind::HotPotato:      in.fireSecondary = aiming && dT < kDM.potatoRange; break;
        case DmWeaponKind::BlackHole:      in.fireSecondary = aiming && dT > 16.0f && dT < kDM.vortexMaxThrow - 5.0f; break;
        case DmWeaponKind::Ghost: { // Slips away when hurt, or creeps up on somebody
            bool hurt = false;
            for (const auto& rec : car.dmgHistory) hurt = hurt || (rec.attackerId >= 0 && rec.lastHitAge < 1.0f);
            in.fireSecondary = (hurt && car.GetHpFrac() < 0.6f) || DmRng01(rngState_) < 0.06f * dt;
            break;
        }
        case DmWeaponKind::NitroRam:       in.fireSecondary = dT < 45.0f && std::fabs(diff) < 0.25f; break;
        case DmWeaponKind::HomingMissiles: in.fireSecondary = car.missileLockProg >= 0.99f && (aiming || !car.aimbotHasTarget); break;
        default: {
            in.fireSecondary = aiming && dT > 14.0f && dT < 75.0f && std::fabs(car.turretYaw) < 0.10f;
            if (car.aiWall >= 0 && car.secondaryAmmo > 1) { // Keeps the last one for a car
                float hd = 0.0f; int hb = -1;
                const Vector3 f = car.GetForward(), eye{ car.pos.x, car.pos.y + 1.6f, car.pos.z };
                if (arena.RaycastLOS(eye, { eye.x + f.x * 70.0f, eye.y, eye.z + f.z * 70.0f }, hd, hb) && hb >= 0 && hd > 18.0f) in.fireSecondary = true;
            }
            break;
        }
    }
    return in;
}

// ============================================================================
// Fixed step
// ============================================================================

void DeathmatchWorld::UpdateRemoteCar(DmCar& c, CityArena& arena, float dt) {
    TickCombatTimers(c, arena, false, dt);
    c.netIgnoreTimer = std::max(0.0f, c.netIgnoreTimer - dt);
    if (!c.alive || !c.netHasTarget) return;
    c.netTargetPos = Vector3Add(c.netTargetPos, Vector3Scale(c.netTargetVel, dt)); // Dead reckoning
    c.pos = (Vector3Distance(c.pos, c.netTargetPos) > 25.0f) ? c.netTargetPos
                                                             : Vector3Lerp(c.pos, c.netTargetPos, std::min(1.0f, 14.0f * dt));
    c.yaw = WrapAngle(c.yaw + WrapAngle(c.netTargetYaw - c.yaw) * std::min(1.0f, 16.0f * dt));
    const Vector3 before = c.vel;
    c.vel = c.netTargetVel;
    if (IsAuthority() && c.slamBy >= 0) { // Its own machine moves it: the host looks at the walls, and at the speed just before them
        const CityArenaSample s = arena.SampleGroundAndWalls(c.pos, kDM.carRadius + 0.7f, c.pos.y);
        if (s.hitWall) {
            const Vector3 n = SafeDir({ s.wallPush.x, 0.0f, s.wallPush.z }, { 0, 0, 1 });
            const float into = std::max(-(before.x * n.x + before.z * n.z), -(c.vel.x * n.x + c.vel.z * n.z));
            if (into > kDM.slamMinSpeed) { SlamIntoWall(c, into, n, arena); if (!c.alive) return; }
        }
    }
    const Vector3 fwd = c.GetForward(), rgt = c.GetRight();
    c.forwardSpeed = c.vel.x * fwd.x + c.vel.z * fwd.z;
    c.lateralSpeed = c.vel.x * rgt.x + c.vel.z * rgt.z;
    c.wheelSpin    = std::fmod(c.wheelSpin + (c.forwardSpeed / 0.44f) * dt, 2.0f * PI);
    c.steerAngle   = c.steer * 0.52f;
    c.groundY      = arena.GroundHeightAt(c.pos);
    c.airborne     = c.pos.y > c.groundY + 0.5f;
    c.aimbotTargetId  = FindSemiAimbotTarget(c, arena, kDM.gatlingRange, kDM.gatlingConeCos, c.aimbotTargetPos);
    c.aimbotHasTarget = (c.aimbotTargetId >= 0);
    if (std::fabs(c.forwardSpeed) > 4.0f) arena.KnockLightProps(c.pos, 2.4f, c.vel);
}

// Host: groups the damage of the last 100 ms into one HitConfirm per victim (HP, push, hit marker)
void DeathmatchWorld::FlushHitConfirms(float dt) {
    if (!isMultiplayer_ || !isHost_) return;
    hitFlushTimer_ -= dt;
    if (hitFlushTimer_ > 0.0f) return;
    hitFlushTimer_ = 0.1f;
    for (auto& c : cars_) {
        const bool pushed = std::hypot(c.netHitImpulse.x, c.netHitImpulse.z) > 0.5f;
        if (c.alive && (c.netHitDmg > 0.0f || pushed)) {
            NetDmEventPacket ev{};
            ev.kind     = static_cast<uint8_t>(DmNetEventKind::HitConfirm);
            ev.actorId  = (c.netHitBy >= 0) ? static_cast<uint8_t>(c.netHitBy) : 255;
            ev.victimId = static_cast<uint8_t>(c.id);
            ev.weaponId = c.netHitWeapon;
            ev.points   = static_cast<int16_t>(std::lround(std::min(999.0f, c.netHitDmg)));
            ev.targetId = static_cast<int32_t>(std::ceil(c.hp));
            ev.px = c.netHitImpulse.x; ev.pz = c.netHitImpulse.z;
            outgoingEvents_.push_back(ev);
        }
        c.netHitDmg     = 0.0f;
        c.netHitBy      = -1;
        c.netHitWeapon  = 0;
        c.netHitImpulse = { 0, 0, 0 };
    }
}

DeathmatchWorld::ViewPose DeathmatchWorld::PoseOf(const DmCar& c) {
    return { c.pos, c.surfaceUp, c.yaw, c.pitch, c.roll, c.groundY, c.wheelSpin, c.steerAngle, c.turretYaw, c.alive };
}

void DeathmatchWorld::BeginSmoothView(float alpha) {
    if (smoothView_) return;
    smoothView_ = true;
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    auto turn = [&](float from, float to) { return to - WrapAngle(to - from) * (1.0f - alpha); };
    auto far  = [](Vector3 a, Vector3 b) { return Vector3DistanceSqr(a, b) > 16.0f; }; // Respawn: never slide across the city

    trueCars_.clear();
    for (size_t i = 0; i < cars_.size(); ++i) {
        DmCar& c = cars_[i];
        trueCars_.push_back(PoseOf(c));
        if (prevCars_.size() != cars_.size() || prevCars_[i].alive != c.alive || far(prevCars_[i].pos, c.pos)) continue;
        const ViewPose& o = prevCars_[i];
        c.pos        = Vector3Lerp(o.pos, c.pos, alpha);
        c.surfaceUp  = Vector3Normalize(Vector3Lerp(o.up, c.surfaceUp, alpha));
        c.yaw        = turn(o.yaw, c.yaw);
        c.pitch      = turn(o.pitch, c.pitch);
        c.roll       = turn(o.roll, c.roll);
        c.groundY    = Lerp(o.groundY, c.groundY, alpha);
        c.wheelSpin  = turn(o.wheelSpin, c.wheelSpin);
        c.steerAngle = Lerp(o.steer, c.steerAngle, alpha);
        c.turretYaw  = turn(o.turretYaw, c.turretYaw);
    }
    trueTraffic_.clear();
    for (size_t i = 0; i < traffic_.size(); ++i) {
        DmTrafficUnit& u = traffic_[i];
        ViewPose now;
        now.pos = u.pos; now.yaw = u.yaw;
        trueTraffic_.push_back(now);
        if (prevTraffic_.size() != traffic_.size() || far(prevTraffic_[i].pos, u.pos)) continue;
        u.pos = Vector3Lerp(prevTraffic_[i].pos, u.pos, alpha);
        u.yaw = turn(prevTraffic_[i].yaw, u.yaw);
    }
    // Small objects have no identity from one step to the next: their speed is enough
    const float back = -(1.0f - alpha) * lastSimDt_;
    trueFx_.clear();
    auto rewind = [&](auto& list) { for (auto& o : list) { trueFx_.push_back(o.pos); o.pos = Vector3Add(o.pos, Vector3Scale(o.vel, back)); } };
    rewind(projectiles_); rewind(flares_); rewind(debris_); rewind(particles_); rewind(detachedParts_); rewind(bits_); rewind(wrecks_); rewind(peds_); rewind(balls_);
    trueTime_   = matchTime_;
    matchTime_ += back;
}

void DeathmatchWorld::EndSmoothView() {
    if (!smoothView_) return;
    smoothView_ = false;
    for (size_t i = 0; i < cars_.size() && i < trueCars_.size(); ++i) {
        DmCar& c = cars_[i];
        const ViewPose& o = trueCars_[i];
        c.pos = o.pos; c.surfaceUp = o.up; c.yaw = o.yaw; c.pitch = o.pitch; c.roll = o.roll;
        c.groundY = o.groundY; c.wheelSpin = o.wheelSpin; c.steerAngle = o.steer; c.turretYaw = o.turretYaw;
    }
    for (size_t i = 0; i < traffic_.size() && i < trueTraffic_.size(); ++i) { traffic_[i].pos = trueTraffic_[i].pos; traffic_[i].yaw = trueTraffic_[i].yaw; }
    size_t k = 0;
    auto restore = [&](auto& list) { for (auto& o : list) if (k < trueFx_.size()) o.pos = trueFx_[k++]; };
    restore(projectiles_); restore(flares_); restore(debris_); restore(particles_); restore(detachedParts_); restore(bits_); restore(wrecks_); restore(peds_); restore(balls_);
    matchTime_ = trueTime_;
}

DeathmatchWorld::MissileThreat DeathmatchWorld::GetMissileThreat() const {
    MissileThreat t{};
    if (cars_.empty() || matchOver_ || attractMode_) return t;
    const DmCar& me = GetPlayer();
    if (!me.alive) return t;
    for (const auto& pr : projectiles_) {
        if (!pr.active || pr.kind != DmWeaponKind::HomingMissiles || pr.targetCarId != me.id || pr.decoyFlareId >= 0) continue;
        const float d = Vector3Distance(pr.pos, me.pos);
        ++t.count;
        if (!t.chased || d < t.dist) { t.dist = d; t.from = pr.pos; t.eta = MissileEta(pr, me); }
        t.chased = true;
    }
    for (const auto& c : cars_) {
        if (c.id == me.id || !c.alive || c.secondaryWeapon != DmWeaponKind::HomingMissiles || c.secondaryAmmo <= 0 || c.missileLockId != me.id) continue;
        if (c.missileLockProg < 0.15f || (t.locking && c.missileLockProg <= t.lockProg)) continue; // Not for a glance
        t.locking = true; t.lockProg = c.missileLockProg; t.lockFrom = c.pos;
    }
    return t;
}

float DeathmatchWorld::GetMineThreat() const {
    if (cars_.empty() || matchOver_ || attractMode_) return 99.0f;
    const DmCar& me = GetPlayer();
    const float  speed = std::hypot(me.vel.x, me.vel.z);
    if (!me.alive || me.invulnTimer > 0.0f || speed < 4.0f) return 99.0f;
    float eta = 99.0f;
    for (const auto& m : mines_) {
        if (!m.active || m.ownerId == me.id || std::fabs(m.pos.y - me.pos.y) > 5.0f) continue;
        const float dx = m.pos.x - me.pos.x, dz = m.pos.z - me.pos.z;
        const float ahead = (dx * me.vel.x + dz * me.vel.z) / speed, aside = std::fabs(dx * me.vel.z - dz * me.vel.x) / speed;
        if (ahead < 0.0f || aside > kDM.mineTriggerRadius + kDM.mineWarnMargin) continue;
        eta = std::min(eta, std::max(0.0f, ahead - kDM.mineTriggerRadius) / speed);
    }
    return eta <= kDM.mineWarnSec ? eta : 99.0f;
}

void DeathmatchWorld::BeginCountdown() {
    countdown_     = kDM.countdownSec;
    countdownWait_ = 0.0f;
    countdownHold_ = isMultiplayer_; // Online: until everybody is there
    goTimer_       = 0.0f;
}

// True while the cars are held on the start
bool DeathmatchWorld::StepCountdown(float dt) {
    goTimer_ = std::max(0.0f, goTimer_ - dt);
    if (countdown_ <= 0.0f) return false;
    if (countdownHold_) {
        countdownWait_ += dt;
        bool ready = countdownWait_ >= kDM.countdownMaxWait * (isHost_ ? 1.0f : 1.6f); // A client normally hears it from the host
        if (isHost_ && !ready) {
            ready = true;
            for (const auto& c : cars_) if (c.isRemoteHuman && !c.netHasTarget) ready = false;
        }
        if (ready) countdownHold_ = false;
    }
    if (!countdownHold_) {
        const float was = countdown_;
        countdown_ = std::max(0.0f, countdown_ - dt);
        if (std::ceil(was) != std::ceil(countdown_) || was >= kDM.countdownSec) (countdown_ > 0.0f ? audioEvents_.countTick : audioEvents_.countGo) = true;
    }
    if (countdown_ <= 0.0f) { goTimer_ = 1.0f; idleThrottle_ = 0.0f; }
    for (auto& c : cars_) if (c.alive) c.invulnTimer = std::max(c.invulnTimer, kDM.spawnInvulnDur); // The protection starts at GO
    return countdown_ > 0.0f;
}

void DeathmatchWorld::Step(float dt, CityArena& arena, const ControlInput& playerInput, const Settings& settings) {
    ++tick_;
    blood_ = settings.showBlood;
    fxHigh_ = settings.cityDetail >= 2;
    if (cars_.empty()) return;
    prevCars_.clear();
    for (const auto& c : cars_) prevCars_.push_back(PoseOf(c));
    prevTraffic_.clear();
    for (const auto& u : traffic_) { ViewPose o; o.pos = u.pos; o.yaw = u.yaw; prevTraffic_.push_back(o); }
    lastSimDt_ = dt;

    // Post-FX pulses & announcer/killfeed timers run on real time
    postFx_.chromaSpike    = std::max(0.0f, postFx_.chromaSpike - dt * 3.5f);
    postFx_.bloomFlash     = std::max(0.0f, postFx_.bloomFlash - dt * 3.2f);
    postFx_.shakeIntensity = std::max(0.0f, postFx_.shakeIntensity - dt * 2.8f);
    postFx_.outOfZoneArc   = std::max(0.0f, postFx_.outOfZoneArc - dt * 3.0f);
    postFx_.hitFlash       = std::max(0.0f, postFx_.hitFlash - dt * 2.4f);
    bulletHitSfxCd_        = std::max(0.0f, bulletHitSfxCd_ - dt);
    for (auto& h : hitIndicators_) {
        h.life -= dt * 1.1f;
        h.power = std::max(0.15f, h.power - dt * 0.5f);
        if (h.attackerId < static_cast<int>(cars_.size()) && cars_[static_cast<size_t>(h.attackerId)].alive) {
            h.from = cars_[static_cast<size_t>(h.attackerId)].pos;
        }
    }
    if (!GetPlayer().alive) hitIndicators_.clear();
    hitIndicators_.erase(std::remove_if(hitIndicators_.begin(), hitIndicators_.end(),
                                        [](const DmHitIndicator& h) { return h.life <= 0.0f; }), hitIndicators_.end());
    postFx_.lowHpPulse     = (GetPlayer().alive && GetPlayer().GetHpFrac() < 0.25f)
        ? (0.5f + 0.5f * std::sin(matchTime_ * 10.0f)) : 0.0f;
    announcerTimer_ = std::max(0.0f, announcerTimer_ - dt);
    killcamTimer_   = std::max(0.0f, killcamTimer_ - dt);
    hitMarkerTimer_ = std::max(0.0f, hitMarkerTimer_ - dt);
    weakHitTimer_   = std::max(0.0f, weakHitTimer_ - dt);
    for (auto& kf : killfeed_) kf.timer -= dt;
    killfeed_.erase(std::remove_if(killfeed_.begin(), killfeed_.end(),
                                   [](const DmKillfeedEntry& k) { return k.timer <= 0.0f; }), killfeed_.end());
    if (matchOver_) { StepAfterEnd(dt, arena, playerInput); return; }

    // Hitstop and killcam slow motion (solo only, so that multiplayer stays in sync)
    float simDt = dt;
    if (postFx_.hitstopTimer > 0.0f) {
        postFx_.hitstopTimer = std::max(0.0f, postFx_.hitstopTimer - dt);
        if (!isMultiplayer_) simDt = dt * 0.15f;
    } else if (!isMultiplayer_ && killcamTimer_ > kDM.killcamDuration - kDM.killcamWreckPhase) {
        simDt = dt * kDM.killcamSlowMoScale;
    }

    lastSimDt_  = simDt;
    matchTime_ += simDt;
    skyClock_  += simDt;
    const bool held = StepCountdown(dt);
    if (held) idleThrottle_ = playerInput.throttle;
    if (format_ != DmWinFormat::KillsOnly && !overtimeActive_ && !held) {
        timeRemaining_ = std::max(0.0f, timeRemaining_ - simDt);
        if (timeRemaining_ <= 0.0f && IsAuthority()) {
            int top = -999999, topCount = 0;
            for (const auto& c : cars_) {
                if (c.score > top) { top = c.score; topCount = 1; }
                else if (c.score == top) ++topCount;
            }
            if (topCount < 2) { FinishMatch(); return; }
            StartOvertime(arena);
        }
    }

    for (size_t i = 0; i < cars_.size(); ++i) {
        DmCar& c = cars_[i];
        if (c.isRemoteHuman) { UpdateRemoteCar(c, arena, simDt); continue; }
        ControlInput in{};
        if (held) in.handbrake = true;
        else      in = (c.isPlayer && !attractMode_) ? playerInput : ComputeCombatAI(c, arena, simDt);
        UpdateCarPhysics(c, in, arena, simDt);
    }

    UpdateSwaps();
    UpdateHooks(arena, simDt);
    UpdateCarCollisions(arena);
    UpdateProjectilesAndMines(arena, simDt);
    UpdateRareWeapons(arena, simDt);
    UpdateBuildingsAndProps(arena, simDt);
    UpdateTrafficAndDrones(arena, simDt);
    UpdateCranes(arena, simDt);
    UpdatePedestrians(arena, simDt);
    UpdatePadsAndOrbs(arena, simDt);
    if (!held) UpdateCityEventsAndOvertime(arena, simDt);
    UpdateEffects(simDt);
    FlushHitConfirms(simDt);
    if (!matchOver_) UpdateStandingsAndMostWanted();
}

// The result is known: the city keeps living, first in slow motion, but nothing counts any more
void DeathmatchWorld::StepAfterEnd(float dt, CityArena& arena, const ControlInput& playerInput) {
    endTime_ += dt;
    const float simDt = isMultiplayer_ ? dt : dt * (endTime_ < kDM.endDelaySec ? 1.0f + (kDM.endSlowMo - 1.0f) * std::min(1.0f, endTime_ / 0.35f) : 1.0f);
    lastSimDt_  = simDt;
    matchTime_ += simDt;
    skyClock_  += simDt;
    blackoutTimer_ = std::max(0.0f, blackoutTimer_ - simDt);

    struct Stats { int score, buildings, traffic, mines, rams; };
    std::vector<Stats> kept;
    for (const auto& c : cars_) kept.push_back({ c.score, c.buildingsCollapsed, c.trafficKills, c.mineKills, c.ramKills });
    const std::string text = announcerText_, sub = announcerSub_;
    const float       left = announcerTimer_;

    for (auto& c : cars_) {
        if (c.isRemoteHuman) { UpdateRemoteCar(c, arena, simDt); continue; }
        ControlInput in = (c.isPlayer && !attractMode_ && endTime_ < kDM.endDelaySec) ? playerInput : ComputeCombatAI(c, arena, simDt);
        in.firePrimary = in.fireSecondary = in.useFlares = false;
        UpdateCarPhysics(c, in, arena, simDt);
    }
    UpdateHooks(arena, simDt);
    UpdateCarCollisions(arena);
    UpdateProjectilesAndMines(arena, simDt);
    UpdateRareWeapons(arena, simDt);
    UpdateBuildingsAndProps(arena, simDt);
    UpdateTrafficAndDrones(arena, simDt);
    UpdateCranes(arena, simDt);
    UpdatePedestrians(arena, simDt);
    UpdateEffects(simDt);

    for (size_t i = 0; i < cars_.size(); ++i) {
        DmCar& c = cars_[i];
        c.score = kept[i].score; c.buildingsCollapsed = kept[i].buildings; c.trafficKills = kept[i].traffic; c.mineKills = kept[i].mines; c.ramKills = kept[i].rams;
    }
    announcerText_ = text; announcerSub_ = sub; announcerTimer_ = left;
}

// Purely visual: tracers, shockwaves, debris, particles, torn body panels
// The car comes apart: wheels, panels in its own colour, engine, weapon, torn metal and a rain of glass
void DeathmatchWorld::ThrowCarBits(const DmCar& car, Vector3 at) {
    if (Vector3Distance(at, viewEye_) > 260.0f && Vector3Distance(at, GetPlayer().pos) > 260.0f) return;
    auto rnd = [&](float lo, float hi) { return DmRngRange(rngState_, lo, hi); };
    const size_t cap = static_cast<size_t>(fxHigh_ ? kDM.bitsMaxHigh : kDM.bitsMaxLow);
    const Color  paint = MakeCarLook(car.archetype, car.look).primary;
    const Vector3 f = car.GetForward(), r = car.GetRight();
    const float  floorY = FloorUnder(at);
    auto add = [&](uint8_t kind, Vector3 local, float out, float up, float spin, float rest, float size, float life, float hot) {
        SceneBit b{};
        const Vector3 o{ r.x * local.x + f.x * local.z, 0.0f, r.z * local.x + f.z * local.z };
        const float   l = std::max(0.2f, std::hypot(o.x, o.z));
        b.pos    = { at.x + o.x, at.y + local.y, at.z + o.z };
        b.vel    = { car.vel.x * 0.35f + o.x / l * out + rnd(-2.5f, 2.5f), up, car.vel.z * 0.35f + o.z / l * out + rnd(-2.5f, 2.5f) };
        b.rot    = { 0.0f, car.yaw, 0.0f };
        b.angVel = { rnd(-spin, spin), rnd(-spin, spin) * 0.6f, rnd(-spin, spin) };
        b.kind   = kind; b.archetype = car.archetype; b.look = car.look; b.color = paint;
        b.rest   = rest; b.size = size; b.life = life; b.hot = hot; b.groundY = floorY;
        if (bits_.size() >= cap) { // The smallest and oldest leave first
            auto it = std::find_if(bits_.begin(), bits_.end(), [](const SceneBit& q) { return q.size < 0.8f; });
            bits_.erase(it != bits_.end() ? it : bits_.begin());
        }
        bits_.push_back(b);
    };
    const float L = kDM.bitsLife;
    for (int k = 0; k < 4; ++k) {
        const float sx = (k & 1) ? 1.0f : -1.0f, sz = k < 2 ? 1.0f : -1.0f;
        add(k < 2 ? kBitFrontWheel : kBitRearWheel, { sx * 0.95f, 0.4f, sz * 1.4f }, rnd(8.0f, 17.0f), rnd(6.0f, 13.0f), 9.0f, 0.38f, 1.0f, L + rnd(-1.0f, 3.0f), k == 1 ? 5.0f : 0.0f);
    }
    add(0, { rnd(-0.4f, 0.4f), 1.0f, 1.6f }, 7.0f, rnd(13.0f, 18.0f), 6.0f, 0.08f, 1.0f, L + 2.0f, 0.0f);
    add(1, {  1.1f, 0.8f, 0.0f }, rnd(9.0f, 14.0f), rnd(6.0f, 10.0f), 7.0f, 0.08f, 1.0f, L + 1.0f, 0.0f);
    add(1, { -1.1f, 0.8f, 0.0f }, rnd(9.0f, 14.0f), rnd(6.0f, 10.0f), 7.0f, 0.08f, 1.0f, L + 1.0f, 3.0f);
    add(2, { rnd(-0.4f, 0.4f), 1.0f, -1.7f }, 7.0f, rnd(11.0f, 16.0f), 6.0f, 0.08f, 1.0f, L + 2.0f, 0.0f);
    add(3, { 0.3f, 0.5f,  2.1f }, rnd(10.0f, 15.0f), rnd(5.0f, 9.0f), 7.0f, 0.10f, 1.0f, L, 0.0f);
    add(3, { 0.3f, 0.5f, -2.1f }, rnd(10.0f, 15.0f), rnd(5.0f, 9.0f), 7.0f, 0.10f, 1.0f, L, 0.0f);
    add(4, { 0.2f, 0.7f,  1.2f }, rnd(3.0f, 7.0f), rnd(7.0f, 10.0f), 3.0f, 0.22f, 1.0f, L + 3.0f, 8.0f);
    bits_.back().color = WHITE;
    add(kBitTurret, { -0.2f, 1.4f, 0.1f }, rnd(3.0f, 6.0f), rnd(15.0f, 20.0f), 5.0f, 0.20f, 1.0f, L + 2.0f, 0.0f);
    for (int k = 0, n = fxHigh_ ? 52 : 14; k < n; ++k) { // Torn sheet metal, some of it on fire
        const float a = rnd(0.0f, 2.0f * PI), s = rnd(0.35f, 1.0f);
        const bool  burnt = k % 3 == 0;
        add(static_cast<uint8_t>(5 + k % 3), { std::cos(a) * 1.2f, rnd(0.4f, 1.4f), std::sin(a) * 1.6f }, rnd(5.0f, 22.0f), rnd(5.0f, 19.0f), 13.0f, 0.04f, s, rnd(6.0f, 13.0f), k % 5 == 0 ? rnd(1.5f, 3.5f) : 0.0f);
        if (burnt) bits_.back().color = Color{ 46, 42, 40, 255 };
    }
    for (int k = 0, n = fxHigh_ ? 46 : 14; k < n && particles_.size() < 1000; ++k) { // Glass
        const float a = rnd(0.0f, 2.0f * PI), sp = rnd(3.0f, 14.0f);
        AddParticle(ParticleKind::Spark, { at.x, at.y + 1.0f, at.z }, { std::cos(a) * sp, rnd(4.0f, 15.0f), std::sin(a) * sp }, Color{ 196, 226, 240, 255 }, rnd(0.03f, 0.07f), rnd(0.8f, 1.8f), 0.0f);
    }
}

// Slabs, columns and stairs thrown where a building lands
void DeathmatchWorld::ThrowRuins(Vector3 at, Vector3 dir, float spread, int count) {
    auto rnd = [&](float lo, float hi) { return DmRngRange(rngState_, lo, hi); };
    const size_t cap = static_cast<size_t>(fxHigh_ ? kDM.bitsMaxHigh : kDM.bitsMaxLow);
    for (int k = 0; k < count && bits_.size() < cap; ++k) {
        SceneBit b{};
        const float a = rnd(0.0f, 2.0f * PI), sp = rnd(3.0f, 13.0f);
        b.kind   = static_cast<uint8_t>(kBitRuin + k % 5);
        b.size   = rnd(0.45f, 1.05f);
        b.pos    = { at.x + std::cos(a) * spread * rnd(0.1f, 0.8f), at.y + rnd(1.0f, 7.0f), at.z + std::sin(a) * spread * rnd(0.1f, 0.8f) };
        b.vel    = { std::cos(a) * sp + dir.x * 5.0f, rnd(3.0f, 11.0f), std::sin(a) * sp + dir.z * 5.0f };
        b.rot    = { rnd(-1.0f, 1.0f), rnd(0.0f, 6.0f), rnd(-1.0f, 1.0f) };
        b.angVel = { rnd(-2.5f, 2.5f), rnd(-1.5f, 1.5f), rnd(-2.5f, 2.5f) };
        b.groundY = FloorUnder(b.pos); b.rest = 0.16f * b.size; b.life = rnd(9.0f, 16.0f);
        bits_.push_back(b);
    }
}

void DeathmatchWorld::UpdateBits(float dt) {
    for (auto& b : bits_) {
        b.life -= dt; b.hot = std::max(0.0f, b.hot - dt);
        const bool lying = b.pos.y <= b.groundY + b.rest + 0.01f && std::fabs(b.vel.y) < 0.6f;
        const bool wheel = b.kind == kBitFrontWheel || b.kind == kBitRearWheel, still = lying && std::fabs(b.vel.x) + std::fabs(b.vel.z) < 0.15f;
        if (!still) {
            b.vel.y -= 21.0f * dt;
            const Vector3 from = b.pos;
            b.pos = Vector3Add(b.pos, Vector3Scale(b.vel, dt));
            b.rot = Vector3Add(b.rot, Vector3Scale(b.angVel, dt));
            if (city_ && (tick_ + static_cast<uint32_t>(&b - bits_.data())) % 4u == 0u) { // Walls stop them
                const CityArenaSample s = city_->SampleGroundAndWalls({ b.pos.x, b.pos.y, b.pos.z }, 0.25f, std::max(b.groundY, from.y - 1.0f));
                b.groundY = s.groundY;
                if (s.hitWall) { b.pos.x += s.wallPush.x; b.pos.z += s.wallPush.z; b.vel.x *= -0.35f; b.vel.z *= -0.35f; }
            }
            if (b.pos.y < b.groundY + b.rest) {
                b.pos.y = b.groundY + b.rest;
                const float hit = -b.vel.y;
                b.vel.y = hit > 1.6f ? hit * (wheel ? 0.48f : 0.26f) : 0.0f;
                const float keep = wheel ? 0.965f : 0.66f;
                b.vel.x *= keep; b.vel.z *= keep;
                if (hit > 5.0f && b.kind < kBitRuin && particles_.size() < 850 && b.size > 0.9f) for (int k = 0; k < 3; ++k)
                    AddParticle(ParticleKind::Spark, b.pos, { b.vel.x + DmRngRange(rngState_, -3.0f, 3.0f), DmRngRange(rngState_, 1.0f, 4.0f), b.vel.z + DmRngRange(rngState_, -3.0f, 3.0f) }, Color{ 255, 196, 110, 255 }, 0.04f, 0.35f, 0.0f);
                b.angVel = Vector3Scale(b.angVel, 0.55f);
            }
            if (b.pos.y <= b.groundY + b.rest + 0.02f) { // Settles flat; a wheel rolls on, then falls on its side
                const float sp = std::hypot(b.vel.x, b.vel.z), k = std::min(1.0f, 7.0f * dt);
                if (wheel && sp > 1.6f) {
                    b.rot.y += std::remainder(std::atan2(b.vel.x, b.vel.z) - b.rot.y, 2.0f * PI) * k;
                    b.rot.z += (0.0f - b.rot.z) * k; b.rot.x += sp / 0.38f * dt; b.angVel = { 0, 0, 0 };
                    b.vel.x *= 1.0f - 0.35f * dt; b.vel.z *= 1.0f - 0.35f * dt;
                } else {
                    const float lie = wheel ? PI * 0.5f : 0.0f;
                    b.rot.z += std::remainder(lie - b.rot.z, PI) * k;
                    if (!wheel) b.rot.x += std::remainder(0.0f - b.rot.x, PI) * k;
                    if (wheel) b.rest += (0.13f - b.rest) * k;
                    b.vel.x *= 1.0f - std::min(1.0f, 4.0f * dt); b.vel.z *= 1.0f - std::min(1.0f, 4.0f * dt);
                }
            }
        }
        if (b.hot > 0.0f && particles_.size() < 820 && DmRng01(rngState_) < dt * (still ? 7.0f : 26.0f)) {
            if (DmRng(rngState_) & 1u) AddParticle(ParticleKind::Fire, b.pos, { 0.0f, 1.2f, 0.0f }, Color{ 255, 142, 44, 255 }, DmRngRange(rngState_, 0.18f, 0.36f) * (0.6f + b.size), 0.35f, 0.3f);
            else                       AddParticle(ParticleKind::Smoke, b.pos, { 0.0f, 1.6f, 0.0f }, Color{ 40, 38, 38, 170 }, DmRngRange(rngState_, 0.25f, 0.45f), 0.9f, 2.0f);
        }
    }
    // Nobody is blocked: a car pushes away what lies in front of it
    for (const auto& c : cars_) {
        const float sp = std::fabs(c.forwardSpeed);
        if (!c.alive || sp < 2.0f) continue;
        for (auto& b : bits_) {
            const float dx = b.pos.x - c.pos.x, dz = b.pos.z - c.pos.z;
            if (b.size < 0.8f || dx * dx + dz * dz > 5.3f || std::fabs(b.pos.y - c.pos.y) > 2.0f || b.vel.x * b.vel.x + b.vel.z * b.vel.z > sp * sp) continue;
            const float l = std::max(0.3f, std::hypot(dx, dz));
            b.vel    = { c.vel.x * 0.8f + dx / l * 5.0f, 2.0f + 0.10f * sp, c.vel.z * 0.8f + dz / l * 5.0f };
            b.angVel = { DmRngRange(rngState_, -6.0f, 6.0f), DmRngRange(rngState_, -4.0f, 4.0f), DmRngRange(rngState_, -6.0f, 6.0f) };
        }
        for (auto& w : wrecks_) {
            const float dx = w.pos.x - c.pos.x, dz = w.pos.z - c.pos.z;
            if (dx * dx + dz * dz > 11.0f || std::fabs(w.pos.y - c.pos.y) > 2.0f || w.vel.x * w.vel.x + w.vel.z * w.vel.z > sp * sp * 0.5f) continue;
            const float l = std::max(0.3f, std::hypot(dx, dz));
            w.vel  = { c.vel.x * 0.75f + dx / l * 4.0f, 0.0f, c.vel.z * 0.75f + dz / l * 4.0f };
            w.spin = DmRngRange(rngState_, -3.0f, 3.0f);
            EmitSparks({ 0.5f * (w.pos.x + c.pos.x), c.pos.y + 0.6f, 0.5f * (w.pos.z + c.pos.z) }, 10, Color{ 255, 200, 110, 255 });
        }
    }
    bits_.erase(std::remove_if(bits_.begin(), bits_.end(), [](const SceneBit& b) { return b.life <= 0.0f; }), bits_.end());
    for (auto& w : wrecks_) {
        w.life -= dt;
        if (std::fabs(w.vel.x) + std::fabs(w.vel.z) > 0.1f && city_) {
            Vector3 p{ w.pos.x + w.vel.x * dt, w.pos.y, w.pos.z + w.vel.z * dt };
            const CityArenaSample s = city_->SampleGroundAndWalls(p, 1.6f, w.pos.y);
            if (s.hitWall) { p = Vector3Add(p, s.wallPush); w.vel = Vector3Scale(w.vel, -0.3f); }
            w.pos = { p.x, s.groundY, p.z };
            w.vel = Vector3Scale(w.vel, 1.0f - std::min(1.0f, 1.9f * dt));
            w.yaw += w.spin * dt; w.spin *= 1.0f - std::min(1.0f, 1.9f * dt);
        }
        if (w.life > 3.0f && particles_.size() < 760 && DmRng01(rngState_) < dt * (fxHigh_ ? 17.0f : 8.0f)) {
            const Vector3 at{ w.pos.x + DmRngRange(rngState_, -0.8f, 0.8f), w.pos.y + DmRngRange(rngState_, 0.5f, 1.1f), w.pos.z + DmRngRange(rngState_, -1.2f, 1.2f) };
            if (DmRng(rngState_) & 1u) AddParticle(ParticleKind::Fire, at, { 0.0f, DmRngRange(rngState_, 1.4f, 2.8f), 0.0f }, Color{ 255, 142, 44, 255 }, DmRngRange(rngState_, 0.45f, 0.9f) * std::min(1.0f, w.life / 8.0f), 0.6f, 0.3f);
            else                       AddParticle(ParticleKind::Smoke, { at.x, at.y + 0.8f, at.z }, { 0.5f, DmRngRange(rngState_, 3.0f, 4.6f), 0.3f }, Color{ 30, 30, 33, 185 }, 0.8f, 2.2f, 2.6f);
        }
    }
    wrecks_.erase(std::remove_if(wrecks_.begin(), wrecks_.end(), [](const CarWreck& w) { return w.life <= 0.0f; }), wrecks_.end());
}

void DeathmatchWorld::UpdateEffects(float dt) {
    UpdateBits(dt);
    for (auto& tr : tracers_) tr.life -= dt;
    tracers_.erase(std::remove_if(tracers_.begin(), tracers_.end(),
                                  [](const DmTracer& t) { return t.life <= 0.0f; }), tracers_.end());

    for (auto& sw : shockwaves_) {
        sw.life -= dt;
        sw.radius = sw.maxRadius * (1.0f - std::clamp(sw.life / std::max(0.01f, sw.maxLife), 0.0f, 1.0f));
    }
    shockwaves_.erase(std::remove_if(shockwaves_.begin(), shockwaves_.end(),
                                     [](const DmShockwave& s) { return s.life <= 0.0f; }), shockwaves_.end());

    for (auto& db : debris_) {
        db.life -= dt;
        db.vel.y -= 24.0f * dt;
        db.pos = Vector3Add(db.pos, Vector3Scale(db.vel, dt));
        db.rot = Vector3Add(db.rot, Vector3Scale(db.angVel, dt));
        const float floorY = db.groundY + 0.4f;
        if (db.pos.y < floorY) { db.pos.y = floorY; db.vel.y *= -0.32f; db.vel.x *= 0.72f; db.vel.z *= 0.72f; }
    }
    debris_.erase(std::remove_if(debris_.begin(), debris_.end(),
                                 [](const DmDebrisBlock& d) { return d.life <= 0.0f; }), debris_.end());

    for (auto& pt : particles_) {
        pt.life -= dt;
        pt.pos = Vector3Add(pt.pos, Vector3Scale(pt.vel, dt));
        if (pt.kind == ParticleKind::Spark) pt.vel.y -= 18.0f * dt;
        else if (pt.kind == ParticleKind::Casing) {
            pt.vel.y -= 22.0f * dt;
            if (pt.pos.y < pt.groundY + 0.06f) { pt.pos.y = pt.groundY + 0.06f; pt.vel = { pt.vel.x * 0.5f, std::fabs(pt.vel.y) * 0.35f, pt.vel.z * 0.5f }; }
        }
        else                                pt.vel = Vector3Scale(pt.vel, 1.0f - std::min(1.0f, 1.8f * dt));
    }
    particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
                                    [](const Particle& p) { return p.life <= 0.0f; }), particles_.end());

    pickupToast_.timer = std::max(0.0f, pickupToast_.timer - dt);
    for (auto& sm : scorches_) sm.life -= dt;
    scorches_.erase(std::remove_if(scorches_.begin(), scorches_.end(),
                                   [](const ScorchMark& m) { return m.life <= 0.0f; }), scorches_.end());

    for (auto& dp : detachedParts_) {
        dp.life -= dt;
        dp.vel.y -= 20.0f * dt;
        dp.pos = Vector3Add(dp.pos, Vector3Scale(dp.vel, dt));
        dp.pitch += dp.angVel.x * dt;
        dp.yaw   += dp.angVel.y * dt;
        dp.roll  += dp.angVel.z * dt;
        if (dp.pos.y < dp.groundY + 0.2f) {
            dp.pos.y  = dp.groundY + 0.2f;
            dp.vel    = { dp.vel.x * 0.7f, dp.vel.y * -0.4f, dp.vel.z * 0.7f };
            dp.angVel = Vector3Scale(dp.angVel, 0.6f);
        }
    }
    detachedParts_.erase(std::remove_if(detachedParts_.begin(), detachedParts_.end(),
                                        [](const DetachedCarPart& d) { return d.life <= 0.0f; }), detachedParts_.end());
}

// ============================================================================
// Network serialization (host-authoritative)
// ============================================================================

NetCarPacket DeathmatchWorld::BuildCarPacket(int carIdx) const {
    NetCarPacket p{};
    if (carIdx < 0 || carIdx >= static_cast<int>(cars_.size())) return p;
    const DmCar& c = cars_[static_cast<size_t>(carIdx)];
    auto q = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    p.carId   = static_cast<uint8_t>(c.id);
    p.health  = static_cast<uint8_t>(std::lround(c.GetHpFrac() * 100.0f));
    p.simTime = matchTime_;
    p.px = c.pos.x; p.py = c.pos.y; p.pz = c.pos.z;
    p.vx = c.vel.x; p.vy = c.vel.y; p.vz = c.vel.z;
    p.yaw         = c.yaw;
    p.steer       = c.steer;
    p.driftAmount = c.driftAmount;
    p.flags       = static_cast<uint8_t>((c.alive ? 1 : 0) | (c.nitroRamTimer > 0.0f ? 2 : 0) |
                                         (c.empTimer > 0.0f ? 4 : 0) | (c.invulnTimer > 0.0f ? 8 : 0) | (c.nitroOn ? 16 : 0) |
                                         (c.abilityTell > 0.05f ? 32 : 0) | (c.bulldozeTimer > 0.0f ? 64 : 0) | (c.ghostTimer > 0.0f ? 128 : 0));
    p.visDmgFront  = q(c.visDmgFront);
    p.visDmgRear   = q(c.visDmgRear);
    p.visDmgLeft   = q(c.visDmgLeft);
    p.visDmgRight  = q(c.visDmgRight);
    p.visDmgEngine = q(c.visDmgEngine);
    p.visDmgFlags  = static_cast<uint8_t>((c.visFrontDet ? 1 : 0) | (c.visRearDet ? 2 : 0) |
                                          (c.visMirLDet ? 4 : 0) | (c.visMirRDet ? 8 : 0));
    return p;
}

void DeathmatchWorld::ApplyRemoteCarPacket(const NetCarPacket& pkt) {
    if (!isMultiplayer_ || pkt.carId >= cars_.size()) return;
    DmCar& c = cars_[pkt.carId];
    if (!c.isRemoteHuman) return;
    if (!std::isfinite(pkt.px) || !std::isfinite(pkt.py) || !std::isfinite(pkt.pz) || !std::isfinite(pkt.yaw) ||
        !std::isfinite(pkt.vx) || !std::isfinite(pkt.vy) || !std::isfinite(pkt.vz)) return;
    if (pkt.seq != 0 && c.netLastSeq != 0 && static_cast<int16_t>(pkt.seq - c.netLastSeq) < 0) return; // Late packet
    c.netLastSeq = pkt.seq;
    const Vector3 at{ pkt.px, pkt.py, pkt.pz };
    if (c.netIgnoreTimer > 0.0f && Vector3Distance(at, c.pos) > 30.0f) return; // Still describes the old wreck
    if (!c.alive || (pkt.flags & 1) == 0) return;                              // Death and respawn come from events only
    c.netHasTarget = true;
    c.netTargetPos = at;
    c.netTargetVel = { pkt.vx, pkt.vy, pkt.vz };
    c.netTargetYaw = pkt.yaw;
    c.steer        = std::clamp(pkt.steer, -1.0f, 1.0f);
    c.driftAmount  = std::clamp(pkt.driftAmount, 0.0f, 1.0f);
    c.nitroOn      = (pkt.flags & 16) != 0;
    if ((pkt.flags & 64) && c.archetype == DmArchetype::Juggernaut && (!isHost_ || c.bulldozeTimer > 0.0f)) c.bulldozeTimer = std::max(c.bulldozeTimer, 0.3f);
    if (isHost_) return; // Health, damage and states are owned by the host
    c.abilityTell = (pkt.flags & 32) ? 0.5f : 0.0f;
    c.hp = c.maxHp * static_cast<float>(pkt.health) / 100.0f;
    if ((pkt.flags & 2) && c.nitroRamTimer <= 0.0f) c.nitroRamTimer = 0.3f;
    if ((pkt.flags & 4) && c.empTimer <= 0.0f)      c.empTimer      = 0.3f;
    c.ghostTimer   = (pkt.flags & 128) ? std::max(c.ghostTimer, 0.3f) : 0.0f;
    c.invulnTimer  = (pkt.flags & 8) ? std::max(c.invulnTimer, 0.3f) : 0.0f;
    c.visDmgFront  = pkt.visDmgFront  / 255.0f;
    c.visDmgRear   = pkt.visDmgRear   / 255.0f;
    c.visDmgLeft   = pkt.visDmgLeft   / 255.0f;
    c.visDmgRight  = pkt.visDmgRight  / 255.0f;
    c.visDmgEngine = pkt.visDmgEngine / 255.0f;
    c.visFrontDet  = (pkt.visDmgFlags & 1) != 0;
    c.visRearDet   = (pkt.visDmgFlags & 2) != 0;
    c.visMirLDet   = (pkt.visDmgFlags & 4) != 0;
    c.visMirRDet   = (pkt.visDmgFlags & 8) != 0;
}

void DeathmatchWorld::ApplyRemoteDmFire(const NetDmFirePacket& pkt, CityArena& arena) {
    if (!isMultiplayer_ || matchOver_ || pkt.shooterId >= cars_.size() || pkt.weaponKind > kFireHorn) return;
    DmCar& shooter = cars_[pkt.shooterId];
    if (!shooter.isRemoteHuman || !shooter.alive) return;
    if (pkt.weaponKind == kFireHorn) { Honk(shooter, false); return; }
    if (!std::isfinite(pkt.px) || !std::isfinite(pkt.py) || !std::isfinite(pkt.pz) ||
        !std::isfinite(pkt.dx) || !std::isfinite(pkt.dy) || !std::isfinite(pkt.dz)) return;
    remoteShot_ = &pkt;
    if (pkt.weaponKind == 0) {
        FireGatling(shooter, arena, false);
    } else if (pkt.weaponKind == 7) {
        if (!isHost_ || shooter.flaresCooldown < 0.5f) shooter.flaresCooldown = 0.0f;
        DeployFlares(shooter, false);
    } else if (pkt.weaponKind == 8) { // Harpoon: the host decides
        if (isHost_ && shooter.archetype == DmArchetype::ArmoredMuscle && AbilityReady(shooter) && pkt.lockedTarget < cars_.size() && pkt.lockedTarget != pkt.shooterId) {
            DmCar& v = cars_[pkt.lockedTarget];
            if (v.alive && v.ccImmune <= 0.0f && v.invulnTimer <= 0.0f && v.hookedBy < 0 && Vector3Distance(v.pos, shooter.pos) < kDM.hookRange * 1.35f) AttachHook(shooter, v);
        }
    } else if (pkt.weaponKind == 9) { // Bulldozer
        const int idx = pkt.lockedTarget + 256 * pkt.flags;
        if (shooter.archetype != DmArchetype::Juggernaut || idx >= static_cast<int>(arena.GetBuildings().size())) { remoteShot_ = nullptr; return; }
        const CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(idx)];
        const bool ready = shooter.bulldozeTimer > 0.0f || shooter.abilityCd < 1.0f;
        if (b.state == CityBuildingState::Intact && (!isHost_ || (ready && b.height < kDM.buildingTallThreshH && b.DistanceTo(shooter.pos.x, shooter.pos.z) < 22.0f))) {
            if (shooter.bulldozeTimer <= 0.0f) { StartAbilityCooldown(shooter); shooter.bulldozeTimer = kDM.bulldozeSec; }
            BreachBuilding(shooter, idx, arena);
        }
    } else {
        const auto wk = FiredWeapon(pkt.weaponKind);
        const bool owned = (shooter.secondaryWeapon == wk && shooter.secondaryAmmo > 0);
        if (!isHost_ && !owned) { shooter.secondaryWeapon = wk; shooter.secondaryAmmo = 1; }
        if (!isHost_ || (owned && shooter.secondaryCd < 0.25f)) {
            shooter.secondaryCd     = 0.0f;
            shooter.missileLockId   = (pkt.lockedTarget < cars_.size()) ? static_cast<int>(pkt.lockedTarget) : -1;
            shooter.missileLockProg = (shooter.missileLockId >= 0) ? 1.0f : 0.0f;
            FireSecondary(shooter, arena, false);
        }
    }
    remoteShot_ = nullptr;
}

void DeathmatchWorld::ApplyHostDmEvent(const NetDmEventPacket& ev, CityArena& arena) {
    if (!isMultiplayer_ || isHost_) return;
    const Vector3 at{ ev.px, ev.py, ev.pz };
    if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z)) return;
    switch (static_cast<DmNetEventKind>(ev.kind)) {
        case DmNetEventKind::HitConfirm: {
            if (ev.victimId >= cars_.size()) break;
            DmCar& v = cars_[ev.victimId];
            if (!v.alive) break;
            v.hp = std::clamp(static_cast<float>(ev.targetId), 1.0f, v.maxHp);
            if (ev.actorId == localPlayerIdx_ && ev.victimId != localPlayerIdx_) hitMarkerTimer_ = 0.12f;
            if (ev.weaponId == kWeaponSlam) {
                audioEvents_.slam.Add(v.pos);
                if (ev.actorId == localPlayerIdx_) PushAnnouncer("PLAQUAGE !", "-" + std::to_string(static_cast<int>(ev.points)) + " PV", Color{ 255, 150, 72, 255 }, 1.1f);
            }
            if (!v.isPlayer) break;
            if (ev.points > 0 && ev.actorId != 255) {
                PresentPlayerHit(ev.actorId, static_cast<float>(ev.points), ev.weaponId == static_cast<uint8_t>(DmWeaponKind::None));
            }
            v.impulse.x += at.x;
            v.impulse.z += at.z;
            if (ev.weaponId == static_cast<uint8_t>(DmWeaponKind::Emp)) v.empTimer = kDM.empDuration;
            Vector3 dir = Vector3Negate(v.GetForward());
            if (ev.actorId < cars_.size()) dir = SafeDir(Vector3Subtract(v.pos, cars_[ev.actorId].pos), dir);
            ApplyVisualHit(v, ev.points >= 40 ? 0.45f : std::min(0.2f, 0.005f * static_cast<float>(ev.points)), dir);
            break;
        }
        case DmNetEventKind::CarExploded:
            if (ev.victimId >= cars_.size() || !cars_[ev.victimId].alive) break;
            cars_[ev.victimId].respawnTimer = kDM.respawnDelay;
            cars_[ev.victimId].pos = at;
            PresentCarExplosion(ev);
            break;
        case DmNetEventKind::Respawn:
            if (ev.actorId >= cars_.size()) break;
            RespawnCarAt(cars_[ev.actorId], at, static_cast<float>(ev.targetId) / 1000.0f);
            cars_[ev.actorId].netHasTarget   = false;
            cars_[ev.actorId].netIgnoreTimer = 1.0f;
            break;
        case DmNetEventKind::BuildingCollapsed:
            arena.StartCollapse(ev.targetId, (ev.actorId == 255) ? -1 : static_cast<int>(ev.actorId), { std::sin(at.y), std::cos(at.y) }, ev.flags, std::clamp(static_cast<float>(ev.points) * 0.001f, 0.0f, kDM.trembleMaxSec));
            break;
        case DmNetEventKind::CraneDrop:
            DropCrane(ev.targetId, (ev.actorId < cars_.size()) ? static_cast<int>(ev.actorId) : -1, at.x, arena);
            break;
        case DmNetEventKind::TankerExploded:
            if (ev.targetId >= 0 && ev.targetId < static_cast<int>(traffic_.size()) && traffic_[static_cast<size_t>(ev.targetId)].isTanker) {
                DmTrafficUnit& u = traffic_[static_cast<size_t>(ev.targetId)];
                u.pos = at;
                ExplodeTanker(u, (ev.actorId < cars_.size()) ? static_cast<int>(ev.actorId) : -1, arena);
            }
            break;
        case DmNetEventKind::PropExploded:
            if (ev.targetId >= 0 && ev.targetId < static_cast<int>(arena.GetExplosiveProps().size()) &&
                arena.GetExplosiveProps()[static_cast<size_t>(ev.targetId)].state != ExplosivePropState::Exploded) {
                ExplodeProp(arena, ev.targetId);
            }
            break;
        case DmNetEventKind::MineExploded:
            for (auto& m : mines_) {
                if (m.active && Vector3Distance(m.pos, at) < 4.0f) { DetonateMine(m, arena, -1); break; }
            }
            break;
        case DmNetEventKind::PickupTaken: {
            if (ev.actorId >= cars_.size()) break;
            DmCar& c = cars_[ev.actorId];
            for (auto& pd : arena.GetPads()) {
                if (pd.id != ev.targetId) continue;
                pd.cooldown = pd.maxCd;
                if (pd.kind == CityPadKind::Weapon && ev.victimId >= 1 && ev.victimId < kDmWeaponKindCount && !IsSuperWeapon(static_cast<DmWeaponKind>(ev.victimId))) pd.weapon = static_cast<DmWeaponKind>(ev.victimId);
                if (pd.kind == CityPadKind::Repair) { RepairBodywork(c); c.gatlingHeat = 0.0f; c.overheatTimer = 0.0f; }
            }
            if (ev.targetId == kPickupWreckOrb || ev.targetId == kPickupWeaponDrop) {
                for (auto& orb : wreckOrbs_) if ((orb.weapon != DmWeaponKind::None) == (ev.targetId == kPickupWeaponDrop) && Vector3Distance(orb.pos, at) < 6.0f) { orb.active = false; break; }
            }
            // Only weapon pickups touch the ammo: a heal must not refund shots still in flight
            const bool weaponPickup = ev.targetId == kPickupOrbital || ev.targetId == kPickupWeaponDrop ||
                (ev.targetId >= 0 && ev.targetId < kDM.weaponPadCount);
            if (weaponPickup && ev.weaponId < kDmWeaponKindCount) {
                c.secondaryWeapon = static_cast<DmWeaponKind>(ev.weaponId);
                c.secondaryAmmo   = ev.flags;
                c.missileLockId   = -1;
                c.missileLockProg = 0.0f;
            }
            const float before = c.hp;
            c.hp = std::clamp(static_cast<float>(ev.points), 1.0f, c.maxHp);
            PresentPickup(c, ev.targetId, c.hp - before);
            break;
        }
        case DmNetEventKind::CarFlipped:
            if (ev.actorId < cars_.size() && ev.victimId < cars_.size() && cars_[ev.victimId].alive) FlipCar(cars_[ev.victimId], cars_[ev.actorId], arena);
            break;
        case DmNetEventKind::CarHooked:
            if (ev.actorId < cars_.size() && ev.victimId < cars_.size() && ev.actorId != ev.victimId) AttachHook(cars_[ev.actorId], cars_[ev.victimId]);
            break;
        case DmNetEventKind::CarsSwapped: { // One event for each car, the one who asked for it first
            if (ev.actorId >= cars_.size() || ev.victimId >= cars_.size() || ev.actorId == ev.victimId) break;
            DmCar& a = cars_[ev.actorId]; DmCar& b = cars_[ev.victimId];
            if (ev.flags == 0) PresentSwap(a, b);
            PlaceSwapped(ev.flags == 0 ? a : b, at, static_cast<float>(ev.targetId) / 1000.0f, static_cast<float>(ev.points) * 0.01f);
            break;
        }
        case DmNetEventKind::StrikeZone:
            AddStrikeZone(ev.actorId < cars_.size() ? static_cast<int>(ev.actorId) : -1, ev.targetId, at, static_cast<float>(ev.points) * 0.001f);
            break;
        case DmNetEventKind::PotatoMoved:
            if (ev.victimId >= cars_.size() || !cars_[ev.victimId].alive) break;
            if (ev.targetId <= 0) PotatoBlastFx(cars_[ev.victimId]);
            else GivePotato(cars_[ev.victimId], ev.actorId < cars_.size() ? static_cast<int>(ev.actorId) : -1, ev.assistId < cars_.size() ? static_cast<int>(ev.assistId) : -1, static_cast<float>(ev.targetId) * 0.001f);
            break;
        case DmNetEventKind::VortexOpened:
            OpenVortex(ev.actorId < cars_.size() ? static_cast<int>(ev.actorId) : -1, at);
            break;
        case DmNetEventKind::MortarShell: ApplyMortarEvent(ev); break;
        case DmNetEventKind::CityEventStart:
            if (ev.targetId < 0 || ev.targetId > static_cast<int>(DmCityEvent::TankerLoot)) break;
            StartCityEvent(static_cast<DmCityEvent>(ev.targetId), at);
            if (ev.targetId == static_cast<int>(DmCityEvent::ConvoyLoot) && ev.actorId == localPlayerIdx_) PushAnnouncer("CONVOI PILLE !", "RAMASSEZ LA FRAPPE ORBITALE", Color{ 255, 214, 52, 255 }, 2.4f);
            if (ev.targetId == static_cast<int>(DmCityEvent::TankerLoot) && ev.actorId == localPlayerIdx_) PushAnnouncer("CITERNE EN OR PILLEE !", "RAMASSEZ LA FRAPPE ORBITALE", Color{ 255, 214, 52, 255 }, 2.4f);
            break;
        case DmNetEventKind::OvertimeStart:  if (!overtimeActive_) StartOvertime(arena); break;
        case DmNetEventKind::MatchEnd:
            otWinnerId_ = (ev.actorId < cars_.size()) ? static_cast<int>(ev.actorId) : -1;
            FinishMatch();
            break;
        default: break;
    }
}

NetDmScoreSyncPacket DeathmatchWorld::BuildDmScoreSync() const {
    NetDmScoreSyncPacket s{};
    auto u8 = [](int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); };
    s.timeRemaining  = timeRemaining_;
    s.overtimeRadius = overtimeRadius_;
    s.countdown      = countdown_;
    s.mostWantedId   = (mostWantedId_ >= 0) ? static_cast<uint8_t>(mostWantedId_) : 255;
    s.overtimeActive = overtimeActive_ ? 1 : 0;
    s.blackoutActive = (blackoutTimer_ > 0.0f) ? 1 : 0;
    s.skyClock       = skyClock_;
    s.entryCount     = static_cast<uint8_t>(std::min<size_t>(12, cars_.size()));
    for (int i = 0; i < s.entryCount; ++i) {
        const auto& c = cars_[static_cast<size_t>(i)];
        auto& e = s.entries[i];
        e.carId      = static_cast<uint8_t>(c.id);
        e.hp         = u8(static_cast<int>(std::ceil(c.hp)));
        e.kills      = u8(c.kills);
        e.deaths     = u8(c.deaths);
        e.assists    = u8(c.assists);
        e.flags      = static_cast<uint8_t>((c.alive ? 1 : 0) | (c.mostWanted ? 2 : 0));
        e.score      = static_cast<int16_t>(std::clamp(c.score, -30000, 30000));
        e.streak     = u8(c.killStreak);
        e.bestStreak = u8(c.bestStreak);
        e.buildings  = u8(c.buildingsCollapsed);
        e.ramKills   = u8(c.ramKills);
        e.mineKills  = u8(c.mineKills);
        e.trafficKills = u8(c.trafficKills);
    }
    return s;
}

void DeathmatchWorld::ApplyHostDmScoreSync(const NetDmScoreSyncPacket& sync) {
    if (!isMultiplayer_ || isHost_) return;
    if (countdown_ > 0.0f && std::isfinite(sync.countdown)) { // The host gives the start
        const float left = std::clamp(sync.countdown, 0.0f, kDM.countdownSec);
        countdownHold_   = left >= kDM.countdownSec;
        if (!countdownHold_ && std::fabs(left - countdown_) > 0.12f) countdown_ = std::max(0.001f, left);
    }
    if (std::isfinite(sync.timeRemaining)) timeRemaining_ = std::max(0.0f, sync.timeRemaining);
    if (std::isfinite(sync.skyClock) && std::fabs(sync.skyClock - skyClock_) > 0.75f) skyClock_ = std::clamp(sync.skyClock, 0.0f, 1.0e6f);
    mostWantedId_ = (sync.mostWantedId < cars_.size()) ? static_cast<int>(sync.mostWantedId) : -1;
    for (int i = 0; i < std::min<int>(12, sync.entryCount); ++i) {
        const auto& e = sync.entries[i];
        if (e.carId >= cars_.size()) continue;
        DmCar& c = cars_[e.carId];
        if (c.alive && (e.flags & 1)) c.hp = std::clamp(static_cast<float>(e.hp), 1.0f, c.maxHp);
        c.kills              = e.kills;
        c.deaths             = e.deaths;
        c.assists            = e.assists;
        c.mostWanted         = (e.flags & 2) != 0;
        c.score              = e.score;
        c.killStreak         = e.streak;
        c.bestStreak         = e.bestStreak;
        c.buildingsCollapsed = e.buildings;
        c.ramKills           = e.ramKills;
        c.mineKills          = e.mineKills;
        c.trafficKills       = e.trafficKills;
    }
    UpdateStandingsAndMostWanted();
    if (matchOver_) ComputeAwards(); // Final statistics may arrive just after the end signal
}

NetDmTrafficPacket DeathmatchWorld::BuildTrafficPacket() const {
    NetDmTrafficPacket p{};
    p.count = static_cast<uint8_t>(std::min<size_t>(kDmTrafficMax, traffic_.size()));
    for (int i = 0; i < p.count; ++i) {
        const auto& u = traffic_[static_cast<size_t>(i)];
        if (u.alive) p.aliveMask |= 1u << i;
        p.x[i] = u.pos.x;
        p.z[i] = u.pos.z;
    }
    return p;
}

void DeathmatchWorld::ApplyTrafficPacket(const NetDmTrafficPacket& pkt) {
    if (!isMultiplayer_ || isHost_) return;
    for (int i = 0; i < std::min<int>(pkt.count, static_cast<int>(std::min<size_t>(kDmTrafficMax, traffic_.size()))); ++i) {
        DmTrafficUnit& u = traffic_[static_cast<size_t>(i)];
        if (!std::isfinite(pkt.x[i]) || !std::isfinite(pkt.z[i])) continue;
        const bool alive = (pkt.aliveMask & (1u << i)) != 0;
        const Vector3 at{ pkt.x[i], (city_ ? city_->TerrainY(pkt.x[i], pkt.z[i]) : 0.0f) + (u.isDrone ? kDM.droneHeightY : 0.0f), pkt.z[i] };
        if (u.isTanker) { // It comes, explodes on its own event, or simply drives away
            if (!alive) { u.alive = false; continue; }
            if (!u.alive && u.respawnTimer > 0.0f) continue; // Late packet, just after the explosion
        }
        if (u.convoy) { // Its explosion has its own event; otherwise the whole convoy drives away
            const size_t truck = static_cast<size_t>(i - u.convoy + 2);
            const bool   whole = truck < static_cast<size_t>(kDmTrafficMax) && (pkt.aliveMask & (1u << truck)) != 0;
            if (alive && !u.alive && convoyLife_ > 0.0f) continue; // Late packet, just after the explosion
            if (!alive && (u.convoy == 2 || !whole)) { u.alive = false; continue; }
        }
        if (u.alive && !alive) DestroyTrafficUnit(u, -1);
        if (!u.alive && alive) {
            u.alive = true; u.hp = u.maxHp; u.pos = at;
            if (u.isTanker && !u.carrier) { // The golden one is announced by its event
                audioEvents_.tankerCall = true;
                PushAnnouncer("CITERNE FOLLE !", "FAITES-LA SAUTER AU BON ENDROIT", Color{ 255, 138, 32, 255 }, 3.0f);
            }
        }
        u.netHasTarget = true;
        u.netTargetPos = at;
    }
}

void DeathmatchWorld::ConsumeOutgoingDmFires(std::vector<NetDmFirePacket>& outFires) {
    outFires.insert(outFires.end(), outgoingFires_.begin(), outgoingFires_.end());
    outgoingFires_.clear();
}

void DeathmatchWorld::ConsumeOutgoingDmEvents(std::vector<NetDmEventPacket>& outEvents) {
    outEvents.insert(outEvents.end(), outgoingEvents_.begin(), outgoingEvents_.end());
    outgoingEvents_.clear();
}

} // namespace game
