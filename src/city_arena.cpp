#include "city_arena.h"
#include "city_mesh.h"
#include "city_plan.h"
#include "raymath.h"

#include <functional>
#include <queue>

namespace game {

namespace {

const Color kNeonPalette[5] = {
    Color{   0, 240, 255, 255 }, // Cyan
    Color{ 255,  42, 180, 255 }, // Magenta
    Color{ 255, 195,  36, 255 }, // Amber Gold
    Color{ 165,  72, 255, 255 }, // Neon Violet
    Color{  48, 255, 160, 255 }  // Cyber Mint
};

inline float SmoothStep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float RampHeightAt(const CityRamp& rm, float t) {
    return rm.startPos.y + (rm.endPos.y - rm.startPos.y) * t;
}

// Separating axis test between two oriented buildings, keeping a gap between them
bool BuildingsOverlap(const CityBuilding& a, const CityBuilding& b, float gap) {
    const float reach = std::hypot(a.halfW, a.halfD) + std::hypot(b.halfW, b.halfD) + gap;
    if (std::fabs(a.center.x - b.center.x) > reach || std::fabs(a.center.z - b.center.z) > reach) return false;
    for (const CityBuilding* s : { &a, &b }) {
        const CityBuilding* o = (s == &a) ? &b : &a;
        const Vector2 c = s->ToLocal(o->center.x, o->center.z);
        const float cs = std::fabs(std::cos(a.yaw - b.yaw)), sn = std::fabs(std::sin(a.yaw - b.yaw));
        if (std::fabs(c.x) > s->halfW + o->halfW * cs + o->halfD * sn + gap) return false;
        if (std::fabs(c.y) > s->halfD + o->halfW * sn + o->halfD * cs + gap) return false;
    }
    return true;
}
inline bool PushOutCircleAABB2D(float px, float pz, float r, float minX, float maxX, float minZ, float maxZ,
                                Vector3& outPush) {
    float cx = std::clamp(px, minX, maxX);
    float cz = std::clamp(pz, minZ, maxZ);
    float dx = px - cx;
    float dz = pz - cz;
    float dSq = dx * dx + dz * dz;
    if (dSq >= r * r) return false;
    if (dSq > 1e-6f) {
        float d = std::sqrt(dSq);
        float pen = r - d;
        outPush = { (dx / d) * pen, 0.0f, (dz / d) * pen };
        return true;
    }
    // Center is inside the box: push out along nearest face
    float dLeft   = px - minX;
    float dRight  = maxX - px;
    float dBottom = pz - minZ;
    float dTop    = maxZ - pz;
    float m = std::min({ dLeft, dRight, dBottom, dTop });
    if (m == dLeft)       outPush = { -(dLeft + r), 0.0f, 0.0f };
    else if (m == dRight) outPush = {  (dRight + r), 0.0f, 0.0f };
    else if (m == dBottom)outPush = { 0.0f, 0.0f, -(dBottom + r) };
    else                  outPush = { 0.0f, 0.0f,  (dTop + r) };
    return true;
}

inline bool RayAABB(Vector3 ro, Vector3 rd, float maxT,
                    Vector3 bMin, Vector3 bMax, float& outT) {
    float tmin = 0.0f;
    float tmax = maxT;
    auto slab = [&](float o, float d, float lo, float hi) -> bool {
        if (std::fabs(d) < 1e-6f) return (o >= lo && o <= hi);
        float inv = 1.0f / d;
        float t1 = (lo - o) * inv;
        float t2 = (hi - o) * inv;
        if (t1 > t2) std::swap(t1, t2);
        tmin = std::max(tmin, t1);
        tmax = std::min(tmax, t2);
        return tmax >= tmin;
    };
    if (!slab(ro.x, rd.x, bMin.x, bMax.x)) return false;
    if (!slab(ro.y, rd.y, bMin.y, bMax.y)) return false;
    if (!slab(ro.z, rd.z, bMin.z, bMax.z)) return false;
    outT = tmin;
    return true;
}

} // namespace

float CityArena::BlockCenterCoord(int blockIdx) {
    // Blocks 0..8 centered at -480, -360, -240, -120, 0, +120, +240, +360, +480
    return (static_cast<float>(blockIdx) - 4.0f) * kDM.blockSize;
}

float CityArena::AvenueCenterCoord(int aveIdx) {
    // Avenues between blocks: 0..7 at -420, -300, -180, -60, +60, +180, +300, +420
    return (static_cast<float>(aveIdx) - 3.5f) * kDM.blockSize;
}

bool CityArena::IsPlazaBlock(int bx, int bz) const {
    for (const auto& p : plazas_) if (p[0] == bx && p[1] == bz) return true;
    return false;
}

Vector3 CityArena::GetPlazaCenter(int idx) const {
    const Vector2 p = PlazaPlan(std::clamp(idx, 0, 2));
    return ToWorld(p.x, p.y);
}

// ============================================================================
// Plan <-> world
// ============================================================================

Vector2 CityArena::Displace(float u, float v) const {
    Vector2 d{ amp1_ * std::sin(v * freq1_ + phase_[0] + u * 0.0011f) + amp2_ * std::sin(v * freq2_ + phase_[1] - u * 0.0017f),
               amp1_ * std::sin(u * freq1_ + phase_[2] + v * 0.0011f) + amp2_ * std::sin(u * freq2_ + phase_[3] - v * 0.0017f) };
    // The ring road and the outskirts swell here and shrink there; the heart of the city keeps its shape
    const float out = SmoothStep(-190.0f, 0.0f, RingDist(u, v));
    if (out > 0.0f) {
        const float a = std::atan2(v, u), push = out * (bend_[0] * std::sin(2.0f * a + bendPhase_[0]) + bend_[1] * std::sin(3.0f * a + bendPhase_[1]) + bend_[2] * std::sin(5.0f * a + bendPhase_[2]));
        d.x += push * std::cos(a); d.y += push * std::sin(a);
    }
    return d;
}

// Outline of the city: a general shape, then bays and headlands, drawn again for each city
void CityArena::DrawEdge() {
    std::fill(std::begin(edgeIn_), std::end(edgeIn_), 0.0f);
    std::fill(std::begin(bend_), std::end(bend_), 0.0f);
    if (straight_) return;
    uint32_t rng = seed_ * 2971215073u + 0x2C1B3C6Du;
    if (rng == 0u) rng = 1u;
    for (int k = 0; k < 3; ++k) { bend_[k] = kDM.cityEdgeBend[k] * RngRange(rng, 0.45f, 1.0f); bendPhase_[k] = RngRange(rng, 0.0f, 2.0f * PI); }
    const float lobes = 1.0f + static_cast<float>(RngNext(rng) % 3u), turn = RngRange(rng, 0.0f, 2.0f * PI), wide = RngRange(rng, 0.22f, 0.42f);
    for (int i = 0; i < kEdgeKnots; ++i) {
        const float a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(kEdgeKnots);
        edgeIn_[i] = 0.46f + wide * std::sin(lobes * a + turn) + RngRange(rng, -0.30f, 0.30f);
    }
    const int marks = 5 + static_cast<int>(RngNext(rng) % 4u); // Alternately a deep bay and a headland
    for (int m = 0; m < marks; ++m) {
        const int at = static_cast<int>(RngNext(rng) % static_cast<uint32_t>(kEdgeKnots)), n = 1 + static_cast<int>(RngNext(rng) % 2u);
        for (int k = 0; k < n; ++k) edgeIn_[(at + k) % kEdgeKnots] = (m & 1) ? 0.0f : 1.0f;
    }
    for (int i = 0; i < kEdgeKnots; ++i) {
        const float a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(kEdgeKnots);
        float open = 1.0f; // The beach and the quay keep their full width
        if (city_ == DmCity::Miami)    open = std::fabs(std::remainder(a, 2.0f * PI));
        if (city_ == DmCity::HongKong) open = std::fabs(std::remainder(a - PI * 0.5f, 2.0f * PI));
        if (city_ == DmCity::Miami || city_ == DmCity::HongKong) open = SmoothStep(1.02f, 1.24f, open);
        edgeIn_[i] = std::clamp(edgeIn_[i], 0.0f, 1.0f) * kDM.cityEdgeInset * open;
    }
}

float CityArena::LimitField(float u, float v) const {
    const float full = RoundSquareDist(u, v, kDM.arenaHalfExtent, kLimitCorner);
    if (straight_) return full;
    const float at = std::atan2(v, u) / (2.0f * PI) + 1.0f, x = (at - std::floor(at)) * static_cast<float>(kEdgeKnots);
    const int   i = static_cast<int>(x) % kEdgeKnots;
    const float t = x - std::floor(x), k = t * t * (3.0f - 2.0f * t), in = edgeIn_[i] + (edgeIn_[(i + 1) % kEdgeKnots] - edgeIn_[i]) * k;
    return std::min(full + in, RoundSquareDist(u, v, kEdgeCore, 40.0f));
}

float CityArena::LimitDist(float u, float v) const {
    const float d = RoundSquareDist(u, v, kDM.arenaHalfExtent, kLimitCorner);
    if (straight_ || d < -kDM.cityEdgeInset - 60.0f) return d;
    const float f = LimitField(u, v), gu = LimitField(u + 0.5f, v) - LimitField(u - 0.5f, v), gv = LimitField(u, v + 0.5f) - LimitField(u, v - 0.5f);
    return f / std::max(1.0f, std::hypot(gu, gv)); // The sides of a bay lie at an angle: back to metres
}

Vector2 CityArena::LimitNormal(float u, float v) const {
    if (straight_) return RoundSquareNormal(u, v, kDM.arenaHalfExtent, kLimitCorner);
    const float gu = LimitField(u + 0.5f, v) - LimitField(u - 0.5f, v), gv = LimitField(u, v + 0.5f) - LimitField(u, v - 0.5f), l = std::max(0.001f, std::hypot(gu, gv));
    return { gu / l, gv / l };
}

std::vector<Vector4> CityArena::LimitLoop(float step) const {
    std::vector<Vector4> out;
    const int n = static_cast<int>(3700.0f / step);
    for (int i = 0; i < n; ++i) {
        const float a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(n), cu = std::cos(a), cv = std::sin(a);
        float lo = 400.0f, hi = 800.0f; // Seen from the centre, the limit is met only once
        for (int k = 0; k < 18; ++k) { const float mid = 0.5f * (lo + hi); (LimitField(cu * mid, cv * mid) < 0.0f ? lo : hi) = mid; }
        const Vector2 m = LimitNormal(cu * lo, cv * lo);
        out.push_back({ cu * lo, cv * lo, m.x, m.y });
    }
    return out;
}

float CityArena::HillY(float x, float z) const {
    if (hill_ <= 0.0f) return 0.0f;
    const Relief& r = relief_;
    float h = r.slope * (1.0f - SmoothStep(-460.0f, 330.0f, x * r.dirX + z * r.dirZ))
            + r.wave * std::sin(x / r.waveL + phase_[0]) * std::cos(z / (r.waveL * 1.107f) + phase_[1])
            + r.ripple * std::sin((x + z) / r.rippleL + phase_[2]);
    for (int k = 0; k < r.peaks; ++k) {
        const float dx = x - r.px[k], dz = z - r.pz[k];
        h += r.ph[k] * std::exp(-(dx * dx + dz * dz) / (2.0f * r.ps[k] * r.ps[k]));
    }
    if (city_ == DmCity::HongKong) h *= 1.0f - SmoothStep(270.0f, 385.0f, z); // Flat harbour front
    return hill_ * h;
}

void CityArena::SetupTransform() {
    straight_ = (city_ == DmCity::TestGrid);
    amp1_ = amp2_ = freq1_ = freq2_ = hill_ = 0.0f;
    shift_ = { 0, 0 };
    if (city_ == DmCity::Neon)     { amp1_ = 26.0f; freq1_ = 1.0f / 102.0f; amp2_ = 5.0f; freq2_ = 1.0f / 47.0f; }
    if (city_ == DmCity::Miami)    { amp1_ = 20.0f; freq1_ = 1.0f / 135.0f; amp2_ = 3.0f; freq2_ = 1.0f / 60.0f; }
    if (city_ == DmCity::HongKong) { amp1_ = 27.0f; freq1_ = 1.0f / 96.0f;  amp2_ = 6.5f; freq2_ = 1.0f / 42.0f; hill_ = 1.0f; }
    uint32_t rng = seed_ * 747796405u + 2891336453u;
    if (rng == 0u) rng = 1u;
    for (float& p : phase_) p = RngRange(rng, 0.0f, 2.0f * PI);
    DrawEdge();
    relief_ = Relief{};
    if (!straight_) {
        uint32_t shape = seed_ * 3266489917u + 0x7F4A7C15u; // Own draw: bends and hills
        if (shape == 0u) shape = 1u;
        const float longer = RngRange(shape, 1.0f, 1.55f), strength = RngRange(shape, 0.72f, 1.0f) * std::min(longer, 1.12f);
        freq1_ /= longer; amp1_ *= strength; amp2_ *= RngRange(shape, 0.55f, 1.0f); // Never tighter than the bends the cars were tuned for
        const float kind = Rng01(shape), chance = Rng01(shape);
        if (city_ == DmCity::Neon && chance < kDM.neonHillChance) hill_ = 1.0f;
        if (hill_ > 0.0f) {
            Relief& r = relief_;
            const float dir = RngRange(shape, 0.0f, 2.0f * PI);
            if (city_ == DmCity::Neon) { r.dirX = std::sin(dir); r.dirZ = std::cos(dir); }
            r.slope   = RngRange(shape, 4.0f, 17.0f);
            r.wave    = kind < 0.40f ? RngRange(shape, 6.0f, 9.0f) : RngRange(shape, 1.0f, 4.0f);
            r.waveL   = RngRange(shape, 100.0f, 150.0f);
            r.ripple  = RngRange(shape, 1.0f, 3.6f);
            r.rippleL = RngRange(shape, 78.0f, 110.0f);
            r.peaks   = kind < 0.40f ? 0 : (kind < 0.72f ? 1 : 3); // Waves, one big hill, or several
            for (int k = 0; k < 3; ++k) {
                const float a = RngRange(shape, 0.0f, 2.0f * PI), d = RngRange(shape, 60.0f, 330.0f);
                r.px[k] = std::cos(a) * d; r.pz[k] = std::sin(a) * d - (city_ == DmCity::HongKong ? 90.0f : 0.0f);
                r.ph[k] = r.peaks == 1 ? RngRange(shape, 18.0f, 27.0f) : RngRange(shape, 9.0f, 16.0f) * (k == 1 ? -1.0f : 1.0f);
                r.ps[k] = r.peaks == 1 ? RngRange(shape, 105.0f, 150.0f) : RngRange(shape, 75.0f, 105.0f);
            }
            float steep = 0.001f; // The whole relief is lowered when a street would be too steep
            for (float x = -560.0f; x <= 560.0f; x += 14.0f) for (float z = -560.0f; z <= 560.0f; z += 14.0f)
                steep = std::max(steep, std::hypot(HillY(x + 3.0f, z) - HillY(x - 3.0f, z), HillY(x, z + 3.0f) - HillY(x, z - 3.0f)) / 6.0f);
            hill_ = std::min(1.0f, kDM.hillMaxGrade / steep);
        }
    }
    shift_ = Displace(0.0f, 0.0f); // The central plaza stays at the origin

    map_.clear();
    mapDim_ = 0;
    if (straight_) return;
    constexpr float kStep = 4.0f, kHalf = 660.0f;
    mapDim_ = static_cast<int>(2.0f * kHalf / kStep) + 1;
    map_.resize(static_cast<size_t>(mapDim_ * mapDim_));
    for (int iz = 0; iz < mapDim_; ++iz) {
        Vector2 last{ 0, 0 };
        for (int ix = 0; ix < mapDim_; ++ix) {
            const float x = -kHalf + kStep * static_cast<float>(ix), z = -kHalf + kStep * static_cast<float>(iz);
            // Fixed point: q = world - displacement(q), warm-started with the neighbour
            Vector2 d = last;
            for (int k = 0; k < 28; ++k) {
                const Vector2 e = Displace(x - d.x, z - d.y);
                const float   off = std::fabs(e.x - shift_.x - d.x) + std::fabs(e.y - shift_.y - d.y);
                d = { e.x - shift_.x, e.y - shift_.y };
                if (off < 0.002f) break;
            }
            last = d;
            map_[static_cast<size_t>(iz * mapDim_ + ix)] = { x - d.x, z - d.y, HillY(x, z) };
        }
    }
}

CityArena::MapCell CityArena::Lookup(float x, float z) const {
    if (straight_) return { x, z, 0.0f };
    const float fx = std::clamp((x + 660.0f) * 0.25f, 0.0f, static_cast<float>(mapDim_) - 1.001f);
    const float fz = std::clamp((z + 660.0f) * 0.25f, 0.0f, static_cast<float>(mapDim_) - 1.001f);
    const int   ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    const float tx = fx - static_cast<float>(ix), tz = fz - static_cast<float>(iz);
    const MapCell* c = &map_[static_cast<size_t>(iz * mapDim_ + ix)];
    const MapCell &a = c[0], &b = c[1], &d = c[mapDim_], &e = c[mapDim_ + 1];
    auto mix = [&](float p, float q, float r, float s) { return (p + (q - p) * tx) * (1.0f - tz) + (r + (s - r) * tx) * tz; };
    return { mix(a.u, b.u, d.u, e.u), mix(a.v, b.v, d.v, e.v), mix(a.h, b.h, d.h, e.h) };
}

Vector3 CityArena::ToWorld(float u, float v, float relY) const {
    if (straight_) return { u, relY, v };
    const Vector2 d = Displace(u, v);
    const float x = u + d.x - shift_.x, z = v + d.y - shift_.y;
    return { x, relY + HillY(x, z), z };
}

Vector2 CityArena::ToPlan(float x, float z) const {
    const MapCell c = Lookup(x, z);
    return { c.u, c.v };
}

float CityArena::TerrainY(float x, float z) const { return (hill_ > 0.0f) ? Lookup(x, z).h : 0.0f; }

Vector3 CityArena::TerrainNormal(float x, float z) const {
    if (hill_ <= 0.0f) return { 0.0f, 1.0f, 0.0f };
    return Vector3Normalize({ (Lookup(x - 1.5f, z).h - Lookup(x + 1.5f, z).h) / 3.0f, 1.0f, (Lookup(x, z - 1.5f).h - Lookup(x, z + 1.5f).h) / 3.0f });
}

int CityArena::LevelAt(Vector3 p) const {
    const float y = RelativeY(p);
    return (y < -2.0f) ? -1 : ((y > kDM.ringRoadY - 1.5f && y < kDM.ringRoadY + 5.0f) ? 1 : 0);
}

float CityArena::StreetYaw(float u, float v) const {
    if (straight_) return 0.0f;
    const Vector3 a = ToWorld(u - 3.0f, v), b = ToWorld(u + 3.0f, v), c = ToWorld(u, v - 3.0f), d = ToWorld(u, v + 3.0f);
    return 0.5f * (std::atan2(a.z - b.z, b.x - a.x) + std::atan2(d.x - c.x, d.z - c.z)); // Mean of the two crossing directions
}

Vector2 CityArena::PlanGradientToWorld(float u, float v, float gu, float gv) const {
    if (straight_ || (gu == 0.0f && gv == 0.0f)) return { gu, gv };
    const Vector3 a = ToWorld(u - 1.0f, v), b = ToWorld(u + 1.0f, v), c = ToWorld(u, v - 1.0f), d = ToWorld(u, v + 1.0f);
    const float xu = (b.x - a.x) * 0.5f, zu = (b.z - a.z) * 0.5f, xv = (d.x - c.x) * 0.5f, zv = (d.z - c.z) * 0.5f;
    const float det = xu * zv - xv * zu;
    return { (zv * gu - zu * gv) / det, (-xv * gu + xu * gv) / det };
}

bool CityArena::InsideArena(Vector3 p, float margin) const {
    const Vector2 q = ToPlan(p.x, p.z);
    return LimitDist(q.x, q.y) <= -margin;
}

std::vector<Vector3> CityArena::OutlineWorld(float half, float corner, float step) const {
    std::vector<Vector3> out;
    const float s = half - corner;
    const int n = std::max(1, static_cast<int>(2.0f * s / step)), m = std::max(3, static_cast<int>(corner * PI * 0.5f / step));
    static const float kDir[4][4] = { { 0, 1, 1, 0 }, { -1, 0, 0, 1 }, { 0, -1, -1, 0 }, { 1, 0, 0, -1 } }; // Along, outward
    for (const auto& d : kDir) {
        for (int i = 0; i < n; ++i) {
            const float t = -s + 2.0f * s * static_cast<float>(i) / static_cast<float>(n);
            out.push_back(ToWorld(d[0] * t + d[2] * half, d[1] * t + d[3] * half));
        }
        for (int i = 0; i < m; ++i) {
            const float a = PI * 0.5f * static_cast<float>(i) / static_cast<float>(m);
            const float o = s + corner * std::cos(a), l = s + corner * std::sin(a);
            out.push_back(ToWorld(d[0] * l + d[2] * o, d[1] * l + d[3] * o));
        }
    }
    return out;
}

bool CityArena::InCanal(float u, float v, float pad) const {
    for (const Canal& c : canals_) {
        const float lat = std::fabs((c.alongU ? v : u) - c.c), a = c.alongU ? u : v;
        if (lat > kCanalHalf + pad || a < c.lo - pad || a > c.hi + pad) continue;
        // Every avenue crosses on a bridge
        const float cell = std::fabs(std::remainder(a - AvenueCenterCoord(0), kDM.blockSize));
        const bool  bridge = cell < kDM.avenueWidth * 0.5f + 1.5f - pad && std::fabs(a) < 440.0f;
        if (!bridge) return true;
    }
    return false;
}

bool CityArena::JumpGap(float u, float v) const {
    const SidePos s = ToSide(u, v);
    for (const auto& rm : ramps_) {
        if (!rm.isJump || rm.startPos.y < 1.0f) continue;
        const SidePos r = ToSide(rm.startPos.x, rm.startPos.z);
        const bool same = s.domU == r.domU && (s.domU ? u * rm.startPos.x : v * rm.startPos.z) > 0.0f;
        if (same && std::fabs(s.a - r.a) <= rm.halfWidth) return true;
    }
    return false;
}

CityArena::Surface CityArena::SurfaceAt(float u, float v) const {
    if (InTrench(u, v) || InCanal(u, v)) return Surface::Void;
    const float edge = kDM.arenaHalfExtent;
    if (city_ == DmCity::Miami && u > 432.0f)     return (u < edge + 14.0f) ? Surface::Sand : Surface::Void;
    if (city_ == DmCity::HongKong && v > 432.0f)  return (v < edge + 4.0f) ? Surface::Asphalt : Surface::Void;
    if (std::fabs(u) > edge || std::fabs(v) > edge) return Surface::Asphalt;
    const int   bx = std::clamp(static_cast<int>(std::floor((u + edge) / kDM.blockSize)), 0, 8);
    const int   bz = std::clamp(static_cast<int>(std::floor((v + edge) / kDM.blockSize)), 0, 8);
    const float du = u - BlockCenterCoord(bx), dv = v - BlockCenterCoord(bz), lot = 48.0f;
    const bool  roadU = std::fabs(du) > lot, roadV = std::fabs(dv) > lot; // On a street running along v / along u
    if (roadU && roadV) return Surface::Asphalt;
    auto infill = [](Infill f) {
        switch (f) {
            case Infill::Buildings: return Surface::Paving;
            case Infill::Market:    return Surface::Paving;
            case Infill::Park:      return Surface::Grass;
            case Infill::Stairs:    return Surface::Stairs;
            default:                return Surface::Asphalt;
        }
    };
    if (roadU) {
        const int a = bx + (du > 0.0f ? 0 : -1);
        return (a < 0 || a > 7 || bz < 1 || bz > 7) ? Surface::Asphalt : infill(segV_[a][bz - 1]);
    }
    if (roadV) {
        const int a = bz + (dv > 0.0f ? 0 : -1);
        return (a < 0 || a > 7 || bx < 1 || bx > 7) ? Surface::Asphalt : infill(segU_[bx - 1][a]);
    }
    if (IsPlazaBlock(bx, bz)) return Surface::Plaza;
    if (diag_[bx][bz] != 0 && DiagDist(du, dv, diag_[bx][bz]) < 9.5f) return Surface::Asphalt;
    return BlockSurface(bx, bz, du, dv);
}

CityArena::Surface CityArena::BlockSurface(int bx, int bz, float du, float dv) const {
    const District ds = district_[bx][bz];
    const bool     inside = std::max(std::fabs(du), std::fabs(dv)) < 40.0f; // A pavement all around
    if (ds == District::Park && inside) return Surface::Grass;
    if (ds == District::Site && inside) return Surface::Dirt;
    if (city_ == DmCity::Miami && ds != District::Industrial && std::fabs(du) < 36.0f && std::fabs(dv) < 36.0f && ((bx * 5 + bz * 3) % 4) != 0) return Surface::Grass;
    return Surface::Paving;
}

// ============================================================================
// Layout
// ============================================================================

void CityArena::BuildCPUOnly(uint32_t seed, DmCity city) {
    seed_ = (seed == 0u) ? 2077u : seed;
    city_ = city;
    SetupTransform();
    BuildStreetPattern();
    BuildCityLayout();
    ringLine_  = OutlineWorld(kDM.ringRoadRadius, kRingCorner, 24.0f);
    limitLine_.clear();
    for (const Vector4& p : LimitLoop(14.0f)) limitLine_.push_back(ToWorld(p.x, p.y));
    canalLines_.clear();
    for (const Canal& c : canals_) {
        std::vector<Vector3> line;
        for (float a = c.lo; a < c.hi + 11.9f; a += 12.0f) line.push_back(c.alongU ? ToWorld(std::min(a, c.hi), c.c) : ToWorld(c.c, std::min(a, c.hi)));
        canalLines_.push_back(line);
    }
}

// Some streets disappear under longer blocks, parks or stairs, others cross the blocks diagonally
void CityArena::BuildStreetPattern() {
    for (auto& r : segU_) for (Infill& f : r) f = Infill::Open;
    for (auto& r : segV_) for (Infill& f : r) f = Infill::Open;
    for (auto& r : diag_) for (int8_t& d : r) d = 0;
    canals_.clear();
    plazas_[1][0] = plazas_[1][1] = 2; plazas_[2][0] = plazas_[2][1] = 6;
    for (auto& r : district_) for (District& d : r) d = District::Mixed;
    if (city_ == DmCity::TestGrid) return;

    uint32_t rng = seed_ * 1181783497u + 0x51ED270Bu;
    if (rng == 0u) rng = 7u;
    PlacePlazas(rng);
    PlaceCanals(rng);
    PlaceDiagonals(rng);
    PlaceDistricts();
    // Bridges stay: a street crossing a canal is never removed
    auto bridge = [&](bool alongU, float along, float at) {
        for (const Canal& c : canals_) if (c.alongU != alongU && std::fabs(c.c - along) < 60.0f && at > c.lo - 14.0f && at < c.hi + 14.0f) return true;
        return false;
    };
    int lost[8][8] = {}; // Streets already removed around each crossroads
    const int want = ((city_ == DmCity::HongKong) ? 13 : ((city_ == DmCity::Miami) ? 6 : 9)) + static_cast<int>(RngNext(rng) % 9u);
    int done = 0;
    for (int tries = 0; tries < 400 && done < want; ++tries) {
        const bool alongU = (RngNext(rng) & 1u) != 0u;
        const int  k = 1 + static_cast<int>(RngNext(rng) % 6u); // Row, never the avenue under the ring road
        const int  i = static_cast<int>(RngNext(rng) % 7u);     // Position along the street
        const float roll = Rng01(rng);
        Infill& f = alongU ? segU_[i][k] : segV_[k][i];
        if (f != Infill::Open) continue;
        if (i == 3 && (k == 1 || k == 6)) continue;                         // Tunnel junctions
        if ((k == 2 || k == 5 || k == 1 || k == 6) && (i == 0 || i == 6)) continue; // Slip roads and jump ramps
        if (bridge(alongU, BlockCenterCoord(i + 1), AvenueCenterCoord(k))) continue;
        const int ax = alongU ? i : k, az = alongU ? k : i, bx = alongU ? i + 1 : k, bz = alongU ? k : i + 1;
        const bool market = roll > 0.80f;
        if (!market) {
            if (lost[ax][az] > 0 || lost[bx][bz] > 0) continue;
            ++lost[ax][az]; ++lost[bx][bz];
        }
        if (city_ == DmCity::HongKong) f = market ? Infill::Market : (roll < 0.38f ? Infill::Stairs : (roll < 0.70f ? Infill::Buildings : Infill::Park));
        else                           f = market ? Infill::Market : (roll < 0.42f ? Infill::Park : Infill::Buildings);
        // The way out of a square or of a diagonal avenue passes by the corner: trees there, no wall
        const int x0 = alongU ? i + 1 : k, z0 = alongU ? k : i + 1, x1 = alongU ? x0 : x0 + 1, z1 = alongU ? z0 + 1 : z0;
        if (f == Infill::Buildings && (IsPlazaBlock(x0, z0) || IsPlazaBlock(x1, z1) || diag_[x0][z0] != 0 || diag_[x1][z1] != 0)) f = Infill::Park;
        ++done;
    }
}

// Two squares drawn at random, far from each other. The third one is always over the crossing of the tunnels
void CityArena::PlacePlazas(uint32_t& rng) {
    static const int kAt[4] = { 2, 3, 5, 6 };
    auto draw = [&](int k) { for (int& c : plazas_[k]) c = kAt[RngNext(rng) % 4u]; };
    draw(1);
    do draw(2); while (std::max(std::abs(plazas_[1][0] - plazas_[2][0]), std::abs(plazas_[1][1] - plazas_[2][1])) < 3);
}

bool CityArena::CanalOverBlock(int bx, int bz, bool* alongU) const {
    const float bu = BlockCenterCoord(bx), bv = BlockCenterCoord(bz);
    for (const Canal& c : canals_) {
        const float across = c.alongU ? bv : bu, along = c.alongU ? bu : bv;
        if (std::fabs(c.c - across) > 50.0f || along + 48.0f < c.lo || along - 48.0f > c.hi) continue;
        if (alongU) *alongU = c.alongU;
        return true;
    }
    return false;
}

// Kept only if it meets no square, no tunnel trench and no other canal than the one it opens into
bool CityArena::AddCanal(Canal c) {
    const Canal alone[1] = { c };
    std::vector<Canal> others;
    others.swap(canals_);
    canals_.assign(alone, alone + 1);
    bool ok = true;
    for (int bx = 0; bx < 9; ++bx) for (int bz = 0; bz < 9; ++bz) {
        const bool trench = (bz == 4 && (bx == 2 || bx == 6)) || (bx == 4 && (bz == 2 || bz == 6));
        if ((trench || IsPlazaBlock(bx, bz)) && CanalOverBlock(bx, bz)) ok = false;
    }
    canals_.swap(others);
    for (const Canal& o : canals_) {
        if (o.alongU == c.alongU) { if (std::fabs(o.c - c.c) < 60.0f && c.lo < o.hi + 20.0f && c.hi > o.lo - 20.0f) ok = false; continue; }
        if (c.c < o.lo - 20.0f || c.c > o.hi + 20.0f || o.c < c.lo - 20.0f || o.c > c.hi + 20.0f) continue;
        const float end = c.join > 0 ? c.hi : c.lo;
        if (c.join == 0 || std::fabs(end - o.c) > 9.0f || c.c < o.lo + 14.0f || c.c > o.hi - 14.0f) ok = false; // Crosses it, or misses it
    }
    if (ok) canals_.push_back(c);
    return ok;
}

// Always in the middle of the blocks, with a bridge at every avenue. Miami opens them on the sea, Neon City closes them
void CityArena::PlaceCanals(uint32_t& rng) {
    if (city_ == DmCity::HongKong || hill_ > 0.0f) return;
    const bool  miami = (city_ == DmCity::Miami);
    if (!miami && Rng01(rng) > kDM.neonCanalChance) return;
    const float kIn = 44.0f, sea = kDM.arenaHalfExtent + 1.0f;
    const bool  alongU = miami || (RngNext(rng) & 1u) != 0u;
    const float side = (RngNext(rng) & 1u) ? 1.0f : -1.0f;
    const int   from = 1 + static_cast<int>(RngNext(rng) % 3u), to = 5 + static_cast<int>(RngNext(rng) % 3u);
    const Canal main{ alongU, side * 360.0f, BlockCenterCoord(from) - kIn, miami ? sea : BlockCenterCoord(to) + kIn, 0 };
    AddCanal(main);
    for (int k = 0; k < 2; ++k) { // Side canals flowing into it
        static const float kAt[4] = { -240.0f, -120.0f, 120.0f, 240.0f };
        const float at = kAt[RngNext(rng) % 4u], roll = Rng01(rng), start = (RngNext(rng) & 1u) ? 76.0f : 196.0f;
        if (roll > (k == 0 ? 0.80f : 0.35f) || at < main.lo + 30.0f || at > main.hi - 30.0f) continue;
        if (side > 0.0f) AddCanal({ !alongU, at, start, 353.0f, 1 });
        else             AddCanal({ !alongU, at, -353.0f, -start, -1 });
    }
    // Another one on its own, further inside
    const float at = ((RngNext(rng) & 1u) ? 240.0f : -240.0f), lo = (RngNext(rng) & 1u) ? 76.0f : 196.0f, roll = Rng01(rng);
    const bool  flip = !miami && (RngNext(rng) & 1u) != 0u;
    if (roll < 0.70f) {
        if (miami)     AddCanal({ true, at, lo, sea, 0 });
        else if (flip) AddCanal({ alongU, at, -404.0f, -lo, 0 });
        else           AddCanal({ alongU, at, lo, 404.0f, 0 });
    }
    const float mid = (RngNext(rng) & 1u) ? 120.0f : -120.0f;
    if (Rng01(rng) < 0.40f) { if (RngNext(rng) & 1u) AddCanal({ true, mid, 76.0f, 284.0f, 0 }); else AddCanal({ true, mid, -284.0f, -76.0f, 0 }); }
}

// One to three avenues cutting through the blocks from corner to corner
void CityArena::PlaceDiagonals(uint32_t& rng) {
    auto ok = [&](int bx, int bz) {
        if (bx < 1 || bx > 7 || bz < 1 || bz > 7 || diag_[bx][bz] != 0 || IsPlazaBlock(bx, bz) || CanalOverBlock(bx, bz)) return false;
        if ((bx == 1 || bx == 7) && bz != 2 && bz != 6) return false; // Bends of the ring road, slip roads
        if ((bz == 1 || bz == 7) && bx != 2 && bx != 6) return false;
        return !((bz == 4 && (bx == 2 || bx == 6)) || (bx == 4 && (bz == 2 || bz == 6)));
    };
    const int lines = 1 + static_cast<int>(RngNext(rng) % 3u);
    int done = 0, blocks = 0;
    for (int tries = 0; tries < 120 && done < lines && blocks < 8; ++tries) {
        const int bx = 1 + static_cast<int>(RngNext(rng) % 7u), bz = 1 + static_cast<int>(RngNext(rng) % 7u), dir = (RngNext(rng) & 1u) ? 1 : -1;
        const int most = 2 + static_cast<int>(RngNext(rng) % 4u);
        int n = 0;
        while (n < most && ok(bx + n, bz + n * dir)) ++n;
        if (n < 2) continue;
        for (int k = 0; k < n; ++k) diag_[bx + k][bz + k * dir] = static_cast<int8_t>(dir);
        ++done; blocks += n;
    }
}

// Every block takes the character of the closest centre, then the parks and the building sites take their few blocks
void CityArena::PlaceDistricts() {
    uint32_t rng = seed_ * 2166136261u + 0xD157A1C7u + static_cast<uint32_t>(city_) * 7919u; // Own draw
    if (rng == 0u) rng = 1u;
    struct Centre { float x, z; District kind; };
    std::vector<Centre> all;
    auto add = [&](District kind, float r0, float r1) {
        Centre best{};
        float  gap = -1.0f;
        for (int t = 0; t < 10; ++t) { // Far from the other centres
            const float a = RngRange(rng, 0.0f, 2.0f * PI), r = RngRange(rng, r0, r1);
            const Centre c{ 4.0f + std::cos(a) * r, 4.0f + std::sin(a) * r, kind };
            float d = 99.0f;
            for (const Centre& o : all) d = std::min(d, std::hypot(o.x - c.x, o.z - c.z));
            if (d > gap) { gap = d; best = c; }
        }
        all.push_back(best);
    };
    add(District::Business, 0.6f, 2.2f);
    add(District::OldTown, 1.5f, 3.2f);
    add(District::Industrial, 2.8f, 3.8f);
    add(District::Business, 2.4f, 3.6f);
    add((RngNext(rng) & 1u) ? District::OldTown : District::Business, 2.0f, 3.8f);
    if (RngNext(rng) % 3u == 0u) add(District::Industrial, 3.0f, 4.0f);
    auto reserved = [&](int bx, int bz) { return (city_ == DmCity::Miami && bx == 8) || (city_ == DmCity::HongKong && bz == 8); };
    for (int bx = 0; bx < 9; ++bx) for (int bz = 0; bz < 9; ++bz) {
        if (reserved(bx, bz)) continue; // Beach, port
        float best = 99.0f;
        for (const Centre& c : all) {
            const float d = std::hypot(c.x - static_cast<float>(bx), c.z - static_cast<float>(bz));
            if (d < best) { best = d; district_[bx][bz] = c.kind; }
        }
    }
    auto patch = [&](District kind, int want) { // A few blocks side by side
        for (int t = 0; t < 60; ++t) {
            int bx = 1 + static_cast<int>(RngNext(rng) % 7u), bz = 1 + static_cast<int>(RngNext(rng) % 7u), n = 0;
            auto free = [&](int x, int z) {
                return x >= 0 && x < 9 && z >= 0 && z < 9 && !reserved(x, z) && !IsPlazaBlock(x, z) && district_[x][z] != District::Park && district_[x][z] != District::Site;
            };
            if (!free(bx, bz)) continue;
            for (int step = 0; step < 14 && n < want; ++step) {
                if (free(bx, bz)) { district_[bx][bz] = kind; ++n; }
                const uint32_t q = RngNext(rng) % 4u;
                const int x = bx + (q == 0 ? 1 : (q == 1 ? -1 : 0)), z = bz + (q == 2 ? 1 : (q == 3 ? -1 : 0));
                if (free(x, z) || (x >= 0 && x < 9 && z >= 0 && z < 9 && district_[x][z] == kind)) { bx = x; bz = z; }
            }
            return;
        }
    };
    patch(District::Park, 2 + static_cast<int>(RngNext(rng) % 3u));
    if (RngNext(rng) & 1u) patch(District::Park, 1 + static_cast<int>(RngNext(rng) % 2u));
    patch(District::Site, 2 + static_cast<int>(RngNext(rng) % 2u));
}

void CityArena::BuildCityLayout() {
    buildings_.clear();
    explosiveProps_.clear();
    lightProps_.clear();
    pads_.clear();
    ramps_.clear();
    staticSolids_.clear();
    buildingCells_.clear();
    staticCells_.clear();

    BuildRoadStructures();
    BuildSightBlocks();
    const float rRing = kDM.ringRoadRadius, yRing = kDM.ringRoadY, yTun = kDM.tunnelY;

    // --- Explosive clusters: 12 corner lots next to major intersections + 2 underground parkings ---
    const Vector3 clusterSites[14] = {
        {  -83.0f, 0.0f,  -83.0f }, {   83.0f, 0.0f,  -83.0f },
        {  -83.0f, 0.0f,   83.0f }, {   83.0f, 0.0f,   83.0f },
        { -157.0f, 0.0f, -157.0f }, {  203.0f, 0.0f, -203.0f },
        { -203.0f, 0.0f,  203.0f }, {  157.0f, 0.0f,  157.0f },
        { -323.0f, 0.0f,  203.0f }, {  323.0f, 0.0f, -203.0f },
        { -203.0f, 0.0f,  323.0f }, {  203.0f, 0.0f, -323.0f },
        {  -90.0f, yTun,    6.4f }, {   90.0f, yTun,   -6.4f }
    };
    int pId = 0;
    for (int i = 0; i < 14; ++i) {
        const bool under = (i >= 12);
        const int  n     = under ? 2 : ((i < 4) ? 4 : 3);
        Vector3 site = clusterSites[i];
        const int bx = static_cast<int>((site.x + 540.0f) / kDM.blockSize), bz = static_cast<int>((site.z + 540.0f) / kDM.blockSize);
        const float bu = BlockCenterCoord(bx), bv = BlockCenterCoord(bz);
        if (!under && diag_[bx][bz] != 0 && DiagDist(site.x - bu, site.z - bv, diag_[bx][bz]) < 20.0f) site.z = 2.0f * bv - site.z; // Leaves the diagonal avenue free
        if (!under && IsPlazaBlock(bx, bz)) site.z = bv; // On the edge of the square, away from its springboards and exits
        for (int k = 0; k < n; ++k) {
            ExplosiveProp ep{};
            ep.id   = pId++;
            ep.kind = (k == 0) ? static_cast<ExplosivePropKind>(i % 3)
                               : ((k % 2 == 0) ? ExplosivePropKind::GasPump : ExplosivePropKind::Transformer);
            Vector3 p = site;
            if (under) {
                p.x += static_cast<float>(k) * 7.0f;
            } else if (k > 0) {
                const float a = static_cast<float>(k) * (2.0f * PI / static_cast<float>(n - 1)) + static_cast<float>(i);
                p.x += std::cos(a) * 6.2f;
                p.z += std::sin(a) * 6.2f;
            }
            ep.pos    = ToWorld(p.x, p.z, p.y);
            ep.radius = (ep.kind == ExplosivePropKind::FuelTanker) ? 2.6f : 1.7f;
            ep.hp     = kDM.propHp;
            ep.maxHp  = kDM.propHp;
            explosiveProps_.push_back(ep);
        }
    }

    PlaceBuildings();

    // --- Breakable light props of the plazas and main crossroads ---
    for (int p = 0; p < 3; ++p) {
        const Vector2 at = PlazaPlan(p);
        for (int i = 0; i < 8; ++i) {
            const float a = static_cast<float>(i) * (2.0f * PI / 8.0f) + PI / 8.0f;
            CityLightProp lp{};
            lp.kind    = (i % 2 == 0) ? CityLightPropKind::StreetLamp : CityLightPropKind::NeonBollard;
            lp.pos     = ToWorld(at.x + std::cos(a) * 32.0f, at.y + std::sin(a) * 32.0f);
            lp.yaw     = -a;
            lp.neonCol = kNeonPalette[(p + i) % 5];
            lightProps_.push_back(lp);
        }
    }
    for (int ix = 1; ix <= 6; ++ix) {
        for (int iz = 1; iz <= 6; ++iz) {
            if (((ix + iz) & 1) != 0 || diag_[ix + 1][iz] < 0) continue; // Not in the mouth of a diagonal avenue
            CityLightProp lp{};
            lp.kind    = ((ix * 3 + iz) % 4 == 0) ? CityLightPropKind::RoadSign : CityLightPropKind::StreetLamp;
            lp.pos     = ToWorld(AvenueCenterCoord(ix) + 13.5f, AvenueCenterCoord(iz) - 13.5f);
            lp.yaw     = PI + StreetYaw(AvenueCenterCoord(ix), AvenueCenterCoord(iz));
            lp.neonCol = kNeonPalette[(ix * 2 + iz) % 5];
            lightProps_.push_back(lp);
        }
    }

    // --- Weapon pads (14) & repair pads (6) ---
    int padId = 0;
    auto addPad = [&](Vector3 pos, CityPadKind kind, int level) {
        CityPad pd{};
        pd.id       = padId++;
        pd.kind     = kind;
        pd.pos      = ToWorld(pos.x, pos.z, pos.y);
        pd.maxCd    = (kind == CityPadKind::Weapon) ? kDM.weaponPadCooldown : kDM.repairPadCooldown;
        pd.cooldown = 0.0f;
        pd.level    = level;
        pads_.push_back(pd);
    };
    const Vector2 sqA = PlazaPlan(1), sqB = PlazaPlan(2);
    const Vector3 wpPositions[14] = {
        {   18.0f, 0.0f,    0.0f }, {  -18.0f, 0.0f,    0.0f },
        { sqA.x, 0.0f, sqA.y }, { sqB.x, 0.0f, sqB.y },
        { -180.0f, 0.0f,   60.0f }, {  180.0f, 0.0f,  -60.0f },
        {  -60.0f, 0.0f, -180.0f }, {   60.0f, 0.0f,  180.0f },
        {  -rRing, yRing,   0.0f }, {   rRing, yRing,   0.0f },
        {    0.0f, yRing,  -rRing }, {   0.0f, yRing,  rRing },
        {    0.0f, yTun,    0.0f }, { -140.0f, yTun,    0.0f }
    };
    for (int i = 0; i < 14; ++i) addPad(wpPositions[i], CityPadKind::Weapon, (i >= 8 && i <= 11) ? 1 : (i >= 12 ? -1 : 0));
    const Vector3 rpPositions[6] = {
        {    0.0f, 0.0f,  18.0f }, { sqA.x, 0.0f, sqA.y - 22.0f }, { sqB.x, 0.0f, sqB.y + 22.0f },
        { -300.0f, 0.0f,  -60.0f }, {  300.0f, 0.0f,   60.0f }, {  140.0f, yTun,    0.0f }
    };
    for (int i = 0; i < 6; ++i) addPad(rpPositions[i], CityPadKind::Repair, (i == 5) ? -1 : 0);

    BuildNavGraph();
    RebuildSpatialGrid();
    PlaceStreetFurniture(); // Needs the grid to know the road heights
    PlaceCranes();
}

// Ramps, embankments, walls and pillars, in plan coordinates
void CityArena::BuildRoadStructures() {
    auto addSolid = [&](float x0, float x1, float y0, float y1, float z0, float z1, bool hidden = false) {
        staticSolids_.push_back({ std::min(x0, x1), std::max(x0, x1), y0, y1, std::min(z0, z1), std::max(z0, z1), hidden });
    };
    const float rRing = kDM.ringRoadRadius, yRing = kDM.ringRoadY, yTun = kDM.tunnelY;

    // 2 broken jump ramps launching from the ring road down onto the +/-300 avenues
    const float rTop = DeckInner() + 0.8f;
    ramps_.push_back({ { -300.0f, yRing, -rTop }, { -300.0f, yRing + 3.2f, -rTop + 26.0f }, 8.0f, true });
    ramps_.push_back({ {  300.0f, yRing,  rTop }, {  300.0f, yRing + 3.2f,  rTop - 26.0f }, 8.0f, true });

    // 4 tunnel access ramps (street level down to level -1)
    const float tTop = kDM.tunnelTopCoord, tFlat = kDM.tunnelFlatHalf;
    ramps_.push_back({ {  -tTop, 0.0f,  0.0f }, { -tFlat, yTun,   0.0f }, kDM.tunnelHalfWidth, false });
    ramps_.push_back({ {   tTop, 0.0f,  0.0f }, {  tFlat, yTun,   0.0f }, kDM.tunnelHalfWidth, false });
    ramps_.push_back({ {   0.0f, 0.0f, -tTop }, {   0.0f, yTun, -tFlat }, kDM.tunnelHalfWidth, false });
    ramps_.push_back({ {   0.0f, 0.0f,  tTop }, {   0.0f, yTun,  tFlat }, kDM.tunnelHalfWidth, false });

    // 6 construction kickers (2 per plaza)
    for (int k = 0; k < 3; ++k) {
        const Vector2 c = PlazaPlan(k);
        ramps_.push_back({ { c.x - 16.0f, 0.0f, c.y - 38.0f }, { c.x, 2.6f, c.y - 38.0f }, 4.0f, true });
        ramps_.push_back({ { c.x + 16.0f, 0.0f, c.y + 38.0f }, { c.x, 2.6f, c.y + 38.0f }, 4.0f, true });
    }
    // Earth under the kickers (thin slices, always below the driving surface)
    for (const auto& rm : ramps_) {
        if (std::fabs(rm.startPos.y) > 0.1f || rm.endPos.y < 0.0f) continue;
        for (int k = 1; k < 10; ++k) {
            const float t0 = static_cast<float>(k) / 10.0f, top = RampHeightAt(rm, t0) - 0.45f;
            if (top < kDM.surfaceStepUp - 0.25f) continue; // Low lip: cars simply roll onto it
            const Vector3 a = Vector3Lerp(rm.startPos, rm.endPos, t0), b = Vector3Lerp(rm.startPos, rm.endPos, t0 + 0.1f);
            addSolid(a.x, b.x, 0.0f, top, a.z - rm.halfWidth + 0.25f, a.z + rm.halfWidth - 0.25f);
        }
    }
    // Embankments of the 8 slip roads
    for (int side = 0; side < 4; ++side) {
        const float sg = (side & 1) ? -1.0f : 1.0f;
        for (float dir : { -1.0f, 1.0f }) {
            for (float a = kSlipStart; a > kSlipTop + 1.0f; a -= 6.0f) {
                const float top = SlipHeight(a) - 0.45f; // Clears the nose of a car still climbing towards this slice
                if (top < kDM.surfaceStepUp - 0.25f) continue;
                const float l0 = sg * (DeckInner() - kSlipWidth + 0.15f), l1 = sg * (DeckInner() - 0.15f);
                if (side < 2) addSolid(l0, l1, 0.0f, top, dir * a, dir * (a - 6.0f), true);
                else          addSolid(dir * a, dir * (a - 6.0f), 0.0f, top, l0, l1, true);
            }
        }
    }

    // Trench & tunnel side walls + parapets protecting the open trenches at street level
    const float tw = kDM.tunnelHalfWidth;
    for (int s = -1; s <= 1; s += 2) {
        for (int e = -1; e <= 1; e += 2) {
            const float side0 = s * tw, side1 = s * (tw + 1.2f);
            addSolid(e * (tFlat - 1.0f), e * (tTop - 2.0f), yTun - 1.0f, 1.1f, side0, side1);
            addSolid(side0, side1, yTun - 1.0f, 1.1f, e * (tFlat - 1.0f), e * (tTop - 2.0f));
        }
        addSolid(s * (tFlat - 1.4f), s * (tFlat - 0.2f), -0.7f, 1.1f, -tw - 1.2f, tw + 1.2f);
        addSolid(-tw - 1.2f, tw + 1.2f, -0.7f, 1.1f, s * (tFlat - 1.4f), s * (tFlat - 0.2f));
    }

    // Ring road pillars, standing on the curbs so the avenue below stays drivable
    auto pillar = [&](float u, float v, float hu, float hv) {
        if (!InCanal(u, v, 1.5f)) addSolid(u - hu, u + hu, 0.0f, yRing - 1.2f, v - hv, v + hv);
    };
    for (int s = -1; s <= 1; s += 2) {
        for (int k = -2; k <= 2; ++k) {
            const float c = static_cast<float>(k) * kDM.blockSize;
            for (int o = -1; o <= 1; o += 2) {
                if (o < 0 && std::abs(k) == 1) continue; // Inner side: the slip road is there
                const float lat = s * (rRing + static_cast<float>(o) * 11.3f);
                pillar(c, lat, 0.9f, 0.6f);
                pillar(lat, c, 0.6f, 0.9f);
            }
        }
        for (int q = -1; q <= 1; q += 2) { // In the bends
            for (float r : { kRingCorner - 11.4f, kRingCorner + 11.4f }) {
                const float c = rRing - kRingCorner + r * 0.70710678f;
                pillar(static_cast<float>(s) * c, static_cast<float>(q) * c, 0.8f, 0.8f);
            }
        }
    }

    // Quays: a low wall on both banks and across every bridge
    for (const Canal& c : canals_) {
        auto wall = [&](float a0, float a1, float l0, float l1) {
            if (c.alongU) addSolid(a0, a1, -3.0f, 0.95f, l0, l1);
            else          addSolid(l0, l1, -3.0f, 0.95f, a0, a1);
        };
        for (int k = 0; k < kDM.gridBlocks; ++k) {
            const float lo = std::max(c.lo, BlockCenterCoord(k) - 46.5f);
            const float hi = std::min(c.hi, BlockCenterCoord(k) + (k == 8 ? 61.0f : 46.5f));
            if (hi - lo < 4.0f) continue;
            const bool joinHi = c.join > 0 && hi > c.hi - 0.5f, joinLo = c.join < 0 && lo < c.lo + 0.5f; // Opens into another canal
            for (float s : { -1.0f, 1.0f }) {
                const float l0 = c.c + s * kCanalHalf, l1 = c.c + s * (kCanalHalf + 0.8f);
                float from = joinLo ? lo - 1.0f : lo;
                const float to = joinHi ? hi - 1.0f : hi;
                for (const Canal& o : canals_) { // Leaves the mouth of the side canals open (never two in the same block)
                    if (o.join == 0 || o.alongU == c.alongU || o.c < lo || o.c > hi || std::fabs((o.join > 0 ? o.hi : o.lo) - (c.c + s * 7.0f)) > 1.0f) continue;
                    wall(from, o.c - kCanalHalf, l0, l1);
                    from = o.c + kCanalHalf;
                }
                wall(from, to, l0, l1);
            }
            if (!joinLo) wall(lo - 0.7f, lo, c.c - kCanalHalf - 0.8f, c.c + kCanalHalf + 0.8f);
            if (k != 8 && !joinHi) wall(hi, hi + 0.7f, c.c - kCanalHalf - 0.8f, c.c + kCanalHalf + 0.8f);
        }
    }
    // Legs of the harbour cranes
    if (city_ == DmCity::HongKong) {
        for (float u : { -260.0f, -20.0f, 220.0f }) {
            for (float o : { -11.0f, 11.0f }) for (float v : { 500.0f, 530.0f }) addSolid(u + o - 0.8f, u + o + 0.8f, 0.0f, 30.0f, v - 0.8f, v + 0.8f);
        }
    }
}

bool CityArena::LotFree(float u, float v) const {
    if (LimitDist(u, v) > -4.0f) return false;
    if (std::fabs(RingDist(u, v)) < kDM.ringRoadHalfWidth + 2.2f || OnSlipRoad(u, v, 2.0f) || OnMergeLane(u, v, 2.0f)) return false;
    if (InTrench(u, v, 3.2f) || InCanal(u, v, 2.4f)) return false;
    const int bx = std::clamp(static_cast<int>((u + 540.0f) / kDM.blockSize), 0, 8), bz = std::clamp(static_cast<int>((v + 540.0f) / kDM.blockSize), 0, 8);
    if (diag_[bx][bz] != 0 && DiagDist(u - BlockCenterCoord(bx), v - BlockCenterCoord(bz), diag_[bx][bz]) < 12.0f) return false;
    return true;
}

// Fits a building into its lot: it shrinks until every corner is on free ground
bool CityArena::TryPlaceBuilding(CityBuilding b, float u, float v, float cu, float cv, float maxU, float maxV) {
    const float extraYaw = b.yaw;
    const bool  rigid = (b.style == CityStyle::Containers);
    for (int k = 0; k < 9; ++k) {
        b.center = ToWorld(u, v);
        b.SetYaw(StreetYaw(u, v) + extraYaw);
        bool ok = true;
        float lo = 1e9f, hi = -1e9f;
        for (int c = 0; c < 9 && ok; ++c) {
            if (c == 4) continue;
            const Vector3 w = b.PointToWorld(static_cast<float>(c % 3 - 1) * b.halfW, 0.0f, static_cast<float>(c / 3 - 1) * b.halfD);
            const Vector2 q = ToPlan(w.x, w.z);
            const float   h = HillY(w.x, w.z);
            lo = std::min(lo, h); hi = std::max(hi, h);
            ok = std::fabs(q.x - cu) <= maxU && std::fabs(q.y - cv) <= maxV && LotFree(q.x, q.y);
        }
        for (size_t i = 0; i < explosiveProps_.size() && ok; ++i) {
            const Vector3& p = explosiveProps_[i].pos;
            if (RelativeY(p) > -1.0f && b.DistanceTo(p.x, p.z) < 4.6f) ok = false; // Petrol station or tanker park
        }
        for (size_t i = 0; i < buildings_.size() && ok; ++i) ok = !BuildingsOverlap(b, buildings_[i], rigid ? 0.4f : 1.2f);
        if (rigid && hi - lo > 0.6f) return false; // Containers have no stone base
        if (ok) {
            b.id       = static_cast<int>(buildings_.size());
            b.center.y = rigid ? lo : 0.35f * lo + 0.65f * hi; // Built on a stone base when the street climbs
            b.maxHp    = rigid ? 45.0f : ((b.height >= kDM.buildingTallThreshH) ? kDM.buildingTallHp : kDM.buildingMedHp);
            b.hp       = b.maxHp;
            buildings_.push_back(b);
            return true;
        }
        if (rigid) return false;
        b.halfW *= 0.90f; b.halfD *= 0.90f;
        u += (cu - u) * 0.05f; v += (cv - v) * 0.05f;
        if (b.halfW < 6.0f || b.halfD < 6.0f) return false;
    }
    return false;
}

void CityArena::PlaceBuildings() {
    uint32_t rng = seed_ * 2654435761u + 0x9E3779B9u;
    if (rng == 0u) rng = 0x2077C0DEu;
    int curX = 0, curZ = 0;
    // One building: every random value is drawn before any rejection so that the sequence stays seed-stable
    auto build = [&](float cu, float cv, float du, float dv, float hw, float hd, float yaw, float maxU, float maxV) {
        CityBuilding b{};
        b.blockX = curX; b.blockZ = curZ;
        b.halfW  = hw;   b.halfD  = hd;
        b.yaw    = yaw;
        const float roll = Rng01(rng), hk = Rng01(rng);
        b.archetypeIdx = static_cast<int>(RngNext(rng) % 5u);
        b.neonIdx      = static_cast<int>(RngNext(rng) % 5u);
        b.neonColor    = kNeonPalette[b.neonIdx];
        b.seed         = RngNext(rng);
        RngNext(rng); // Formerly a random fall: kept so that every seed still gives the same city
        const bool slim = std::min(hw, hd) < 10.5f;
        switch (city_) {
            case DmCity::Miami:
                b.style  = (roll > (cu > 280.0f ? 0.45f : 0.72f)) ? CityStyle::Condo : CityStyle::Deco;
                b.height = (b.style == CityStyle::Condo) ? 38.0f + 44.0f * hk : 11.5f + 12.0f * hk;
                break;
            case DmCity::HongKong:
                b.style  = (roll > 0.42f) ? CityStyle::HarbourTower : CityStyle::Tenement;
                b.height = (b.style == CityStyle::HarbourTower) ? 52.0f + 56.0f * hk : 21.0f + 16.0f * hk;
                break;
            default:
                b.style  = CityStyle::Neon;
                b.height = (roll > (slim ? 0.70f : 0.52f)) ? 45.0f + 43.0f * hk : 19.0f + 21.0f * hk;
                break;
        }
        b.district = district_[curX][curZ];
        const bool miami = city_ == DmCity::Miami, port = city_ == DmCity::HongKong;
        switch (b.district) {
            case District::Business: // Towers, the highest of the city
                if (roll < 0.14f) break;
                b.style  = miami ? CityStyle::Condo : (port ? CityStyle::HarbourTower : CityStyle::Neon);
                b.height = miami ? 46.0f + 46.0f * hk : (port ? 64.0f + 50.0f * hk : 48.0f + 52.0f * hk);
                break;
            case District::OldTown:  // Low houses, a taller one here and there
                b.style  = miami ? CityStyle::Deco : (port ? CityStyle::Tenement : CityStyle::Neon);
                b.height = (miami ? 11.5f : (port ? 20.0f : 14.0f)) + 12.0f * hk;
                if (!miami && roll > 0.84f) { b.height = 48.0f + 26.0f * hk; if (port) b.style = CityStyle::HarbourTower; }
                break;
            case District::Industrial: b.style = CityStyle::Warehouse; b.height = 9.0f + 7.5f * hk; break;
            case District::Park:
                b.style  = miami ? CityStyle::Deco : (port ? CityStyle::Tenement : CityStyle::Neon);
                b.height = 11.5f + 3.0f * hk;
                break;
            case District::Site:     b.style = CityStyle::Skeleton;  b.height = 15.0f + 28.0f * hk; break;
            default: break;
        }
        TryPlaceBuilding(b, cu + du, cv + dv, cu, cv, maxU, maxV);
    };

    struct Lot { float u, v, hu, hv; };
    static const std::vector<Lot> kPlans[9] = {
        { { -23, -23, 17, 17 }, { 23, -23, 17, 17 }, { -23, 23, 17, 17 }, { 23, 23, 17, 17 } },
        { { -17, -15, 26, 27 }, { 32, -26, 12, 17 }, { 32, 10, 12, 15 }, { -30, 33, 13, 10 }, { 8, 34, 20, 9 } }, // One giant and its neighbours
        { { -27, 0, 16, 42 }, { 27, 0, 16, 42 } },                                                                // Two long bars, alley between them
        { { 0, -34, 42, 10 }, { -34, 8, 10, 28 }, { 34, 8, 10, 28 }, { 0, 34, 18, 9 } },                          // Courtyard
        { { -30, -30, 12, 12 }, { 0, -30, 12, 12 }, { 30, -30, 12, 12 }, { -30, 0, 12, 12 }, { 30, 0, 12, 12 },   // Narrow lanes
          { -30, 30, 12, 12 }, { 0, 30, 12, 12 }, { 30, 30, 12, 12 } },
        { { -20, -28, 23, 15 }, { 28, -14, 14, 28 }, { -26, 16, 16, 24 }, { 16, 32, 22, 11 } },                   // Pinwheel
        { { -25, -22, 20, 22 }, { 25, -26, 18, 18 }, { 23, 21, 21, 20 }, { -27, 27, 15, 14 } },                   // Sheds around a yard
        { { -26, -27, 10, 9 }, { 27, 26, 9, 10 } },                                                               // Two pavilions in a park
        { { -24, -24, 17, 16 }, { 25, -20, 14, 20 }, { 12, 28, 18, 12 } }                                         // Building site
    };
    for (int bx = 0; bx < kDM.gridBlocks; ++bx) {
        for (int bz = 0; bz < kDM.gridBlocks; ++bz) {
            if (IsPlazaBlock(bx, bz)) continue;
            curX = bx; curZ = bz;
            const float cu = BlockCenterCoord(bx), cv = BlockCenterCoord(bz);
            if (city_ == DmCity::Miami && bx == 8) continue; // Beach
            if (city_ == DmCity::HongKong && bz == 8) {
                // Container port: rows of coloured stacks to fight around
                for (int row = 0; row < 3; ++row) {
                    for (int k = 0; k < 3; ++k) {
                        CityBuilding b{};
                        b.blockX = bx; b.blockZ = bz;
                        b.style  = CityStyle::Containers;
                        b.halfW  = 12.2f; b.halfD = 3.75f;
                        b.height = 2.6f * static_cast<float>(1 + RngNext(rng) % 4u);
                        b.seed   = RngNext(rng);
                        b.neonColor = kNeonPalette[b.seed % 5u];
                        const float roll = Rng01(rng), jit = RngRange(rng, -2.5f, 2.5f);
                        if (roll < 0.30f) continue;
                        TryPlaceBuilding(b, cu - 36.0f + 36.0f * static_cast<float>(k) + jit, cv - 32.0f + 23.0f * static_cast<float>(row), cu, cv, 60.0f, 60.0f);
                    }
                }
                continue;
            }
            const bool trenchX = (bz == 4) && (bx == 2 || bx == 6), trenchZ = (bx == 4) && (bz == 2 || bz == 6);
            const District ds = district_[bx][bz];
            // Containers left in the yards: small covers to fight around
            auto stacks = [&](int count) {
                for (int k = 0; k < count; ++k) {
                    CityBuilding b{};
                    b.blockX = bx; b.blockZ = bz; b.district = ds;
                    b.style  = CityStyle::Containers;
                    b.halfW  = 12.2f; b.halfD = 3.75f;
                    b.height = 2.6f * static_cast<float>(1 + RngNext(rng) % (ds == District::Site ? 2u : 3u));
                    b.seed   = RngNext(rng);
                    b.neonColor = kNeonPalette[b.seed % 5u];
                    b.yaw    = (RngNext(rng) & 1u) ? PI * 0.5f : 0.0f;
                    const float du = RngRange(rng, -33.0f, 33.0f), dv = RngRange(rng, -33.0f, 33.0f);
                    TryPlaceBuilding(b, cu + du, cv + dv, cu, cv, 45.5f, 45.5f);
                }
            };
            const int yard = ds == District::Industrial ? 7 : (ds == District::Site ? 5 : 0);
            if (trenchX || trenchZ) { // Blocks cut in half by a tunnel trench keep their buildings on both banks
                for (int k = 0; k < 4; ++k) {
                    const float along = (k % 2 == 0) ? -23.0f : 23.0f, across = (k < 2) ? -30.0f : 30.0f, hl = RngRange(rng, 14.0f, 20.0f);
                    if (ds == District::Park && k % 2 != 0) continue;
                    build(cu, cv, trenchX ? along : across, trenchX ? across : along, trenchX ? hl : 14.0f, trenchX ? 14.0f : hl, 0.0f, 45.5f, 45.5f);
                }
                stacks(yard);
                continue;
            }
            if (diag_[bx][bz] != 0) { // Wedges on both sides of the diagonal avenue
                const float d = static_cast<float>(diag_[bx][bz]), yaw = (d > 0.0f) ? PI * 0.25f : -PI * 0.25f, r = 0.70710678f;
                for (float s : { -1.0f, 1.0f }) {
                    const Vector2 n{ s * r, -s * r * d };          // Away from the avenue
                    const Vector2 t{ r, r * d };                   // Along it
                    const Lot parts[4] = { { 0, 23, 21, 10 }, { 0, 44, 9, 8 }, { -33, 21, 9, 8 }, { 33, 21, 9, 8 } };
                    for (const Lot& p : parts) if (ds != District::Park || p.v > 40.0f) build(cu, cv, t.x * p.u + n.x * p.v, t.y * p.u + n.y * p.v, p.hv, p.hu, yaw, 45.5f, 45.5f);
                }
                stacks(yard);
                continue;
            }
            bool canalU = false;
            if (CanalOverBlock(bx, bz, &canalU)) { // Villas with their back to the water
                for (int k = 0; k < 6; ++k) {
                    const float along = -30.0f + 30.0f * static_cast<float>(k % 3), across = (k < 3) ? -28.0f : 28.0f, hl = RngRange(rng, 10.0f, 13.5f);
                    if (ds == District::Park && k % 3 != (k < 3 ? 0 : 2)) continue;
                    build(cu, cv, canalU ? along : across, canalU ? across : along, canalU ? hl : 13.0f, canalU ? 13.0f : hl, 0.0f, 45.5f, 45.5f);
                }
                stacks(yard);
                continue;
            }
            uint32_t pick = RngNext(rng) % 100u;
            const uint32_t turn = RngNext(rng) % 4u;
            int plan = (pick < 24) ? 0 : (pick < 46) ? 1 : (pick < 58) ? 2 : (pick < 72) ? 3 : (pick < 82) ? 4 : 5;
            if (city_ == DmCity::HongKong) plan = (pick < 34) ? 4 : (pick < 60) ? 0 : (pick < 78) ? 1 : (pick < 90) ? 5 : 2;
            if (city_ == DmCity::TestGrid) plan = (pick < 70) ? 0 : 2;
            if (ds == District::Business)   plan = (pick < 45) ? 0 : (pick < 80) ? 1 : 5;
            if (ds == District::OldTown)    plan = (pick < 50) ? 4 : (pick < 78) ? 3 : 5;
            if (ds == District::Industrial) plan = (pick < 68) ? 6 : 2;
            if (ds == District::Park)       plan = 7;
            if (ds == District::Site)       plan = 8;
            const float jitter = (city_ == DmCity::TestGrid) ? 0.0f : (city_ == DmCity::Miami ? 0.05f : 0.10f);
            for (const Lot& l : kPlans[plan]) {
                float du = l.u, dv = l.v, hw = l.hu * RngRange(rng, 0.84f, 1.0f), hd = l.hv * RngRange(rng, 0.84f, 1.0f);
                if (turn & 1u) { std::swap(du, dv); std::swap(hw, hd); }
                if (turn & 2u) { du = -du; dv = -dv; }
                build(cu, cv, du, dv, hw, hd, RngRange(rng, -jitter, jitter), 45.5f, 45.5f);
            }
            stacks(yard);
        }
    }

    // Buildings standing across the streets that were removed
    for (int i = 0; i < 7; ++i) {
        for (int k = 0; k < 8; ++k) {
            for (int axis = 0; axis < 2; ++axis) {
                if ((axis == 0 ? segU_[i][k] : segV_[k][i]) != Infill::Buildings) continue;
                const float a = BlockCenterCoord(i + 1), l = AvenueCenterCoord(k), cu = axis == 0 ? a : l, cv = axis == 0 ? l : a;
                curX = std::clamp(axis == 0 ? i + 1 : k, 0, 8); curZ = std::clamp(axis == 0 ? k : i + 1, 0, 8);
                for (float o : { -23.0f, 23.0f }) {
                    const float hl = RngRange(rng, 15.0f, 21.0f);
                    build(cu, cv, axis == 0 ? o : 0.0f, axis == 0 ? 0.0f : o, axis == 0 ? hl : 10.0f, axis == 0 ? 10.0f : hl, 0.0f,
                          axis == 0 ? 47.0f : 15.0f, axis == 0 ? 15.0f : 47.0f);
                }
            }
        }
    }
}

// Rows of lamps and trees along the avenues, life in the courtyards. Everything can be knocked over.
void CityArena::PlaceStreetFurniture() {
    static const Color kLampColors[4] = {
        Color{ 255, 190, 116, 255 }, Color{ 150, 214, 255, 255 }, Color{ 255, 120, 190, 255 }, Color{ 255, 206, 140, 255 }
    };
    const bool miami = (city_ == DmCity::Miami), hongKong = (city_ == DmCity::HongKong);
    auto onDiagonal = [&](float u, float v) { // Nothing stands in the way of the cars there
        const int bx = std::clamp(static_cast<int>((u + 540.0f) / kDM.blockSize), 0, 8), bz = std::clamp(static_cast<int>((v + 540.0f) / kDM.blockSize), 0, 8);
        return diag_[bx][bz] != 0 && DiagDist(u - BlockCenterCoord(bx), v - BlockCenterCoord(bz), diag_[bx][bz]) < 10.4f;
    };
    uint32_t rng = seed_ * 1597334677u + 0x3C6EF372u;
    if (rng == 0u) rng = 0xA5A5A5A5u;
    auto place = [&](CityLightPropKind kind, float u, float v, float yaw, Color c, float room) {
        if (LimitDist(u, v) > -6.0f || InTrench(u, v, 3.5f) || InCanal(u, v, 1.6f) || OnSlipRoad(u, v, 2.0f)) return;
        if (std::fabs(EvalPlanSurface(u, v, 0.0f).y) > 0.3f || onDiagonal(u, v)) return;
        for (const auto& rm : ramps_) { // Tunnel mouths and kickers stay clear
            if (rm.startPos.y > 1.0f) continue;
            const float x0 = std::min(rm.startPos.x, rm.endPos.x) - rm.halfWidth - 2.0f, x1 = std::max(rm.startPos.x, rm.endPos.x) + rm.halfWidth + 2.0f;
            const float z0 = std::min(rm.startPos.z, rm.endPos.z) - rm.halfWidth - 2.0f, z1 = std::max(rm.startPos.z, rm.endPos.z) + rm.halfWidth + 2.0f;
            if (u > x0 && u < x1 && v > z0 && v < z1) return;
        }
        for (const auto& s : staticSolids_) if (s.maxY > 0.2f && u > s.minX - 1.2f && u < s.maxX + 1.2f && v > s.minZ - 1.2f && v < s.maxZ + 1.2f) return;
        const Vector3 w = ToWorld(u, v, 0.12f);
        for (const auto& b : buildings_) if (std::fabs(w.x - b.center.x) < 62.0f && std::fabs(w.z - b.center.z) < 62.0f && b.DistanceTo(w.x, w.z) < room) return;
        for (const auto& ep : explosiveProps_) if (RelativeY(ep.pos) > -1.0f && std::hypot(w.x - ep.pos.x, w.z - ep.pos.z) < 5.0f) return;
        for (const auto& lp : lightProps_) if (std::fabs(w.x - lp.pos.x) < 2.6f && std::hypot(w.x - lp.pos.x, w.z - lp.pos.z) < 2.6f) return;
        CityLightProp lp{};
        lp.kind    = kind;
        lp.pos     = w;
        lp.yaw     = yaw + StreetYaw(u, v);
        lp.neonCol = c;
        lightProps_.push_back(lp);
    };
    auto beside = [&](int a, int k, int s, int axis) { const int o = a + (s > 0 ? 1 : 0); return axis == 0 ? district_[o][k] : district_[k][o]; }; // Block along this side of the avenue
    auto bare   = [](District d) { return d == District::Industrial || d == District::Site; };
    for (int a = 0; a < 8; ++a) {
        const float av = AvenueCenterCoord(a);
        for (int k = 0; k < kDM.gridBlocks; ++k) {
            const float c = BlockCenterCoord(k);
            const bool blossom = !miami && ((a * 5 + k * 3) % 4) == 0; // Whole streets of cherry trees
            for (int s = -1; s <= 1; s += 2) {
                const float side = static_cast<float>(s);
                for (int q = 0; q < 6; ++q) {
                    const float along = c - 40.0f + 16.0f * static_cast<float>(q);
                    const bool  lamp  = (q % 3) == (s > 0 ? 1 : 2);
                    if (!lamp && hongKong && q % 3 != 0) continue; // Fewer trees, more signs
                    const CityLightPropKind kind = lamp ? CityLightPropKind::StreetLamp : (miami ? CityLightPropKind::Palm
                                                        : (blossom ? CityLightPropKind::Blossom : CityLightPropKind::Tree));
                    const Color col = miami ? kLampColors[0] : kLampColors[static_cast<size_t>((a + k) % 4)];
                    const float off = lamp ? 12.9f : 13.7f;
                    if (lamp || !bare(beside(a, k, s, 0))) place(kind, av + side * off, along, s > 0 ? PI : 0.0f, col, 1.0f);
                    if (lamp || !bare(beside(a, k, s, 1))) place(kind, along, av + side * off, s > 0 ? PI * 0.5f : -PI * 0.5f, col, 1.0f);
                }
            }
        }
    }
    // Parks, markets and stairs that took the place of a street
    for (int i = 0; i < 7; ++i) {
        for (int k = 0; k < 8; ++k) {
            for (int axis = 0; axis < 2; ++axis) {
                const Infill f = (axis == 0) ? segU_[i][k] : segV_[k][i];
                if (f == Infill::Open || f == Infill::Buildings) continue;
                const float a = BlockCenterCoord(i + 1), l = AvenueCenterCoord(k);
                for (int q = 0; q < 14; ++q) {
                    const float o = RngRange(rng, -44.0f, 44.0f), roll = Rng01(rng);
                    const float side = ((q & 1) ? 1.0f : -1.0f) * ((f == Infill::Park) ? RngRange(rng, 3.0f, 11.0f) : RngRange(rng, 8.0f, 10.5f));
                    const CityLightPropKind kind = (f == Infill::Park)   ? (roll < 0.22f ? CityLightPropKind::Bench : (miami ? CityLightPropKind::Palm : (roll < 0.55f ? CityLightPropKind::Blossom : CityLightPropKind::Tree)))
                                                 : (f == Infill::Stairs) ? (roll < 0.5f ? CityLightPropKind::NeonBollard : CityLightPropKind::Bin)
                                                                         : (roll < 0.72f ? CityLightPropKind::Stall : CityLightPropKind::Vending);
                    const float yaw = (axis == 0) ? (side > 0.0f ? PI : 0.0f) : (side > 0.0f ? -PI * 0.5f : PI * 0.5f);
                    place(kind, axis == 0 ? a + o : l + side, axis == 0 ? l + side : a + o, yaw, Color{ 255, 168, 84, 255 }, 1.4f);
                }
            }
        }
    }
    // Trees along the diagonal avenues
    for (int bx = 0; bx < 9; ++bx) {
        for (int bz = 0; bz < 9; ++bz) {
            if (diag_[bx][bz] == 0) continue;
            const float d = static_cast<float>(diag_[bx][bz]), r = 0.70710678f;
            for (int q = -3; q <= 3; ++q) {
                for (float s : { -1.0f, 1.0f }) {
                    const float t = 14.0f * static_cast<float>(q), n = s * 11.0f;
                    place((q & 1) ? CityLightPropKind::StreetLamp : (miami ? CityLightPropKind::Palm : CityLightPropKind::Tree),
                          BlockCenterCoord(bx) + (t + n) * r, BlockCenterCoord(bz) + (t - n) * r * d, (d > 0.0f ? -PI * 0.25f : PI * 1.25f) + (s > 0.0f ? PI : 0.0f), kLampColors[0], 0.6f);
                }
            }
        }
    }
    // Beach: parasols, palms and life guards
    if (miami) {
        for (int k = 0; k < 330; ++k) {
            const float u = RngRange(rng, 440.0f, 530.0f), v = RngRange(rng, -500.0f, 500.0f), roll = Rng01(rng);
            static const Color kCloth[4] = { Color{ 240, 84, 90, 255 }, Color{ 64, 178, 206, 255 }, Color{ 250, 200, 70, 255 }, Color{ 240, 240, 236, 255 } };
            place((u < 462.0f || roll < 0.10f) ? CityLightPropKind::Palm : CityLightPropKind::Parasol, u, v, roll * 6.0f, kCloth[k % 4], 1.0f);
        }
    }
    // Courtyards and gaps between buildings
    for (int bx = 0; bx < kDM.gridBlocks; ++bx) {
        for (int bz = 0; bz < kDM.gridBlocks; ++bz) {
            if (IsPlazaBlock(bx, bz) || (miami && bx == 8) || (hongKong && bz == 8)) continue;
            const District ds = district_[bx][bz];
            const CityLightPropKind tree = miami ? CityLightPropKind::Palm : CityLightPropKind::Tree;
            for (int k = 0; k < (ds == District::Park ? 40 : (ds == District::OldTown ? 18 : 13)); ++k) {
                const float u = BlockCenterCoord(bx) + RngRange(rng, -43.0f, 43.0f), v = BlockCenterCoord(bz) + RngRange(rng, -43.0f, 43.0f);
                const float roll = Rng01(rng), yaw = static_cast<float>(RngNext(rng) % 4u) * PI * 0.5f;
                CityLightPropKind kind = roll < 0.26f ? (miami ? CityLightPropKind::Palm : CityLightPropKind::Stall) : roll < 0.44f ? CityLightPropKind::Vending
                                             : roll < 0.62f ? CityLightPropKind::Bench : roll < 0.72f ? CityLightPropKind::Bin
                                             : roll < 0.88f ? (miami ? CityLightPropKind::Palm : CityLightPropKind::Tree) : (miami ? CityLightPropKind::Parasol : CityLightPropKind::Blossom);
                switch (ds) {
                    case District::Business:   kind = roll < 0.42f ? tree : roll < 0.66f ? CityLightPropKind::Bench : roll < 0.84f ? CityLightPropKind::Posters : CityLightPropKind::Vending; break;
                    case District::OldTown:    if (roll < 0.62f) kind = roll < 0.24f ? CityLightPropKind::Cafe : roll < 0.46f ? CityLightPropKind::Stall : CityLightPropKind::Scooter; break;
                    case District::Park:       kind = roll < 0.55f ? tree : roll < 0.78f ? (miami ? CityLightPropKind::Tree : CityLightPropKind::Blossom) : roll < 0.95f ? CityLightPropKind::Bench : CityLightPropKind::Stall; break;
                    case District::Industrial: kind = roll < 0.45f ? CityLightPropKind::ParkedVan : roll < 0.80f ? CityLightPropKind::Bin : CityLightPropKind::RoadSign; break;
                    case District::Site:       kind = roll < 0.30f ? CityLightPropKind::ParkedVan : roll < 0.65f ? CityLightPropKind::RoadSign : roll < 0.85f ? CityLightPropKind::NeonBollard : CityLightPropKind::Bin; break;
                    default: break;
                }
                const Color col = (kind == CityLightPropKind::Vending) ? Color{ 120, 214, 255, 255 } : Color{ 255, 168, 84, 255 };
                place(kind, u, v, yaw, col, kind == CityLightPropKind::Stall ? 2.6f : 1.6f);
            }
        }
    }
    // Lived-in streets: cars parked half on the pavement, terraces, scooters, poster columns, hydrants (own draw: the rest of the city stays the same)
    uint32_t live = seed_ * 2654435761u + 0x11FEu;
    if (live == 0u) live = 1u;
    static const Color kPaints[8] = { Color{ 196, 198, 202, 255 }, Color{ 44, 46, 52, 255 }, Color{ 232, 232, 228, 255 }, Color{ 128, 30, 32, 255 }, Color{ 36, 62, 104, 255 }, Color{ 104, 110, 112, 255 }, Color{ 70, 92, 78, 255 }, Color{ 186, 156, 108, 255 } };
    for (int a = 0; a < 8; ++a) for (int k = 0; k < kDM.gridBlocks; ++k) for (int s = -1; s <= 1; s += 2) for (int axis = 0; axis < 2; ++axis) for (int q = 0; q < 5; ++q) {
        const float av = AvenueCenterCoord(a), side = static_cast<float>(s), along = BlockCenterCoord(k) - 32.0f + 16.0f * static_cast<float>(q), roll = Rng01(live);
        const Color paint = kPaints[RngNext(live) % 8u];
        const bool  flip = (RngNext(live) & 1u) != 0u;
        CityLightPropKind kind = CityLightPropKind::Hydrant;
        float off = 12.7f, yaw = axis == 0 ? (flip ? PI : 0.0f) : (flip ? -PI * 0.5f : PI * 0.5f), room = 1.0f;
        if (roll < 0.36f)      { kind = roll < 0.07f ? CityLightPropKind::ParkedVan : CityLightPropKind::ParkedCar; off = 11.9f; room = 1.4f; }
        else if (roll < 0.52f) { kind = CityLightPropKind::Cafe; off = 15.6f; room = 1.7f; }
        else if (roll < 0.66f) { kind = CityLightPropKind::Scooter; off = 13.0f; yaw += PI * 0.5f + (flip ? 0.2f : -0.2f); }
        else if (roll < 0.73f) { kind = CityLightPropKind::Posters; off = 13.6f; }
        else if (roll < 0.82f) { off = 12.6f; }
        else continue;
        const District ds = beside(a, k, s, axis);
        if (bare(ds) && (kind == CityLightPropKind::Cafe || kind == CityLightPropKind::Posters || kind == CityLightPropKind::Scooter)) { kind = CityLightPropKind::ParkedVan; off = 11.9f; room = 1.4f; yaw = axis == 0 ? 0.0f : PI * 0.5f; }
        if (axis == 0) place(kind, av + side * off, along, yaw, paint, room);
        else           place(kind, along, av + side * off, yaw, paint, room);
    }
}

// ============================================================================
// Navigation
// ============================================================================

void CityArena::BuildNavGraph() {
    navNodes_.clear();
    std::vector<Vector3> plan; // Same nodes, in plan coordinates
    auto addNode = [&](Vector3 p, int level, bool plaza = false, bool ramp = false) -> int {
        CityNavNode n{};
        n.id      = static_cast<int>(navNodes_.size());
        n.pos     = ToWorld(p.x, p.z, p.y);
        n.relY    = p.y;
        n.level   = level;
        n.isPlaza = plaza;
        n.isRamp  = ramp;
        navNodes_.push_back(n);
        plan.push_back(p);
        return n.id;
    };
    auto linkOne = [&](int a, int b) {
        auto& nb = navNodes_[static_cast<size_t>(a)].neighbors;
        if (std::find(nb.begin(), nb.end(), b) == nb.end()) nb.push_back(b);
    };
    // Long links get intermediate nodes: the bots follow the bends of the streets
    auto connect = [&](int a, int b) {
        const CityNavNode na = navNodes_[static_cast<size_t>(a)], nb = navNodes_[static_cast<size_t>(b)];
        const Vector3 pa = plan[static_cast<size_t>(a)], pb = plan[static_cast<size_t>(b)];
        const int parts = straight_ ? 1 : std::max(1, static_cast<int>(std::ceil(std::hypot(pb.x - pa.x, pb.z - pa.z) / 31.0f)));
        const bool ramp = na.isRamp || nb.isRamp;
        int last = a;
        for (int i = 1; i < parts; ++i) {
            Vector3 p = Vector3Lerp(pa, pb, static_cast<float>(i) / static_cast<float>(parts));
            p.y = EvalPlanSurface(p.x, p.z, p.y + 0.6f).y;
            const int mid = addNode(p, ramp ? (na.isRamp ? na.level : nb.level) : na.level, false, ramp);
            linkOne(last, mid); linkOne(mid, last);
            last = mid;
        }
        linkOne(last, b); linkOne(b, last);
    };

    // 1. 8x8 crossroads on level 0
    int g[8][8]{};
    for (int ix = 0; ix < 8; ++ix)
        for (int iz = 0; iz < 8; ++iz)
            g[ix][iz] = addNode({ AvenueCenterCoord(ix), 0.0f, AvenueCenterCoord(iz) }, 0);
    auto open = [](Infill f) { return f == Infill::Open || f == Infill::Market; };
    // Streets ending on a slip road or a tunnel get an extra junction in the middle
    auto junction = [](int i, int k) { // Segment i of the street k
        if ((k == 2 || k == 5) && (i == 0 || i == 6)) return (i == 0) ? -(DeckInner() - kSlipWidth * 0.5f) : (DeckInner() - kSlipWidth * 0.5f);
        if ((k == 1 || k == 6) && i == 3) return 0.0f;
        return 1e9f;
    };
    int slipFoot[4][2]{}, tunnelFoot[4]{};
    for (int k = 0; k < 8; ++k) {
        for (int i = 0; i < 7; ++i) {
            const float at = junction(i, k), c = AvenueCenterCoord(k);
            if (at > 1e8f) {
                if (open(segU_[i][k])) connect(g[i][k], g[i + 1][k]);
                if (open(segV_[k][i])) connect(g[k][i], g[k][i + 1]);
                continue;
            }
            const int ju = addNode({ at, 0.0f, c }, 0), jv = addNode({ c, 0.0f, at }, 0);
            connect(g[i][k], ju); connect(ju, g[i + 1][k]);
            connect(g[k][i], jv); connect(jv, g[k][i + 1]);
            const int hi = (k > 3) ? 1 : 0;
            if (i == 3) { tunnelFoot[hi] = jv; tunnelFoot[2 + hi] = ju; }                       // u = -/+300, then v = -/+300
            else        { slipFoot[i == 6 ? 0 : 1][hi] = ju; slipFoot[i == 6 ? 2 : 3][hi] = jv; }
        }
    }

    // 2. Plaza centers and diagonal avenues
    for (int p = 0; p < 3; ++p) {
        const int x0 = plazas_[p][0] - 1, z0 = plazas_[p][1] - 1;
        const int id = addNode({ BlockCenterCoord(x0 + 1), 0.0f, BlockCenterCoord(z0 + 1) }, 0, true);
        connect(id, g[x0][z0]);     connect(id, g[x0 + 1][z0]);
        connect(id, g[x0][z0 + 1]); connect(id, g[x0 + 1][z0 + 1]);
    }
    for (int bx = 1; bx < 8; ++bx) {
        for (int bz = 1; bz < 8; ++bz) {
            if (diag_[bx][bz] > 0) connect(g[bx - 1][bz - 1], g[bx][bz]);
            if (diag_[bx][bz] < 0) connect(g[bx - 1][bz], g[bx][bz - 1]);
        }
    }

    // 3. Elevated ring road loop and its 8 slip roads (sides: +u, -u, +v, -v)
    const float r = kDM.ringRoadRadius, yR = kDM.ringRoadY, st = r - kRingCorner;
    auto sidePos = [](int side, float a, float lat, float y) {
        const float s = (side & 1) ? -lat : lat;
        return side < 2 ? Vector3{ s, y, a } : Vector3{ a, y, s };
    };
    int ringEnd[4][2]{};
    for (int side = 0; side < 4; ++side) {
        int ids[5]{};
        const float stops[5] = { -st, -kSlipEnd, 0.0f, kSlipEnd, st };
        for (int i = 0; i < 5; ++i) {
            ids[i] = addNode(sidePos(side, stops[i], r, yR), 1);
            if (i > 0) connect(ids[i - 1], ids[i]);
        }
        ringEnd[side][0] = ids[0]; ringEnd[side][1] = ids[4];
        for (int e = 0; e < 2; ++e) {
            const float d = e ? 1.0f : -1.0f, lane = DeckInner() - kSlipWidth * 0.5f;
            const int mid = addNode(sidePos(side, d * 120.0f, lane, SlipHeight(120.0f)), 1, false, true);
            const int top = addNode(sidePos(side, d * (kSlipTop + 2.0f), lane, SlipHeight(kSlipTop + 2.0f)), 1, false, true);
            connect(slipFoot[side][e], mid);
            connect(mid, top);
            connect(top, ids[e ? 3 : 1]);
        }
    }
    for (int su = 0; su < 2; ++su) { // Bends
        for (int sv = 0; sv < 2; ++sv) {
            const float fu = su ? -1.0f : 1.0f, fv = sv ? -1.0f : 1.0f;
            int last = ringEnd[su][sv ? 0 : 1];
            for (int i = 1; i <= 3; ++i) {
                const float a = PI * 0.5f * static_cast<float>(i) / 4.0f;
                const int id = addNode({ fu * (st + kRingCorner * std::cos(a)), yR, fv * (st + kRingCorner * std::sin(a)) }, 1);
                connect(last, id);
                last = id;
            }
            connect(last, ringEnd[2 + sv][su ? 0 : 1]);
        }
    }

    // 4. Underground tunnels (level -1), reached from the junctions of the +/-300 avenues
    const float yT = kDM.tunnelY, tFlat = kDM.tunnelFlatHalf - 5.0f, midC = 0.5f * (kDM.tunnelTopCoord + kDM.tunnelFlatHalf);
    const int tCenter = addNode({ 0.0f, yT, 0.0f }, -1);
    const Vector3 dirs[4] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
    for (int i = 0; i < 4; ++i) {
        const int tEnd = addNode({ dirs[i].x * tFlat, yT, dirs[i].z * tFlat }, -1);
        const int mid  = addNode({ dirs[i].x * midC, yT * 0.5f, dirs[i].z * midC }, -1, false, true);
        connect(tCenter, tEnd);
        connect(tEnd, mid);
        connect(mid, tunnelFoot[i]);
    }
}

int CityArena::NearestNavNode(Vector3 p) const {
    int best = -1;
    float bestD = 1e12f;
    const float y = RelativeY(p);
    for (const auto& n : navNodes_) {
        const float d = std::hypot(n.pos.x - p.x, n.pos.z - p.z) + 14.0f * std::fabs(n.relY - y);
        if (d < bestD) { bestD = d; best = n.id; }
    }
    return best;
}

bool CityArena::FindNavPath(int from, int to, float safeRadius, std::vector<int>& outPath) const {
    outPath.clear();
    const int n = static_cast<int>(navNodes_.size());
    if (from < 0 || to < 0 || from >= n || to >= n) return false;
    std::vector<float> dist(static_cast<size_t>(n), 1e12f);
    std::vector<int>   prev(static_cast<size_t>(n), -1);
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    dist[static_cast<size_t>(from)] = 0.0f;
    open.push({ 0.0f, from });
    while (!open.empty()) {
        const auto [cd, cur] = open.top();
        open.pop();
        if (cur == to) break;
        if (cd > dist[static_cast<size_t>(cur)]) continue;
        for (int nb : navNodes_[static_cast<size_t>(cur)].neighbors) {
            const Vector3& np = navNodes_[static_cast<size_t>(nb)].pos;
            float nd = cd + Vector3Distance(navNodes_[static_cast<size_t>(cur)].pos, np);
            if (std::hypot(np.x, np.z) > safeRadius) nd += 800.0f; // Avoid the Overtime electric zone
            if (nd >= dist[static_cast<size_t>(nb)]) continue;
            dist[static_cast<size_t>(nb)] = nd;
            prev[static_cast<size_t>(nb)] = cur;
            open.push({ nd, nb });
        }
    }
    if (from != to && prev[static_cast<size_t>(to)] < 0) return false;
    for (int c = to; c >= 0; c = prev[static_cast<size_t>(c)]) outPath.push_back(c);
    std::reverse(outPath.begin(), outPath.end());
    return true;
}

// ============================================================================
// Physics queries
// ============================================================================
void CityArena::InsertAABBIntoGrid(std::vector<std::vector<int>>& cells, int itemIdx,
                                   float minX, float maxX, float minZ, float maxZ) const {
    int ix0 = std::clamp(static_cast<int>(std::floor((minX - gridMin_) / cellSize_)), 0, gridDim_ - 1);
    int ix1 = std::clamp(static_cast<int>(std::floor((maxX - gridMin_) / cellSize_)), 0, gridDim_ - 1);
    int iz0 = std::clamp(static_cast<int>(std::floor((minZ - gridMin_) / cellSize_)), 0, gridDim_ - 1);
    int iz1 = std::clamp(static_cast<int>(std::floor((maxZ - gridMin_) / cellSize_)), 0, gridDim_ - 1);
    for (int iz = iz0; iz <= iz1; ++iz) {
        for (int ix = ix0; ix <= ix1; ++ix) {
            cells[static_cast<size_t>(iz * gridDim_ + ix)].push_back(itemIdx);
        }
    }
}

void CityArena::RebuildSpatialGrid() {
    cellSize_ = kDM.spatialCellSize;
    gridDim_  = static_cast<int>(std::ceil(-2.0f * gridMin_ / cellSize_));
    const size_t totalCells = static_cast<size_t>(gridDim_ * gridDim_);
    buildingCells_.assign(totalCells, {});
    staticCells_.assign(totalCells, {});
    sightCells_.assign(totalCells, {});
    for (size_t i = 0; i < sight_.size(); ++i) { // Plan coordinates
        const auto& s = sight_[i];
        float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
        for (int e = 0; e < 2; ++e) for (float l : { s.lat0[e], s.lat1[e] }) {
            const float along = e ? s.len : 0.0f, p[2] = { s.o.x + s.dir.x * along - s.dir.y * l, s.o.y + s.dir.y * along + s.dir.x * l };
            for (int k = 0; k < 2; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
        }
        InsertAABBIntoGrid(sightCells_, static_cast<int>(i), lo[0] - 6.0f, hi[0] + 6.0f, lo[1] - 6.0f, hi[1] + 6.0f);
    }
    for (size_t i = 0; i < buildings_.size(); ++i) { // World coordinates
        const auto& b = buildings_[i];
        const float ex = std::fabs(b.cosY) * b.halfW + std::fabs(b.sinY) * b.halfD + 4.0f, ez = std::fabs(b.sinY) * b.halfW + std::fabs(b.cosY) * b.halfD + 4.0f;
        InsertAABBIntoGrid(buildingCells_, static_cast<int>(i), b.center.x - ex, b.center.x + ex, b.center.z - ez, b.center.z + ez);
    }
    for (size_t i = 0; i < staticSolids_.size(); ++i) { // Plan coordinates
        const auto& s = staticSolids_[i];
        InsertAABBIntoGrid(staticCells_, static_cast<int>(i), s.minX - 4.0f, s.maxX + 4.0f, s.minZ - 4.0f, s.maxZ + 4.0f);
    }
}

size_t CityArena::CellIndex(float x, float z) const {
    const int ix = std::clamp(static_cast<int>(std::floor((x - gridMin_) / cellSize_)), 0, gridDim_ - 1);
    const int iz = std::clamp(static_cast<int>(std::floor((z - gridMin_) / cellSize_)), 0, gridDim_ - 1);
    return static_cast<size_t>(iz * gridDim_ + ix);
}

// Rule: stand on the highest surface reachable from prevRel (never teleport onto a deck passing overhead)
CityArena::PlanSurface CityArena::EvalPlanSurface(float u, float v, float prevRel) const {
    const float limit = prevRel + kDM.surfaceStepUp;
    PlanSurface best{ -1e9f, 0.0f, 0.0f, false }, above{ 1e9f, 0.0f, 0.0f, false };
    auto consider = [&](float y, float gu, float gv, bool roof) {
        if (y <= limit) { if (y > best.y) best = { y, gu, gv, roof }; }
        else if (y < above.y) above = { y, gu, gv, roof };
    };
    if (!canals_.empty() && InCanal(u, v)) consider(kCanalBedY, 0.0f, 0.0f, false);
    else if (!InTrench(u, v))              consider(0.0f, 0.0f, 0.0f, false);

    // Broken jumps, tunnel accesses and plaza kickers
    for (const auto& rm : ramps_) {
        const float du = rm.endPos.x - rm.startPos.x, dv = rm.endPos.z - rm.startPos.z, len = std::fabs(du) + std::fabs(dv); // Always along one axis
        const float ex = du / len, ez = dv / len, ru = u - rm.startPos.x, rv = v - rm.startPos.z;
        const float along = ru * ex + rv * ez;
        if (along < -0.2f || along > len + 0.2f || std::fabs(rv * ex - ru * ez) > rm.halfWidth) continue;
        const float slope = (rm.endPos.y - rm.startPos.y) / len;
        consider(rm.startPos.y + slope * std::clamp(along, 0.0f, len), slope * ex, slope * ez, false);
    }
    // Slip roads
    if (OnSlipRoad(u, v)) {
        const SidePos s = ToSide(u, v);
        const float a = std::fabs(s.a), slope = (SlipHeight(a + 0.5f) - SlipHeight(a - 0.5f)) * std::copysign(1.0f, s.a);
        consider(SlipHeight(a), s.domU ? 0.0f : slope, s.domU ? slope : 0.0f, false);
    }
    if (OnRingDeck(u, v))         consider(kDM.ringRoadY, 0.0f, 0.0f, false);
    if (InTunnelFlat(u, v, 1.5f)) consider(kDM.tunnelY, 0.0f, 0.0f, true);

    if (best.y > -1e8f) return best;
    if (above.y > 1e8f) above.y = 0.0f;
    return above;
}

float CityArena::EvalRoadSurfaceHeight(float x, float z, float prevY, Vector3& outNormal, bool& outUnderRoof) const {
    const MapCell m = Lookup(x, z);
    const PlanSurface s = EvalPlanSurface(m.u, m.v, prevY - m.h);
    float   y = s.y + m.h;
    Vector2 grad = PlanGradientToWorld(m.u, m.v, s.gu, s.gv);
    if (hill_ > 0.0f) {
        grad.x += (Lookup(x + 1.5f, z).h - Lookup(x - 1.5f, z).h) / 3.0f;
        grad.y += (Lookup(x, z + 1.5f).h - Lookup(x, z - 1.5f).h) / 3.0f;
    }
    // Rubble mounds of the collapsed buildings
    if (!buildingCells_.empty() && s.y > -0.5f && s.y < 0.5f) {
        for (int bIdx : buildingCells_[CellIndex(x, z)]) {
            const auto& b = buildings_[static_cast<size_t>(bIdx)];
            if (b.state != CityBuildingState::Rubble) continue;
            const Vector2 l = b.ToLocal(x, z);
            const float nx = std::fabs(l.x) / b.halfW, nz = std::fabs(l.y) / b.halfD, k = std::max(nx, nz);
            const float ry = RuinHeightAt(b, x, z);
            if (k >= 1.0f || ry <= y || ry > prevY + kDM.surfaceStepUp) continue;
            y = ry;
            grad = (nx > nz) ? b.DirToWorld(-std::copysign(kDM.rubbleHeight / b.halfW, l.x), 0.0f)
                             : b.DirToWorld(0.0f, -std::copysign(kDM.rubbleHeight / b.halfD, l.y));
            if (hill_ > 0.0f) {
                grad.x += (Lookup(x + 1.5f, z).h - Lookup(x - 1.5f, z).h) / 3.0f;
                grad.y += (Lookup(x, z + 1.5f).h - Lookup(x, z - 1.5f).h) / 3.0f;
            }
        }
    }
    outNormal    = Vector3Normalize({ -grad.x, 1.0f, -grad.y });
    outUnderRoof = s.roof;
    return y;
}

// The heap is laid on the slope: same height above the ground everywhere
float CityArena::RuinHeightAt(const CityBuilding& b, float x, float z) const {
    const Vector2 l = b.ToLocal(x, z);
    const float k = std::max(std::fabs(l.x) / b.halfW, std::fabs(l.y) / b.halfD);
    return k >= 1.0f ? -1e9f : TerrainY(x, z) + kDM.rubbleHeight * (1.0f - k);
}

CityArena::Ground CityArena::GroundKindAt(float x, float z) const {
    const Vector2 p = ToPlan(x, z);
    return InTrench(p.x, p.y) ? Ground::Trench : (InCanal(p.x, p.y) ? Ground::Water : Ground::Street);
}

float CityArena::GroundHeightAt(Vector3 pos) const {
    Vector3 n{};
    bool roof = false;
    return EvalRoadSurfaceHeight(pos.x, pos.z, pos.y, n, roof);
}

// City limit, tunnel walls and guardrails: brings a car back inside, in plan coordinates
void CityArena::ClampToRoads(float& u, float& v, float relY, float radius, bool& hit) const {
    // 1. City limit
    const float over = LimitDist(u, v) + radius;
    if (over > 0.0f) {
        const Vector2 n = LimitNormal(u, v);
        u -= n.x * over; v -= n.y * over;
        hit = true;
    }
    // 2. Tunnel walls: stay inside the union of the two corridors
    if (relY < -2.0f) {
        const float h = kDM.tunnelHalfWidth - radius, eu = std::fabs(u) - h, ev = std::fabs(v) - h;
        if (eu > 0.0f && ev > 0.0f) {
            if (eu < ev) u = std::copysign(h, u);
            else         v = std::copysign(h, v);
            hit = true;
        }
        return;
    }
    // 3. Slip roads between their two walls
    const SidePos s = ToSide(u, v);
    const float a = std::fabs(s.a);
    auto setLat = [&](float lat) {
        if (s.domU) u = std::copysign(lat, u); else v = std::copysign(lat, v);
        hit = true;
    };
    if (OnSlipRoad(u, v, 0.35f) && s.lat < DeckInner() && SlipHeight(a) > 0.5f && std::fabs(relY - SlipHeight(a)) < 1.6f) {
        const float lo = DeckInner() - kSlipWidth + radius, hi = DeckInner() - radius;
        if (s.lat < lo)      setLat(lo);
        else if (s.lat > hi) setLat(hi);
        return;
    }
    // 4. Ring road guardrails (open at the slip roads and jump ramps, jumpable when high enough)
    if (std::fabs(relY - kDM.ringRoadY) < 1.6f && OnRingDeck(u, v, 0.4f)) {
        const float d = RingDist(u, v), lim = kDM.ringRoadHalfWidth - radius;
        const Vector2 n = RoundSquareNormal(u, v, kDM.ringRoadRadius, kRingCorner);
        if (d > lim) {
            u -= n.x * (d - lim); v -= n.y * (d - lim);
            hit = true;
        } else if (a >= kSlipEnd && a <= kSlipTop) {
            if (s.lat < SlipInner(a) + radius) setLat(SlipInner(a) + radius);
        } else if (d < -lim && !JumpGap(u, v)) {
            u += n.x * (-lim - d); v += n.y * (-lim - d);
            hit = true;
        }
    }
}

int CityArena::BuildingAt(Vector3 pos, float radius, float maxHeight) const {
    for (int bIdx : buildingCells_[CellIndex(pos.x, pos.z)]) {
        const auto& b = buildings_[static_cast<size_t>(bIdx)];
        if (b.state == CityBuildingState::Rubble || b.height >= maxHeight || pos.y < b.center.y - 1.5f || pos.y > b.center.y + b.height + b.yOffset) continue;
        if (b.DistanceTo(pos.x, pos.z) < radius) return bIdx;
    }
    return -1;
}

CityArenaSample CityArena::SampleGroundAndWalls(Vector3 pos, float radius, float prevY, float throughHeight) const {
    CityArenaSample out{};
    out.groundY = EvalRoadSurfaceHeight(pos.x, pos.z, prevY, out.groundNormal, out.isUnderRoof);

    const MapCell m = Lookup(pos.x, pos.z);
    const float relY = pos.y - m.h;
    out.inWater = relY < -0.9f && !canals_.empty() && InCanal(m.u, m.v);

    // 1. Roads and static solids, in the plan
    float u = m.u, v = m.v;
    bool  hit = false;
    ClampToRoads(u, v, relY, radius, hit);
    for (int sIdx : staticCells_[CellIndex(u, v)]) {
        const auto& s = staticSolids_[static_cast<size_t>(sIdx)];
        if (relY > s.maxY - 0.05f || relY + 1.5f < s.minY) continue;
        Vector3 push{};
        if (PushOutCircleAABB2D(u, v, radius, s.minX, s.maxX, s.minZ, s.maxZ, push)) {
            u += push.x; v += push.z;
            hit = true;
        }
    }
    float px = pos.x, pz = pos.z;
    if (hit) {
        const Vector3 a = ToWorld(m.u, m.v), b = ToWorld(u, v);
        px += b.x - a.x; pz += b.z - a.z;
        out.hitWall = true;
    }

    // 2. Buildings, in the world
    for (int bIdx : buildingCells_[CellIndex(px, pz)]) {
        const auto& b = buildings_[static_cast<size_t>(bIdx)];
        if (b.state == CityBuildingState::Rubble || b.height < throughHeight) continue; // Traversable mound
        if (relY < -1.0f || pos.y > b.center.y + b.height + b.yOffset) continue;
        const Vector2 l = b.ToLocal(px, pz);
        Vector3 push{};
        if (PushOutCircleAABB2D(l.x, l.y, radius, -b.halfW, b.halfW, -b.halfD, b.halfD, push)) {
            const Vector2 w = b.DirToWorld(push.x, push.z);
            px += w.x; pz += w.y;
            out.hitWall = true;
            out.hitBuildingIdx = bIdx;
        }
    }
    out.wallPush = { px - pos.x, 0.0f, pz - pos.z };
    return out;
}

// Segment against the six faces of the slice, in fractions of the segment
bool CityArena::SightBlock::Hit(Vector3 a, Vector3 b, float maxT, float& outT) const {
    if (std::min(a.y, b.y) > std::max(hi[0], hi[1]) || std::max(a.y, b.y) < std::min(lo[0], lo[1])) return false;
    float t0 = 0.0f, t1 = maxT;
    auto face = [&](float fa, float fb) { // Positive inside
        if (fa < 0.0f && fb < 0.0f) return false;
        if (fa < 0.0f)      t0 = std::max(t0, fa / (fa - fb));
        else if (fb < 0.0f) t1 = std::min(t1, fa / (fa - fb));
        return t0 <= t1;
    };
    const float sa = (a.x - o.x) * dir.x + (a.z - o.y) * dir.y, sb = (b.x - o.x) * dir.x + (b.z - o.y) * dir.y;
    const float la = (a.z - o.y) * dir.x - (a.x - o.x) * dir.y, lb = (b.z - o.y) * dir.x - (b.x - o.x) * dir.y;
    auto edge = [&](const float (&e)[2], float s) { return e[0] + (e[1] - e[0]) * s / len; };
    if (!face(sa, sb) || !face(len - sa, len - sb) ||
        !face(la - edge(lat0, sa), lb - edge(lat0, sb)) || !face(edge(lat1, sa) - la, edge(lat1, sb) - lb) ||
        !face(a.y - edge(lo, sa), b.y - edge(lo, sb)) || !face(edge(hi, sa) - a.y, edge(hi, sb) - b.y)) return false;
    outT = t0;
    return true;
}

bool CityArena::RaycastLOS(Vector3 from, Vector3 to, float& outHitDist, int& outHitBuildingIdx) const {
    const Vector3 diff = Vector3Subtract(to, from);
    const float dist = Vector3Length(diff);
    outHitDist = dist;
    outHitBuildingIdx = -1;
    if (dist < 0.05f) return false;
    const Vector3 rd = Vector3Scale(diff, 1.0f / dist);

    float bestT = dist;
    int   hitB  = -1;
    bool  hit   = false;

    // 1. Buildings: march through the 2D grid of the world (10 m steps, each cell tested once)
    const int steps = std::max(1, static_cast<int>(std::ceil(dist / 10.0f)));
    size_t lastCell = static_cast<size_t>(-1);
    for (int st = 0; st <= steps; ++st) {
        const float f = static_cast<float>(st) / static_cast<float>(steps);
        const size_t cell = CellIndex(from.x + diff.x * f, from.z + diff.z * f);
        if (cell == lastCell) continue;
        lastCell = cell;
        for (int bIdx : buildingCells_[cell]) {
            const auto& b = buildings_[static_cast<size_t>(bIdx)];
            const Vector2 o = b.ToLocal(from.x, from.z);
            const Vector3 ro{ o.x, from.y - b.center.y, o.y }, d{ rd.x * b.cosY - rd.z * b.sinY, rd.y, rd.x * b.sinY + rd.z * b.cosY };
            float t = 0.0f;
            if (b.state == CityBuildingState::Rubble) { // The heap as it is drawn, with the slabs standing in it: laid on the slope, followed step by step
                if (!RayAABB(ro, d, bestT, { -b.halfW, -12.0f, -b.halfD }, { b.halfW, 12.0f, b.halfD }, t) || t >= bestT) continue;
                for (; t < bestT + 0.7f; t += 0.7f) {
                    const float q = std::min(t, bestT);
                    const float k = std::max(std::fabs(ro.x + d.x * q) / b.halfW, std::fabs(ro.z + d.z * q) / b.halfD);
                    if (k > 1.001f) break;
                    const float top = kDM.rubbleHeight * kDM.rubbleSightMult * (1.0f - std::pow(k / 1.12f, 1.5f));
                    if (from.y + rd.y * q - TerrainY(from.x + rd.x * q, from.z + rd.z * q) > top) continue;
                    bestT = q; hitB = -1; hit = true;
                    break;
                }
                continue;
            }
            if (RayAABB(ro, d, bestT, { -b.halfW, -3.0f, -b.halfD }, { b.halfW, b.height + b.yOffset, b.halfD }, t) && t < bestT) {
                bestT = t; hitB = bIdx; hit = true;
            }
        }
    }

    // 2. Ground, tunnels, ring road and static solids: short segments followed in the plan
    const int   n = std::max(1, static_cast<int>(std::ceil(bestT / (straight_ ? 24.0f : 9.0f))));
    const float seg = bestT / static_cast<float>(n), slabY = -0.7f;
    const float deckLo = kDM.ringRoadY - 1.2f, deckHi = kDM.ringRoadY;
    auto planAt = [&](float t) {
        const float x = from.x + rd.x * t, z = from.z + rd.z * t;
        const MapCell c = Lookup(x, z);
        return Vector3{ c.u, from.y + rd.y * t - c.h, c.v };
    };
    Vector3 a = planAt(0.0f);
    for (int i = 0; i < n; ++i) {
        const float t0 = seg * static_cast<float>(i);
        const Vector3 b = planAt(t0 + seg);
        float segHit = 2.0f; // Fraction of this segment
        auto cross = [&](float y) { return (y - a.y) / (b.y - a.y); };
        // Street slab = tunnel ceiling (open above the trenches and canals)
        if ((a.y - slabY) * (b.y - slabY) < 0.0f) {
            const float t = cross(slabY), u = a.x + (b.x - a.x) * t, v = a.z + (b.z - a.z) * t;
            if (!InTrench(u, v) && !InCanal(u, v)) segHit = std::min(segHit, t);
        }
        const bool under = std::min(a.y, b.y) < slabY, deck = std::max(a.y, b.y) > deckLo && std::min(a.y, b.y) < deckHi;
        if (under || deck) {
            const int sub = std::max(2, static_cast<int>(seg / 2.5f));
            for (int k = 0; k <= sub; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(sub), y = a.y + (b.y - a.y) * t;
                if (t >= segHit) break;
                const float u = a.x + (b.x - a.x) * t, v = a.z + (b.z - a.z) * t;
                const bool wall = y < slabY && std::fabs(u) > kDM.tunnelHalfWidth && std::fabs(v) > kDM.tunnelHalfWidth && !InCanal(u, v);
                if (wall || (y > deckLo && y < deckHi && OnRingDeck(u, v))) segHit = t;
            }
            const float mid = 0.5f * (deckLo + deckHi);
            if ((a.y - mid) * (b.y - mid) < 0.0f) {
                const float t = cross(mid);
                if (t < segHit && OnRingDeck(a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t)) segHit = t;
            }
        }
        const Vector3 d = Vector3Subtract(b, a);
        const size_t cells[3] = { CellIndex(a.x, a.z), CellIndex(0.5f * (a.x + b.x), 0.5f * (a.z + b.z)), CellIndex(b.x, b.z) };
        for (int c = 0; c < 3; ++c) {
            if (c > 0 && cells[c] == cells[c - 1]) continue;
            for (int sIdx : staticCells_[cells[c]]) {
                const auto& s = staticSolids_[static_cast<size_t>(sIdx)];
                float t = 0.0f;
                if (s.hidden) continue; // Lowered for the noses of the cars: the drawn shape is in sight_
                if (RayAABB(a, d, std::min(1.0f, segHit), { s.minX, s.minY, s.minZ }, { s.maxX, s.maxY, s.maxZ }, t)) segHit = std::min(segHit, t);
            }
            for (int sIdx : sightCells_[cells[c]]) {
                float t = 0.0f;
                if (sight_[static_cast<size_t>(sIdx)].Hit(a, b, std::min(1.0f, segHit), t)) segHit = std::min(segHit, t);
            }
        }
        if (segHit <= 1.0f) {
            bestT = t0 + segHit * seg; hitB = -1; hit = true;
            break;
        }
        a = b;
    }

    outHitDist = bestT;
    outHitBuildingIdx = hitB;
    return hit;
}
// ---------------------------------------------------------------------------- Collapses
Matrix CityBuilding::CollapseMatrix(int section) const {
    const Matrix place = MatrixMultiply(MatrixRotateY(yaw), MatrixTranslate(center.x, center.y, center.z));
    const float  q = std::clamp((collapseTimer - 0.40f) / (kDM.collapseDur - 0.40f), 0.0f, 1.0f); // The charges go off first
    if (collapseTimer < 0.0f && collapseTold) { // Shakes harder and harder, the top more than the base
        const float k = std::clamp(1.0f + collapseTimer / std::max(0.1f, collapseDelay), 0.0f, 1.0f), amp = 0.35f + 0.65f * k, t = collapseTimer, s = static_cast<float>(seed % 97u);
        const float lean = std::min(0.012f, 0.45f / std::max(1.0f, height)) * amp;
        const Matrix sway = MatrixMultiply(MatrixRotateX(lean * std::sin(t * 43.0f + s)), MatrixRotateZ(lean * std::sin(t * 37.0f + s * 1.7f)));
        const Matrix jolt = MatrixTranslate(0.10f * amp * std::sin(t * 71.0f + s), -0.10f * amp * std::fabs(std::sin(t * 59.0f)), 0.10f * amp * std::sin(t * 67.0f + s * 0.6f));
        return MatrixMultiply(MatrixMultiply(sway, jolt), place);
    }
    if (q <= 0.0f) return place;
    const float   fx = fallDir.x * cosY - fallDir.y * sinY, fz = fallDir.x * sinY + fallDir.y * cosY; // Local direction
    const float   edge = (std::fabs(fx) * halfW + std::fabs(fz) * halfD) * 0.85f;
    const Vector3 axis{ fz, 0.0f, -fx };
    const int     n = CollapseSections();
    const float   slim = std::clamp(height / (2.6f * edge), 0.35f, 1.0f), total = 1.32f * slim; // A squat building mostly sinks
    auto bend = [&](int upTo) {
        Matrix m = MatrixIdentity();
        for (int i = upTo; i >= 0; --i) {
            const float   w = (i == 0) ? 0.55f : 0.45f / static_cast<float>(n - 1), late = 0.10f * static_cast<float>(i);
            const float   k = std::clamp((q - late) / (1.0f - late), 0.0f, 1.0f), a = total * w * std::min(1.0f, 1.35f * k * k);
            const Vector3 h{ fx * edge, height * static_cast<float>(i) / static_cast<float>(n), fz * edge };
            m = MatrixMultiply(m, MatrixMultiply(MatrixMultiply(MatrixTranslate(-h.x, -h.y, -h.z), MatrixRotate(axis, a)), MatrixTranslate(h.x, h.y, h.z)));
        }
        return m;
    };
    // The floors are crushed one by one, then everything breaks up in the dust
    float sink = height * (1.0f - slim * 0.75f) * q * q + (2.0f * edge + 5.0f) * q * q * q;
    // Tipping over one edge lifts the opposite one: the whole building goes down by as much, so that no part of it ever rises
    float lift = 0.0f;
    for (int s = 0; s < n; ++s) {
        const Matrix b = bend(s);
        for (int c = 0; c < 8; ++c) {
            const Vector3 p{ (c & 1) ? halfW : -halfW, height * static_cast<float>(s + (c >> 2)) / static_cast<float>(n), (c & 2) ? halfD : -halfD };
            lift = std::max(lift, Vector3Transform(p, b).y - p.y);
        }
    }
    sink = std::max(sink, lift);
    const Matrix m = bend(section);
    return MatrixMultiply(MatrixMultiply(m, MatrixTranslate(0.0f, -sink, 0.0f)), place);
}

void CityBuilding::FallRect(float& len, float& half) const {
    const float fx = std::fabs(fallDir.x * cosY - fallDir.y * sinY), fz = std::fabs(fallDir.x * sinY + fallDir.y * cosY);
    len  = fx * halfW + fz * halfD + FallLength() + 1.0f;
    half = fz * halfW + fx * halfD + 1.0f;
}

float CityBuilding::FallWarning() const {
    if (state == CityBuildingState::Rubble || !collapseTold || collapseTimer > kDM.collapseLandStart + 0.35f) return 0.0f;
    return std::clamp((collapseTimer + collapseDelay) / std::max(0.1f, collapseDelay + kDM.collapseLandStart), 0.02f, 1.0f);
}

bool CityBuilding::InFallZone(float x, float z, float pad) const {
    const float dx = x - center.x, dz = z - center.z;
    const float along = dx * fallDir.x + dz * fallDir.y, side = std::fabs(dx * fallDir.y - dz * fallDir.x);
    const float fx = std::fabs(fallDir.x * cosY - fallDir.y * sinY), fz = std::fabs(fallDir.x * sinY + fallDir.y * cosY);
    return along > 0.0f && along < fx * halfW + fz * halfD + FallLength() + pad && side < fz * halfW + fx * halfD + pad;
}

Vector4 CityArena::CollapseClip(const CityBuilding& b) const {
    const Vector3 up = TerrainNormal(b.center.x, b.center.z);
    const float   y0 = TerrainY(b.center.x, b.center.z) - 0.8f, r = b.halfW + b.halfD + b.FallLength();
    float lift = 0.0f; // Steep streets: raised until it stays above the ceiling of every tunnel around
    for (int k = 0; k < 288; ++k) {
        const float   an = static_cast<float>(k % 36) * PI / 18.0f, d = r * static_cast<float>(1 + k / 36) / 8.0f;
        const float   x = b.center.x + std::sin(an) * d, z = b.center.z + std::cos(an) * d;
        const Vector2 q = ToPlan(x, z);
        if (!InTunnelFlat(q.x, q.y, 1.0f)) continue;
        const float py = y0 - (up.x * (x - b.center.x) + up.z * (z - b.center.z)) / up.y;
        lift = std::max(lift, TerrainY(x, z) + kDM.tunnelY + kDM.tunnelClearance + 0.4f - py);
    }
    return { up.x, up.y, up.z, up.x * b.center.x + up.y * (y0 + lift) + up.z * b.center.z };
}

void CityArena::StartCollapse(int buildingIdx, int attackerId, Vector2 fallDir, int chainDepth, float delay) {
    if (buildingIdx < 0 || buildingIdx >= static_cast<int>(buildings_.size())) return;
    CityBuilding& b = buildings_[static_cast<size_t>(buildingIdx)];
    if (b.state != CityBuildingState::Intact) return;
    b.state          = CityBuildingState::Collapsing;
    b.hp             = 0.0f;
    b.collapseTimer  = 0.0f;
    b.lastAttackerId = attackerId;
    b.fallDir        = fallDir;
    b.chainDepth     = chainDepth;
    b.collapseDelay  = delay;
}

// A few cranes over the straight avenues, far from one another
void CityArena::PlaceCranes() {
    cranes_.clear();
    if (city_ == DmCity::TestGrid) return;
    uint32_t rng = seed_ ^ 0xC4A9E001u;
    if (rng == 0u) rng = 1u;
    const size_t first = RngNext(rng) % std::max<size_t>(1, buildings_.size());
    const size_t stride = buildings_.size() % 37u == 0u ? 41u : 37u; // Goes through all of them, whatever their number
    for (size_t n = 0; n < 2 * buildings_.size() && cranes_.size() < 6; ++n) { // The building sites first
        const size_t k = n % buildings_.size();
        const CityBuilding& b = buildings_[(first + k * stride) % buildings_.size()];
        if ((b.style == CityStyle::Skeleton) != (n < buildings_.size()) || b.style == CityStyle::Warehouse) continue;
        if (b.style == CityStyle::Containers || b.height < 20.0f || b.height > 52.0f) continue;
        const Vector2 p = ToPlan(b.center.x, b.center.z);
        for (int axis = 0; axis < 2; ++axis) {
            const float across = axis ? p.y : p.x;
            float av = 1e9f;
            for (int a = 1; a < 7; ++a) if (std::fabs(AvenueCenterCoord(a) - across) < std::fabs(av - across)) av = AvenueCenterCoord(a);
            if (std::fabs(av - across) > 42.0f) continue;
            const Vector2 q = axis ? Vector2{ p.x, av } : Vector2{ av, p.y };
            bool ok = SurfaceAt(q.x, q.y) == Surface::Asphalt;
            for (float s = -60.0f; s <= 60.0f && ok; s += 10.0f) { // Straight street, open sky
                const float u = q.x + (axis ? s : 0.0f), v = q.y + (axis ? 0.0f : s);
                ok = SurfaceAt(u, v) == Surface::Asphalt && !OnRingDeck(u, v, 6.0f) && !OnSlipRoad(u, v, 6.0f) && !InTrench(u, v, 6.0f) && !InCanal(u, v, 8.0f) &&
                     std::fabs(EvalPlanSurface(u, v, 0.0f).y) < 0.3f;
            }
            if (ok) { const Vector3 foot = ToWorld(q.x, q.y); ok = !SampleGroundAndWalls(foot, kDM.craneBallRadius + 1.5f, foot.y).hitWall; } // The ball needs room to land
            for (const CityCrane& o : cranes_) ok = ok && std::hypot(o.plan.x - q.x, o.plan.y - q.y) > 170.0f;
            if (!ok) continue;
            CityCrane c{};
            c.id = static_cast<int>(cranes_.size());
            c.buildingIdx = b.id;
            c.plan = q; c.alongU = axis != 0;
            c.ball = ToWorld(q.x, q.y, 8.0f);
            c.mast = { b.center.x, b.center.y + b.height, b.center.z };
            c.jib  = std::hypot(c.ball.x - c.mast.x, c.ball.z - c.mast.z);
            cranes_.push_back(c);
            break;
        }
    }
}

void CityArena::ApplyBuildingDamage(int buildingIdx, float dmg, int attackerId) {
    if (buildingIdx < 0 || buildingIdx >= static_cast<int>(buildings_.size()) || dmg <= 0.0f) return;
    CityBuilding& b = buildings_[static_cast<size_t>(buildingIdx)];
    if (b.state != CityBuildingState::Intact) return;
    b.hp = std::max(0.0f, b.hp - dmg);
    if (attackerId >= 0) b.lastAttackerId = attackerId;
    if (b.hp <= 0.0f) {
        b.state = CityBuildingState::Collapsing;
        b.collapseTimer = 0.0f;
    }
}

void CityArena::TriggerOvertimeRingCollapse(float safeRadius) {
    for (auto& b : buildings_) {
        if (b.state != CityBuildingState::Intact) continue;
        float dist = std::hypot(b.center.x, b.center.z);
        if (dist > safeRadius + 30.0f) {
            StartCollapse(b.id, -1, { 0.0f, 0.0f }, 2);
        }
    }
}

bool CityArena::DamageExplosiveProp(int propIdx, float dmg, int attackerId) {
    if (propIdx < 0 || propIdx >= static_cast<int>(explosiveProps_.size()) || dmg <= 0.0f) return false;
    ExplosiveProp& ep = explosiveProps_[static_cast<size_t>(propIdx)];
    if (ep.state != ExplosivePropState::Intact) return false;
    ep.hp = std::max(0.0f, ep.hp - dmg);
    if (attackerId >= 0) ep.initiatorId = attackerId;
    if (ep.hp <= 0.0f) {
        ep.state = ExplosivePropState::Fused;
        ep.fuseTimer = kDM.propFuseDelay;
        return true;
    }
    return false;
}

void CityArena::KnockLightProps(Vector3 pos, float radius, Vector3 impulseVel) {
    float rSq = radius * radius;
    for (auto& lp : lightProps_) {
        if (lp.knocked) continue;
        float dx = lp.pos.x - pos.x;
        float dz = lp.pos.z - pos.z;
        if (dx * dx + dz * dz <= rSq && std::fabs(lp.pos.y - pos.y) < 4.0f) {
            lp.knocked = true;
            lp.life = 4.5f;
            lp.vel = { impulseVel.x * 0.9f + dx * 2.5f, 6.5f + std::fabs(impulseVel.x) * 0.12f, impulseVel.z * 0.9f + dz * 2.5f };
            lp.angVel = { 4.2f, 2.5f, -3.6f };
        }
    }
}

// Rebuilding from the seed also puts every knocked light prop back in place
void CityArena::ResetDynamicState() {
    BuildCityLayout();
}
CityArenaValidation CityArena::Validate() const {
    CityArenaValidation v{};
    v.seed           = seed_;
    v.navNodeCount   = static_cast<int>(navNodes_.size());
    v.buildingCount  = static_cast<int>(buildings_.size());
    v.explosiveCount = static_cast<int>(explosiveProps_.size());
    v.plazaCount     = 3;
    v.rampCount      = static_cast<int>(ramps_.size());

    for (const auto& pd : pads_) {
        if (pd.kind == CityPadKind::Weapon) ++v.weaponPadCount;
        else                                ++v.repairPadCount;
    }

    for (const auto& b : buildings_) {
        if (!std::isfinite(b.center.x) || !std::isfinite(b.center.z) || !std::isfinite(b.height) || !std::isfinite(b.hp)) {
            v.hasNaN = true;
        }
    }
    for (const auto& n : navNodes_) {
        if (!std::isfinite(n.pos.x) || !std::isfinite(n.pos.y) || !std::isfinite(n.pos.z)) {
            v.hasNaN = true;
        }
    }

    // BFS full connectivity across all 3 levels
    if (!navNodes_.empty()) {
        std::vector<uint8_t> vis(navNodes_.size(), 0);
        std::queue<int> q;
        vis[0] = 1;
        q.push(0);
        int reached = 0;
        while (!q.empty()) {
            int cur = q.front();
            q.pop();
            ++reached;
            if (navNodes_[static_cast<size_t>(cur)].level == 1)  v.ringReachable = true;
            if (navNodes_[static_cast<size_t>(cur)].level == -1) v.tunnelsReachable = true;
            for (int nb : navNodes_[static_cast<size_t>(cur)].neighbors) {
                if (nb >= 0 && nb < static_cast<int>(navNodes_.size()) && !vis[static_cast<size_t>(nb)]) {
                    vis[static_cast<size_t>(nb)] = 1;
                    q.push(nb);
                }
            }
        }
        v.navConnected = (reached == static_cast<int>(navNodes_.size()));
    }

    return v;
}

} // namespace game
