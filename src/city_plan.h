#pragma once

#include "config.h"

#include <algorithm>
#include <cmath>

// Shapes of the flat city plan shared by the physics (city_arena.cpp) and the meshes (city_ground.cpp)
namespace game {

inline constexpr float kRingCorner  = 110.0f; // Radius of the bends of the ring road
inline constexpr float kLimitCorner = 190.0f; // Radius of the corners of the city limit

// Slip roads: they climb beside the ring road, then merge into it
inline constexpr float kSlipStart  = 168.0f;  // Street end, next to the +/-180 avenues
inline constexpr float kSlipTop    = 72.0f;   // Level with the deck from here
inline constexpr float kSlipEnd    = 24.0f;   // End of the merging lane
inline constexpr float kSlipWidth  = 12.0f;

inline constexpr float kCanalHalf  = 8.0f;
inline constexpr float kCanalBedY  = -1.8f;
inline constexpr float kWaterY     = -1.1f;

inline constexpr float kPavingY    = 0.16f;   // Visual height of the pavements

inline float DeckInner() { return kDM.ringRoadRadius - kDM.ringRoadHalfWidth; }

// Signed distance to a square with rounded corners (negative inside)
inline float RoundSquareDist(float u, float v, float half, float corner) {
    const float ax = std::fabs(u) - (half - corner), az = std::fabs(v) - (half - corner);
    return std::hypot(std::max(ax, 0.0f), std::max(az, 0.0f)) + std::min(std::max(ax, az), 0.0f) - corner;
}

// Outward direction of the same distance
inline Vector2 RoundSquareNormal(float u, float v, float half, float corner) {
    const float ax = std::fabs(u) - (half - corner), az = std::fabs(v) - (half - corner);
    const float su = std::copysign(1.0f, u), sv = std::copysign(1.0f, v);
    if (ax > 0.0f && az > 0.0f) {
        const float l = std::max(0.001f, std::hypot(ax, az));
        return { su * ax / l, sv * az / l };
    }
    return (ax > az) ? Vector2{ su, 0.0f } : Vector2{ 0.0f, sv };
}

inline float RingDist(float u, float v)  { return RoundSquareDist(u, v, kDM.ringRoadRadius, kRingCorner); }
inline constexpr float kEdgeCore = 446.0f; // The outermost avenue and the ring road above it always stay inside the city limit

// Position relative to the closest side of the ring road: a = along the side, lat = distance from the center
struct SidePos { float a, lat; bool domU; };
inline SidePos ToSide(float u, float v) {
    const bool domU = std::fabs(u) > std::fabs(v);
    return { domU ? v : u, domU ? std::fabs(u) : std::fabs(v), domU };
}

inline float SlipHeight(float absA) {
    const float t = std::clamp((kSlipStart - absA) / (kSlipStart - kSlipTop), 0.0f, 1.0f);
    return kDM.ringRoadY * t * t * (3.0f - 2.0f * t);
}

// Inner edge of the slip road, narrowing down once it runs beside the deck
inline float SlipInner(float absA) {
    const float w = kSlipWidth * std::clamp((absA - kSlipEnd) / (kSlipTop - kSlipEnd), 0.0f, 1.0f);
    return DeckInner() - w;
}

inline bool OnSlipRoad(float u, float v, float pad = 0.0f) { // The part that climbs
    const SidePos s = ToSide(u, v);
    const float a = std::fabs(s.a);
    return a > kSlipTop && a <= kSlipStart && s.lat >= DeckInner() - kSlipWidth - pad && s.lat <= DeckInner() + pad;
}

inline bool OnMergeLane(float u, float v, float pad = 0.0f) { // Flat, level with the deck
    const SidePos s = ToSide(u, v);
    const float a = std::fabs(s.a);
    return a >= kSlipEnd && a <= kSlipTop && s.lat >= SlipInner(a) - pad && s.lat <= DeckInner() + pad + 0.5f;
}

inline bool OnRingDeck(float u, float v, float pad = 0.0f) {
    return std::fabs(RingDist(u, v)) <= kDM.ringRoadHalfWidth + pad || OnMergeLane(u, v, pad);
}

// Two orthogonal flat tunnels crossing under the central plaza
inline bool InTunnelFlat(float u, float v, float pad = 0.0f) {
    const float hw = kDM.tunnelHalfWidth + pad;
    return (std::fabs(v) <= hw && std::fabs(u) <= kDM.tunnelFlatHalf) ||
           (std::fabs(u) <= hw && std::fabs(v) <= kDM.tunnelFlatHalf);
}

// Four open-air trenches going from street level down to the tunnels
inline bool InTrench(float u, float v, float pad = 0.0f) {
    const float hw = kDM.tunnelHalfWidth + pad;
    const float au = std::fabs(u), av = std::fabs(v);
    return (av <= hw && au > kDM.tunnelFlatHalf && au < kDM.tunnelTopCoord) ||
           (au <= hw && av > kDM.tunnelFlatHalf && av < kDM.tunnelTopCoord);
}

// Distance to the axis of a diagonal avenue crossing a block (du, dv from its center)
inline float DiagDist(float du, float dv, int dir) { return std::fabs(dir > 0 ? du - dv : du + dv) * 0.70710678f; }

} // namespace game
