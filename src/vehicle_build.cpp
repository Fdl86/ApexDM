#include "vehicle_build.h"
#include "mesh_builder.h"

#include <initializer_list>

namespace game {

namespace {
// Detailed asymmetric spinning wheel (outer face at +X, inner barrel wall at -X, hollow interior for stationary caliper!)
// Spoke style: 0 = F1 10-spoke fine + red sidewall stripe, 1 = GT 5-twin Y-spokes, 2 = Rally 10-spoke reinforced gravel rim
Model BuildDetailedWheelModel(float radius, float width, Color rimCol, Color nutCol,
                              int spokeStyle, float rimRatio, float treadFrac, Color sidewallStripe,
                              int treadStyle, bool hubSpikes) {
    LowPolyBuilder b;
    const int   tireSides = 24, round = 2; // Patterns over 24 steps, each drawn in two so that the tyre looks round
    const float halfW     = width * 0.5f;
    const float treadHW   = halfW * treadFrac;
    const float rimR      = radius * rimRatio;
    const float dishX     = halfW * 0.72f;   // Concave spoke dish depth on outer side (+X)
    const float spokeOutX = halfW * 0.90f;   // Spokes sweep from rim lip inward to hub
    const float spokeInX  = halfW * 0.78f;

    // Matte rubber tread palette (all channels <= 84 -> stays matte rubber in kArcadeFS, clear spinning cues from behind!)
    const Color colGroove      {  14,  16,  20, 255 };
    const Color colTreadDark   {  22,  25,  30, 255 };
    const Color colTreadMid    {  36,  40,  48, 255 };
    const Color colTreadBlock  {  54,  59,  68, 255 };
    const Color colTreadMarker {  74,  80,  90, 255 }; // Subtle wear/compound rubber band cue for rear-view rotation
    const Color colShoulder    {  34,  38,  45, 255 };
    const Color colShoulderHi  {  58,  63,  73, 255 };
    const Color colSidewall    {  30,  33,  40, 255 };
    const Color colSidewallHi  {  48,  52,  62, 255 };
    const Color colBarrel      {  20,  22,  26, 255 };
    const Color rimShade {
        static_cast<unsigned char>(rimCol.r * 0.76f),
        static_cast<unsigned char>(rimCol.g * 0.76f),
        static_cast<unsigned char>(rimCol.b * 0.76f),
        255
    };

    auto ringPt = [](float x, float r, float sn, float cs) {
        return Vector3{ x, sn * r, cs * r };
    };

    // 1. Sculpted 3-band contact tread (distinct per-category lugs/grooves & shoulder ribs so wheel spin pops from behind!)
    const float bandX[4] = { -treadHW, -treadHW * 0.34f, treadHW * 0.34f, treadHW };
    for (int j = 0; j < tireSides * round; ++j) {
        const int i = j / round;
        float a0 = (static_cast<float>(j) / (tireSides * round)) * 2.0f * PI;
        float a1 = (static_cast<float>(j + 1) / (tireSides * round)) * 2.0f * PI;
        float c0 = std::cos(a0), s0 = std::sin(a0);
        float c1 = std::cos(a1), s1 = std::sin(a1);
        Vector3 outHint{ 0.0f, (s0 + s1) * 0.5f, (c0 + c1) * 0.5f };

        for (int band = 0; band < 3; ++band) {
            Color tc = colTreadMid;
            float rMod = radius;

            if (treadStyle == 2) {
                // Rally WRC gravel tire: bold staggered off-road tread blocks with real subtle lug relief
                int phase = (band == 1) ? i : (i + (band == 0 ? 1 : 2));
                bool isLug = ((phase % 3) != 0);
                bool isAnchor = ((i == 0 || i == 12) && band == 1);
                if (isAnchor) {
                    tc   = colTreadMarker;
                    rMod = radius + 0.006f;
                } else if (isLug) {
                    tc   = ((phase % 6) < 3) ? colTreadBlock : colTreadMid;
                    rMod = radius + 0.005f;
                } else {
                    tc   = colGroove;
                    rMod = radius - 0.003f;
                }
            } else if (treadStyle == 1) {
                // GT Sport semi-slick: directional staggered chevron blocks & water evacuation cuts
                int phase = (band == 1) ? i : (i + 1);
                bool isCut = ((phase % 4) == 0);
                bool isCue = ((i == 0 || i == 12) && band != 1) || ((i == 6 || i == 18) && band == 1);
                if (isCue) {
                    tc   = colTreadMarker;
                    rMod = radius + 0.0025f;
                } else if (isCut) {
                    tc   = colGroove;
                    rMod = radius - 0.002f;
                } else {
                    tc   = ((phase % 2) == 0) ? colTreadBlock : colTreadDark;
                    rMod = radius + 0.0015f;
                }
            } else {
                // Formula F1 slick: subtle staggered thermal/wear bands + 2 opposite compound index marks (highly readable in chase & cockpit view!)
                bool isIndexMark = ((i == 0 || i == 12) && band != 1) || ((i == 6 || i == 18) && band == 1);
                int  ribPhase    = (band == 1) ? (i % 4) : ((i + (band == 0 ? 1 : 2)) % 4);
                if (isIndexMark) {
                    tc   = colTreadMarker;
                    rMod = radius + 0.002f;
                } else if (ribPhase == 0) {
                    tc   = colGroove;
                    rMod = radius - 0.0015f;
                } else if (ribPhase == 2) {
                    tc   = colTreadBlock;
                    rMod = radius + 0.0015f;
                } else {
                    tc   = colTreadDark;
                }
            }

            b.SetColor(tc);
            Vector3 q00 = ringPt(bandX[band],     rMod, s0, c0);
            Vector3 q01 = ringPt(bandX[band + 1], rMod, s0, c0);
            Vector3 q11 = ringPt(bandX[band + 1], rMod, s1, c1);
            Vector3 q10 = ringPt(bandX[band],     rMod, s1, c1);
            b.AddQuadOutward(q00, q01, q11, q10, outHint);
        }
    }

    // 2. Both tire sidewalls & shoulders (+X = sculpted outer face, -X = clean inner face)
    for (int side = -1; side <= 1; side += 2) {
        float s       = static_cast<float>(side);
        float xInner  = s * treadHW;
        float xOuter  = s * halfW;
        float xRimLip = s * (halfW * 0.95f);
        bool  isOuter = (side > 0);

        for (int j = 0; j < tireSides * round; ++j) {
        const int i = j / round;
            float a0 = (static_cast<float>(j) / (tireSides * round)) * 2.0f * PI;
            float a1 = (static_cast<float>(j + 1) / (tireSides * round)) * 2.0f * PI;
            float c0 = std::cos(a0), s0 = std::sin(a0);
            float c1 = std::cos(a1), s1 = std::sin(a1);

            // Beveled tire shoulder with alternating tread shoulder notches (visible from rear 3/4 & chase view!)
            bool shoulderNotch = ((i % 3) == 0);
            bool shoulderCue   = (i == 0 || i == 12);
            b.SetColor(shoulderCue ? colTreadMarker : (shoulderNotch ? colShoulderHi : colShoulder));
            Vector3 t0 = ringPt(xInner, radius, s0, c0);
            Vector3 t1 = ringPt(xInner, radius, s1, c1);
            Vector3 w1 = ringPt(xOuter, radius * 0.91f, s1, c1);
            Vector3 w0 = ringPt(xOuter, radius * 0.91f, s0, c0);
            b.AddQuadOutward(t0, t1, w1, w0, { s * 0.45f, (s0 + s1) * 0.5f, (c0 + c1) * 0.5f });

            if (isOuter && sidewallStripe.a > 0) {
                // F1 / Motorsport colored tire sidewall compound ring with 2 opposite lettering breaks (spins visibly!)
                float rHi = rimR + (radius * 0.91f - rimR) * 0.68f;
                float rLo = rimR + (radius * 0.91f - rimR) * 0.46f;
                bool isBreak = (i == 0 || i == 1 || i == 12 || i == 13);
                b.SetColor(colSidewall);
                b.AddQuadOutward(w0, w1, ringPt(xOuter, rHi, s1, c1), ringPt(xOuter, rHi, s0, c0), { s, 0.0f, 0.0f });
                b.SetColor(isBreak ? colSidewallHi : sidewallStripe);
                b.AddQuadOutward(ringPt(xOuter, rHi, s0, c0), ringPt(xOuter, rHi, s1, c1),
                                 ringPt(xOuter, rLo, s1, c1), ringPt(xOuter, rLo, s0, c0), { s, 0.0f, 0.0f });
                b.SetColor(colSidewall);
                b.AddQuadOutward(ringPt(xOuter, rLo, s0, c0), ringPt(xOuter, rLo, s1, c1),
                                 ringPt(xRimLip, rimR, s1, c1), ringPt(xRimLip, rimR, s0, c0), { s, 0.0f, 0.0f });
            } else {
                // Clean matte rubber sidewall with 2 subtle rotating sidewall lettering patches
                bool swMark = isOuter && (i == 0 || i == 1 || i == 12 || i == 13);
                b.SetColor(swMark ? colSidewallHi : colSidewall);
                b.AddQuadOutward(w0, w1, ringPt(xRimLip, rimR, s1, c1), ringPt(xRimLip, rimR, s0, c0), { s, 0.0f, 0.0f });
            }

            // Machined outer rim lip stepping inward to hollow barrel
            b.SetColor(isOuter ? rimCol : rimShade);
            float lipDepthX = isOuter ? (halfW * 0.80f) : (-halfW * 0.84f);
            Vector3 r0 = ringPt(xRimLip, rimR, s0, c0);
            Vector3 r1 = ringPt(xRimLip, rimR, s1, c1);
            Vector3 d1 = ringPt(lipDepthX, rimR * 0.87f, s1, c1);
            Vector3 d0 = ringPt(lipDepthX, rimR * 0.87f, s0, c0);
            b.AddQuadOutward(r0, r1, d1, d0, { s * 0.6f, -(s0 + s1) * 0.35f, -(c0 + c1) * 0.35f });

            // Inner hollow barrel drum connecting outer rim lip to inner rim lip (visible behind spokes!)
            if (isOuter) {
                b.SetColor(colBarrel);
                Vector3 bi0 = ringPt(-halfW * 0.82f, rimR * 0.86f, s0, c0);
                Vector3 bi1 = ringPt(-halfW * 0.82f, rimR * 0.86f, s1, c1);
                b.AddQuadOutward(d0, d1, bi1, bi0, { 0.0f, -(s0 + s1) * 0.5f, -(c0 + c1) * 0.5f });
            }
        }
    }

    // 3. Inner backplate wall (closed cleanly at -X = -halfW*0.80 so wheel never looks hollow from underneath)
    b.SetColor(colBarrel);
    b.AddTube({ -halfW * 0.82f, 0.0f, 0.0f }, { -halfW * 0.74f, 0.0f, 0.0f },
              rimR * 0.86f, rimR * 0.86f, 14, true, false);

    // 4. Outer sculpted alloy spokes (sweeping cleanly from center hub out to rim bead, leaving wide windows for caliper!)
    b.SetColor(rimCol);
    if (spokeStyle == 1) {
        // GT Sport 5-twin Y-spokes (aggressive motorsport concave design)
        const int pairs = 5;
        float spokeR = radius * 0.056f;
        for (int k = 0; k < pairs; ++k) {
            float baseAng = (static_cast<float>(k) / pairs) * 2.0f * PI;
            float spread  = 0.21f; // Y-fork angular split at rim
            Vector3 pHub{ spokeInX, std::sin(baseAng) * (rimR * 0.23f), std::cos(baseAng) * (rimR * 0.23f) };
            Vector3 pMid{ (spokeInX + spokeOutX) * 0.5f, std::sin(baseAng) * (rimR * 0.44f), std::cos(baseAng) * (rimR * 0.44f) };
            b.AddTube(pHub, pMid, spokeR * 1.15f, spokeR * 0.95f, 4, false, false);
            for (int f = -1; f <= 1; f += 2) {
                float rimAng = baseAng + static_cast<float>(f) * spread;
                Vector3 pRim{ spokeOutX, std::sin(rimAng) * (rimR * 0.89f), std::cos(rimAng) * (rimR * 0.89f) };
                b.AddTube(pMid, pRim, spokeR * 0.92f, spokeR * 0.76f, 4, false, false);
            }
        }
    } else if (spokeStyle == 2) {
        // Rally WRC 10-spoke reinforced motorsport multi-spoke + recessed hub ring
        const int numSpokes = 10;
        float spokeR = radius * 0.054f;
        for (int k = 0; k < numSpokes; ++k) {
            float ang = (static_cast<float>(k) / numSpokes) * 2.0f * PI;
            Vector3 pHub{ spokeInX,  std::sin(ang) * (rimR * 0.26f), std::cos(ang) * (rimR * 0.26f) };
            Vector3 pRim{ spokeOutX, std::sin(ang) * (rimR * 0.89f), std::cos(ang) * (rimR * 0.89f) };
            b.AddTube(pHub, pRim, spokeR, spokeR * 0.82f, 4, false, false);
        }
    } else if (spokeStyle == 3) {
        // Armoured disc: closed steel plate, ring of bolts and vent holes
        b.AddTube({ spokeInX * 0.92f, 0.0f, 0.0f }, { spokeOutX, 0.0f, 0.0f }, rimR * 0.90f, rimR * 0.62f, 20, false, true);
        b.SetColor(colBarrel);
        for (int k = 0; k < 8; ++k) {
            const float a = (static_cast<float>(k) / 8.0f) * 2.0f * PI;
            b.AddTube({ spokeOutX, std::sin(a) * rimR * 0.46f, std::cos(a) * rimR * 0.46f }, { spokeOutX * 1.012f, std::sin(a) * rimR * 0.46f, std::cos(a) * rimR * 0.46f },
                      rimR * 0.085f, rimR * 0.085f, 9, false, true);
        }
        b.SetColor(rimShade);
        for (int k = 0; k < 12; ++k) {
            const float a = (static_cast<float>(k) / 12.0f) * 2.0f * PI;
            b.AddTube({ halfW * 0.92f, std::sin(a) * rimR * 0.95f, std::cos(a) * rimR * 0.95f }, { halfW * 1.02f, std::sin(a) * rimR * 0.95f, std::cos(a) * rimR * 0.95f },
                      rimR * 0.045f, rimR * 0.035f, 6, false, true);
        }
        b.SetColor(rimCol);
    } else if (spokeStyle == 4) {
        // Five wide twisted blades
        for (int k = 0; k < 5; ++k) {
            const float a = (static_cast<float>(k) / 5.0f) * 2.0f * PI;
            auto at = [&](float ang, float r, float x) { return Vector3{ x, std::sin(ang) * r, std::cos(ang) * r }; };
            const float r0 = rimR * 0.22f, r1 = rimR * 0.89f, t = halfW * 0.10f;
            b.AddHexahedron(at(a - 0.52f, r0, spokeInX), at(a + 0.52f, r0, spokeInX), at(a + 0.52f, r0, spokeInX + t), at(a - 0.52f, r0, spokeInX + t),
                            at(a - 0.02f, r1, spokeOutX - t), at(a + 0.46f, r1, spokeOutX - t), at(a + 0.46f, r1, spokeOutX), at(a - 0.02f, r1, spokeOutX));
        }
    } else {
        // Formula F1 10 fine forged magnesium spokes + deep aero rim flange
        const int numSpokes = 10;
        float spokeR = radius * 0.048f;
        for (int k = 0; k < numSpokes; ++k) {
            float ang = (static_cast<float>(k) / numSpokes) * 2.0f * PI;
            Vector3 pHub{ spokeInX,  std::sin(ang) * (rimR * 0.24f), std::cos(ang) * (rimR * 0.24f) };
            Vector3 pRim{ spokeOutX, std::sin(ang) * (rimR * 0.88f), std::cos(ang) * (rimR * 0.88f) };
            b.AddTube(pHub, pRim, spokeR * 1.05f, spokeR * 0.78f, 4, false, false);
        }
    }

    // 5. Center hub bell + center-lock nut (or 5 lug bolts on GT/Rally)
    b.SetColor(rimCol);
    b.AddTube({ dishX * 0.85f, 0.0f, 0.0f }, { spokeOutX * 1.02f, 0.0f, 0.0f },
              rimR * 0.27f, rimR * 0.24f, 10, false, true);
    b.SetColor(nutCol);
    b.AddTube({ spokeOutX * 1.01f, 0.0f, 0.0f }, { halfW * 0.99f, 0.0f, 0.0f },
              rimR * 0.14f, rimR * 0.11f, 6, false, true);
    if (hubSpikes) {
        b.AddTube({ halfW * 0.95f, 0.0f, 0.0f }, { halfW + 0.17f, 0.0f, 0.0f }, rimR * 0.15f, 0.004f, 8, false, false);
    }
    if (spokeStyle != 0) {
        // 5 motorsport lug nuts around hub perimeter
        b.SetColor(Color{ 72, 78, 88, 255 });
        for (int i = 0; i < 5; ++i) {
            float a = (static_cast<float>(i) / 5.0f) * 2.0f * PI;
            float rLug = rimR * 0.18f;
            b.AddTube({ spokeOutX * 1.00f, std::sin(a) * rLug, std::cos(a) * rLug },
                      { spokeOutX * 1.05f, std::sin(a) * rLug, std::cos(a) * rLug },
                      rimR * 0.028f, rimR * 0.025f, 5, false, true);
        }
    }

    return b.BuildModel();
}

// Stationary ventilated brake disc + painted monobloc caliper (never rotates with wheelSpin!)
Model BuildBrakeHubModel(float radius, float rimRatio, Color caliperCol, bool caliperAtRear) {
    LowPolyBuilder b;
    const float discR = radius * rimRatio * 0.74f;
    const float hubR  = discR * 0.44f;

    const Color colRotor   { 168, 176, 188, 255 };
    const Color colHat     {  46,  50,  58, 255 };

    // Metallic ventilated brake rotor centered on x=0 (well inside spinning spokes!)
    b.SetColor(colRotor);
    b.AddTube({ -0.018f, 0.0f, 0.0f }, { 0.018f, 0.0f, 0.0f }, discR, discR, 14, true, true);
    // Dark anodized rotor hat
    b.SetColor(colHat);
    b.AddTube({ -0.024f, 0.0f, 0.0f }, { 0.024f, 0.0f, 0.0f }, hubR, hubR, 10, true, true);

    // High-visibility painted brake caliper wrapping cleanly over rotor edge
    b.SetColor(caliperCol);
    float calZ = caliperAtRear ? (-discR * 0.76f) : (discR * 0.76f);
    float calY = discR * 0.34f;
    b.AddBox(0.0f, calY, calZ, 0.095f, discR * 0.56f, discR * 0.36f);
    return b.BuildModel();
}

// ============================================================================
// Bodywork: a few key cross-sections, smoothly interpolated, with real wheel wells cut out
// ============================================================================

struct BodyShape {
    std::array<BodySlice, 9> k{};  // Rear to front
    int   n = 0;
    bool  hard = false;            // Flat armoured panels instead of rounded shoulders
    float wheelZ[2]{}, wheelR[2]{}, wheelY[2]{}, wellR[2]{}, wellIn[2]{};

    // Monotone cubic interpolation: no overshoot between two keys
    BodySlice At(float z) const {
        int i = 0;
        while (i < n - 2 && z > k[static_cast<size_t>(i + 1)].z) ++i;
        const float* p[4];
        BodySlice c[4] = { k[static_cast<size_t>(std::max(0, i - 1))], k[static_cast<size_t>(i)],
                           k[static_cast<size_t>(i + 1)], k[static_cast<size_t>(std::min(n - 1, i + 2))] };
        for (int j = 0; j < 4; ++j) p[j] = &c[j].z;
        const float h = std::max(1e-4f, c[2].z - c[1].z), t = std::clamp((z - c[1].z) / h, 0.0f, 1.0f);
        BodySlice out{};
        float* o = &out.z;
        o[0] = z;
        for (int f = 1; f < 10; ++f) {
            const float d1 = (p[2][f] - p[1][f]) / h;
            if (hard) { o[f] = p[1][f] + d1 * h * t; continue; }
            const float d0 = (c[1].z - c[0].z > 1e-4f) ? (p[1][f] - p[0][f]) / (c[1].z - c[0].z) : d1;
            const float d2 = (c[3].z - c[2].z > 1e-4f) ? (p[3][f] - p[2][f]) / (c[3].z - c[2].z) : d1;
            const float m1 = (d0 * d1 <= 0.0f) ? 0.0f : 2.0f * d0 * d1 / (d0 + d1);
            const float m2 = (d1 * d2 <= 0.0f) ? 0.0f : 2.0f * d1 * d2 / (d1 + d2);
            const float t2 = t * t, t3 = t2 * t;
            o[f] = (2 * t3 - 3 * t2 + 1) * p[1][f] + (t3 - 2 * t2 + t) * h * m1 + (-2 * t3 + 3 * t2) * p[2][f] + (t3 - t2) * h * m2;
        }
        return out;
    }
    float SideX(const BodySlice& s, float y) const {
        if (y <= s.yLow) return s.wLow;
        if (y <= s.yMid) {
            const float t = (y - s.yLow) / std::max(1e-4f, s.yMid - s.yLow);
            return s.wLow + (s.wMid - s.wLow) * (hard ? t : std::sin(t * PI * 0.5f));
        }
        const float t = std::clamp((y - s.yMid) / std::max(1e-4f, s.yTop - s.yMid), 0.0f, 1.0f);
        return s.wTop + (s.wMid - s.wTop) * (hard ? 1.0f - t : std::sqrt(1.0f - t * t));
    }
    static float TopY(const BodySlice& s, float x) {
        const float f = std::clamp(std::fabs(x) / std::max(0.05f, s.wTop), 0.0f, 1.0f);
        return s.yTop + (s.yCrown - s.yTop) * (1.0f - f * f);
    }
    Vector3 Top(float x, float z, float lift = 0.0f) const { return { x, TopY(At(z), x) + lift, z }; }
    Vector3 Side(float y, float z, float lift = 0.0f) const { return { SideX(At(z), y) + lift, y, z }; }
    float ZF() const { return k[static_cast<size_t>(n - 1)].z; }
    float ZR() const { return k[0].z; }
};

constexpr Color kWellDark { 17, 18, 21, 255 };
constexpr Color kDarkSteel{ 44, 48, 58, 255 };
constexpr Color kPlate    { 84, 90, 101, 255 };
constexpr Color kChrome   { 200, 208, 220, 255 };
constexpr Color kRust     { 122, 82, 56, 255 };
constexpr Color kRubber   { 26, 27, 31, 255 };
constexpr Color kHazard   { 214, 164, 30, 255 };
constexpr Color kHeadLens { 255, 250, 232, 255 };
constexpr Color kTailLens { 255, 34, 40, 255 };
constexpr Color kAmber    { 255, 150, 24, 255 };

// The detail shader turns bright saturated colours into lamps: keep plain paint below that threshold
Color Matte(Color c, float maxC = 200.0f) {
    const float m = static_cast<float>(std::max({ c.r, c.g, c.b, static_cast<unsigned char>(1) }));
    const float k = std::min(1.0f, maxC / m);
    return { static_cast<unsigned char>(c.r * k), static_cast<unsigned char>(c.g * k), static_cast<unsigned char>(c.b * k), 255 };
}

using Builder = LowPolyBuilder;

// Skin of the car: ring of 15 points on the left half, mirrored
void SkinBody(Builder& b, const BodyShape& s) {
    constexpr int kRing = 15;
    struct Section { float z, arch; bool well; float in; };
    std::vector<Section> sec;
    const float zR = s.ZR(), zF = s.ZF();
    const int cuts = 34;
    for (int i = 0; i <= cuts; ++i) {
        const float z = zR + (zF - zR) * static_cast<float>(i) / static_cast<float>(cuts);
        bool inWell = false;
        for (int w = 0; w < 2; ++w) inWell = inWell || std::fabs(z - s.wheelZ[w]) < s.wellR[w] + 0.03f;
        if (!inWell) sec.push_back({ z, 0.0f, false, 0.0f });
    }
    for (int w = 0; w < 2; ++w) {
        sec.push_back({ s.wheelZ[w] - s.wellR[w] - 1e-4f, 0.0f, false, 0.0f });
        constexpr int kArc = 14;
        for (int i = 0; i <= kArc; ++i) {
            const float a = PI * (1.0f - static_cast<float>(i) / kArc);
            sec.push_back({ s.wheelZ[w] + s.wellR[w] * std::cos(a), s.wheelY[w] + s.wellR[w] * std::sin(a), true, s.wellIn[w] });
        }
        sec.push_back({ s.wheelZ[w] + s.wellR[w] + 1e-4f, 0.0f, false, 0.0f });
    }
    std::sort(sec.begin(), sec.end(), [](const Section& a, const Section& c) { return a.z < c.z; });

    auto ring = [&](const Section& c) {
        const BodySlice q = s.At(c.z);
        std::array<Vector3, kRing> r{};
        const float a = c.well ? std::min(c.arch, q.yTop - 0.01f) : q.yLow;
        const float in = c.well ? c.in : q.wBot;
        r[0] = { 0.0f, q.yBot, c.z };
        r[1] = { in, q.yBot, c.z };
        r[2] = { in, c.well ? a : q.yBot, c.z };
        r[3] = { s.SideX(q, a), a, c.z };
        const float mid = std::max(a, q.yMid);
        for (int i = 1; i <= 3; ++i) {
            const float y = a + (mid - a) * static_cast<float>(i) / 3.0f;
            r[static_cast<size_t>(3 + i)] = { s.SideX(q, y), y, c.z };
        }
        const float t0 = std::asin(std::clamp((mid - q.yMid) / std::max(1e-4f, q.yTop - q.yMid), 0.0f, 1.0f));
        for (int i = 1; i <= 4; ++i) {
            const float t = t0 + (PI * 0.5f - t0) * static_cast<float>(i) / 4.0f;
            const float y = q.yMid + (q.yTop - q.yMid) * std::sin(t);
            r[static_cast<size_t>(6 + i)] = { s.SideX(q, y), y, c.z };
        }
        for (int i = 1; i <= 4; ++i) {
            const float x = q.wTop * (1.0f - static_cast<float>(i) / 4.0f);
            r[static_cast<size_t>(10 + i)] = { x, BodyShape::TopY(q, x), c.z };
        }
        return r;
    };
    auto mir = [](Vector3 p) { return Vector3{ -p.x, p.y, p.z }; };
    std::vector<std::array<Vector3, kRing>> rings;
    rings.reserve(sec.size());
    for (const auto& c : sec) rings.push_back(ring(c));
    for (size_t i = 0; i + 1 < rings.size(); ++i) {
        const auto& r0 = rings[i]; const auto& r1 = rings[i + 1];
        for (size_t j = 0; j + 1 < kRing; ++j) {
            b.SetColor(j < 3 ? kWellDark : WHITE);
            // Order chosen so that (up the ring) x (forwards) points outwards
            b.AddTri(r0[j], r0[j + 1], r1[j + 1]);
            b.AddTri(r0[j], r1[j + 1], r1[j]);
            b.AddTri(mir(r0[j]), mir(r1[j + 1]), mir(r0[j + 1]));
            b.AddTri(mir(r0[j]), mir(r1[j]), mir(r1[j + 1]));
        }
    }
    b.SetColor(WHITE);
    for (int e = 0; e < 2; ++e) {
        const auto& r = e ? rings.back() : rings.front();
        const Vector3 c{ 0.0f, 0.5f * (r[0].y + r[kRing - 1].y), r[0].z };
        const Vector3 out{ 0.0f, 0.0f, e ? 1.0f : -1.0f };
        for (size_t j = 0; j + 1 < kRing; ++j) {
            b.AddTriOutward(c, r[j], r[j + 1], out);
            b.AddTriOutward(c, mir(r[j]), mir(r[j + 1]), out);
        }
    }
}

// Darker towards the ground: cheap baked occlusion
void ShadeByHeight(Builder& b, float y0, float y1, float dark) {
    for (size_t v = 0; v < b.verts.size() / 3; ++v) {
        const float t = std::clamp((b.verts[v * 3 + 1] - y0) / std::max(0.01f, y1 - y0), 0.0f, 1.0f);
        const float k = dark + (1.0f - dark) * t * t * (3.0f - 2.0f * t);
        for (size_t c = 0; c < 3; ++c) b.cols[v * 4 + c] = static_cast<unsigned char>(static_cast<float>(b.cols[v * 4 + c]) * k);
    }
}

// Plate following the flank, with a visible thickness
void SidePlate(Builder& b, const BodyShape& s, float z0, float z1, float y0, float y1, float t, int segs, int sides = 3) {
    for (int i = 0; i < segs; ++i) {
        const float a = z0 + (z1 - z0) * static_cast<float>(i) / static_cast<float>(segs);
        const float c = z0 + (z1 - z0) * static_cast<float>(i + 1) / static_cast<float>(segs);
        const Vector3 i0 = s.Side(y0, a, -0.04f), i1 = s.Side(y1, a, -0.04f), o0 = s.Side(y0, a, t), o1 = s.Side(y1, a, t);
        const Vector3 j0 = s.Side(y0, c, -0.04f), j1 = s.Side(y1, c, -0.04f), p0 = s.Side(y0, c, t), p1 = s.Side(y1, c, t);
        auto m = [](Vector3 p) { return Vector3{ -p.x, p.y, p.z }; };
        if (sides & 1) b.AddHexahedron(o0, i0, i1, o1, p0, j0, j1, p1);
        if (sides & 2) b.AddHexahedron(m(o0), m(i0), m(i1), m(o1), m(p0), m(j0), m(j1), m(p1));
    }
}

void SideRivets(Builder& b, const BodyShape& s, float z0, float z1, float y0, float y1, float t, int n) {
    for (int i = 0; i < n; ++i) {
        const float z = z0 + (z1 - z0) * (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
        for (float y : { y0, y1 }) {
            const Vector3 p = s.Side(y, z, t);
            b.AddMirroredTube(p, { p.x + 0.022f, p.y, p.z }, 0.026f, 0.018f, 6, false, true);
        }
    }
}

// Panel laid on the bonnet, the boot or the wings (between x0 and x1, mirrored when x0 > 0)
void TopPlate(Builder& b, const BodyShape& s, float z0, float z1, float x0, float x1, float t, int segs, int across = 2) {
    for (int i = 0; i < segs; ++i) for (int j = 0; j < across; ++j) {
        const float a = z0 + (z1 - z0) * static_cast<float>(i) / static_cast<float>(segs);
        const float c = z0 + (z1 - z0) * static_cast<float>(i + 1) / static_cast<float>(segs);
        const float l = x0 + (x1 - x0) * static_cast<float>(j + 1) / static_cast<float>(across);
        const float r = x0 + (x1 - x0) * static_cast<float>(j) / static_cast<float>(across);
        auto put = [&](float xl, float xr) {
            b.AddHexahedron(s.Top(xl, a, -0.03f), s.Top(xr, a, -0.03f), s.Top(xr, a, t), s.Top(xl, a, t),
                            s.Top(xl, c, -0.03f), s.Top(xr, c, -0.03f), s.Top(xr, c, t), s.Top(xl, c, t));
        };
        put(l, r);
        if (x0 > 0.0f) put(-r, -l);
    }
}

// Closed tube bent along a list of points
void Pipe(Builder& b, const std::vector<Vector3>& p, float r, int sides = 8, bool mirrored = false) {
    for (size_t i = 0; i + 1 < p.size(); ++i) {
        if (mirrored) b.AddMirroredTube(p[i], p[i + 1], r, r, sides, true, true);
        else          b.AddTube(p[i], p[i + 1], r, r, sides, true, true);
    }
}

// ============================================================================
// Greenhouse: bulged windscreen, side windows, rear window and roof, with painted frames
// ============================================================================

struct Cabin {
    float zF, xF, yF;        // Base of the windscreen
    float zRF, xRF, yRF;     // Front edge of the roof
    float zRR, xRR, yRR;     // Rear edge of the roof
    float zR, xR, yR;        // Base of the rear window
    float bulge, frame, pillarZ;
    bool  panelSide = false, panelRear = false; // Steel instead of glass behind the doors, or at the back
};

template <typename F>
void PatchGrid(Builder& b, F f, float u0, float u1, float v0, float v1, int nu, int nv, Vector3 out) {
    for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
        const float a = u0 + (u1 - u0) * static_cast<float>(i) / static_cast<float>(nu), c = u0 + (u1 - u0) * static_cast<float>(i + 1) / static_cast<float>(nu);
        const float d = v0 + (v1 - v0) * static_cast<float>(j) / static_cast<float>(nv), e = v0 + (v1 - v0) * static_cast<float>(j + 1) / static_cast<float>(nv);
        b.AddQuadOutward(f(a, d), f(c, d), f(c, e), f(a, e), out);
    }
}

// Painted frame around a pane set slightly back
template <typename F>
void FramedPane(Builder& paint, Builder& glass, F f, float mu, float mv, int nu, int nv, Vector3 out) {
    PatchGrid(paint, f, 0.0f, 1.0f, 0.0f, mv, nu, 1, out);
    PatchGrid(paint, f, 0.0f, 1.0f, 1.0f - mv, 1.0f, nu, 1, out);
    PatchGrid(paint, f, 0.0f, mu, mv, 1.0f - mv, 1, nv, out);
    PatchGrid(paint, f, 1.0f - mu, 1.0f, mv, 1.0f - mv, 1, nv, out);
    const Vector3 back = Vector3Scale(Vector3Normalize(out), -0.014f);
    PatchGrid(glass, [&](float u, float v) { return Vector3Add(f(u, v), back); }, mu, 1.0f - mu, mv, 1.0f - mv, nu, nv, out);
}

struct CabinSurf {
    const Cabin& c;
    Vector3 Wind(float u, float v) const {
        const float x = 1.0f - 2.0f * u, w = c.xF + (c.xRF - c.xF) * v;
        return { x * w, c.yF + (c.yRF - c.yF) * v, c.zF + (c.zRF - c.zF) * v + c.bulge * (1.0f - x * x) };
    }
    Vector3 Rear(float u, float v) const {
        const float x = 1.0f - 2.0f * u, w = c.xR + (c.xRR - c.xR) * v;
        return { x * w, c.yR + (c.yRR - c.yR) * v, c.zR + (c.zRR - c.zR) * v - c.bulge * 0.7f * (1.0f - x * x) };
    }
    // u along the car (0 = front), v upwards, s = side
    Vector3 Flank(float u, float v, float s) const {
        const Vector3 lo{ c.xF + (c.xR - c.xF) * u, c.yF + (c.yR - c.yF) * u, c.zF + (c.zR - c.zF) * u };
        const Vector3 hi{ c.xRF + (c.xRR - c.xRF) * u, c.yRF + (c.yRR - c.yRF) * u, c.zRF + (c.zRR - c.zRF) * u };
        Vector3 p = Vector3Lerp(lo, hi, v);
        p.x += c.bulge * 0.45f * std::sin(v * PI) * std::sin(u * PI);
        p.x *= s;
        return p;
    }
    Vector3 Roof(float u, float v) const {
        const float x = 1.0f - 2.0f * u, w = c.xRF + (c.xRR - c.xRF) * v;
        const float zf = c.zRF + c.bulge * (1.0f - x * x), zr = c.zRR - c.bulge * 0.7f * (1.0f - x * x);
        return { x * w, c.yRF + (c.yRR - c.yRF) * v + 0.06f * (1.0f - x * x) * std::sin((0.12f + 0.76f * v) * PI) , zf + (zr - zf) * v };
    }
};

void BuildCabin(Builder& paint, Builder& glass, Builder& det, const Cabin& c, const CarLook& k) {
    const CabinSurf s{ c };
    paint.SetColor(WHITE);
    glass.SetColor(Color{ 22, 30, 42, 214 });
    const float mv = c.frame * 1.15f, mu = c.frame * 0.85f;
    FramedPane(paint, glass, [&](float u, float v) { return s.Wind(u, v); }, mu, mv, 8, 4, { 0.0f, 0.6f, 1.0f });
    if (c.panelRear) PatchGrid(paint, [&](float u, float v) { return s.Rear(u, v); }, 0.0f, 1.0f, 0.0f, 1.0f, 8, 6, { 0.0f, 0.6f, -1.0f });
    else             FramedPane(paint, glass, [&](float u, float v) { return s.Rear(u, v); }, mu * 1.3f, mv * 1.2f, 8, 4, { 0.0f, 0.6f, -1.0f });
    PatchGrid(paint, [&](float u, float v) { return s.Roof(u, v); }, 0.0f, 1.0f, 0.0f, 1.0f, 8, 6, { 0.0f, 1.0f, 0.0f });
    const float split = c.pillarZ;
    for (float sd : { 1.0f, -1.0f }) {
        FramedPane(paint, glass, [&](float u, float v) { return s.Flank(u * split, v, sd); },
                   c.frame * 0.8f, mv, 4, 4, { sd, 0.25f, 0.0f });
        auto back = [&](float u, float v) { return s.Flank(split + u * (1.0f - split), v, sd); };
        if (c.panelSide) PatchGrid(paint, back, 0.0f, 1.0f, 0.0f, 1.0f, 8, 5, { sd, 0.25f, 0.0f });
        else             FramedPane(paint, glass, back, c.frame * 1.1f, mv, 4, 4, { sd, 0.25f, 0.0f });
    }

    // Interior: dashboard, seats, roll cage, wheel and a driver whose helmet carries the third colour
    det.SetColor(Color{ 24, 26, 31, 255 });
    const float yb = c.yF, h = c.yRF - c.yF, w = c.xF;
    det.AddTaperedBox(w * 0.82f, -w * 0.82f, yb - 0.05f, yb + 0.10f, c.zF - 0.52f, w * 0.82f, -w * 0.82f, yb - 0.05f, yb + 0.02f, c.zF - 0.10f);
    const float zS = std::min(c.zRF - 0.32f, c.zF - 0.98f), xs = w * 0.44f;
    det.AddMirroredTaperedBox(xs + 0.20f, xs - 0.20f, yb - 0.10f, yb + h * 0.66f, zS - 0.20f, xs + 0.21f, xs - 0.21f, yb - 0.10f, yb + h * 0.55f, zS - 0.06f);
    det.SetColor(Color{ 58, 62, 72, 255 });
    const float zt = c.zRR + 0.10f;
    Pipe(det, { { c.xRF * 0.86f, yb - 0.05f, zS - 0.26f }, { c.xRF * 0.82f, c.yRF - 0.06f, zS - 0.26f }, { -c.xRF * 0.82f, c.yRF - 0.06f, zS - 0.26f }, { -c.xRF * 0.86f, yb - 0.05f, zS - 0.26f } }, 0.026f, 6);
    det.AddMirroredTube({ c.xRF * 0.80f, c.yRF - 0.08f, zS - 0.26f }, { c.xRR * 0.72f, yb, std::min(zt, zS - 0.5f) }, 0.022f, 0.022f, 6);
    det.SetColor(Color{ 40, 44, 54, 255 });
    det.AddTaperedBox(xs + 0.20f, xs - 0.20f, yb - 0.08f, yb + h * 0.42f, zS - 0.06f, xs + 0.15f, xs - 0.15f, yb - 0.08f, yb + h * 0.36f, zS + 0.14f);
    det.SetColor(Matte(k.tertiary));
    const float hr = std::min(0.135f, h * 0.30f);
    det.AddHelmet(xs, yb + h * 0.42f + hr * 0.95f, zS + 0.06f, hr);
    det.SetColor(Color{ 12, 14, 18, 255 });
    det.AddHelmetVisor(xs, yb + h * 0.42f + hr * 0.95f, zS + 0.06f, hr);
    det.AddTube({ xs, yb + 0.12f, zS + 0.42f }, { xs, yb + 0.15f, zS + 0.38f }, 0.14f, 0.14f, 12, true, true);

    // Window protections
    const float bar = 0.016f;
    det.SetColor(kDarkSteel);
    auto rod = [&](Vector3 a, Vector3 q, Vector3 out) {
        const Vector3 o = Vector3Scale(Vector3Normalize(out), 0.035f);
        det.AddTube(Vector3Add(a, o), Vector3Add(q, o), bar, bar, 5, true, true);
    };
    if (k.guard == 1) {
        for (int i = 1; i <= 5; ++i) rod(s.Wind(i / 6.0f, 0.04f), s.Wind(i / 6.0f, 0.97f), { 0, 0.5f, 1 });
        for (float v : { 0.06f, 0.95f }) for (int i = 0; i < 6; ++i) rod(s.Wind(i / 6.0f, v), s.Wind((i + 1) / 6.0f, v), { 0, 0.5f, 1 });
        for (float sd : { 1.0f, -1.0f }) for (int i = 0; i < 3; ++i) rod(s.Flank(0.10f, 0.25f + 0.25f * i, sd), s.Flank(split * 0.95f, 0.25f + 0.25f * i, sd), { sd, 0.2f, 0 });
    } else if (k.guard == 2) {
        // Armoured slats: the driver only keeps a narrow view
        det.SetColor(kPlate);
        for (int i = 0; i < 4; ++i) {
            const float v0 = (i < 2) ? 0.05f + 0.19f * i : 0.60f + 0.19f * (i - 2), v1 = v0 + 0.14f;
            for (float sd : { 1.0f, -1.0f }) {
                PatchGrid(det, [&](float u, float v) { Vector3 p = s.Flank(u, v, sd); p.x += sd * 0.035f; return p; }, 0.06f, 0.94f, v0, v1, 6, 1, { sd, 0.2f, 0.0f });
            }
            PatchGrid(det, [&](float u, float v) { return Vector3Add(s.Rear(u, v), { 0, 0.02f, -0.035f }); }, 0.08f, 0.92f, v0, v1, 6, 1, { 0, 0.5f, -1 });
        }
        for (int i : { 1, 3, 5 }) rod(s.Wind(i / 6.0f, 0.04f), s.Wind(i / 6.0f, 0.97f), { 0, 0.5f, 1 });
    }
}

// ============================================================================
// Bolt-on equipment
// ============================================================================

void AddLamp(Builder& d, float x, float y, float z, int style, float s) {
    for (float sd : { 1.0f, -1.0f }) {
        const float cx = x * sd;
        if (style == 0) {
            for (float o : { -0.10f, 0.10f }) {
                d.SetColor(kChrome);   d.AddTube({ cx + o * s, y, z - 0.16f }, { cx + o * s, y, z + 0.02f }, 0.105f * s, 0.098f * s, 14, true, true);
                d.SetColor(kHeadLens); d.AddTube({ cx + o * s, y, z }, { cx + o * s, y, z + 0.045f }, 0.080f * s, 0.055f * s, 14, false, true);
            }
        } else if (style == 1) {
            d.SetColor(kRubber);   d.AddBox(cx, y, z - 0.05f, 0.46f * s, 0.13f * s, 0.16f);
            d.SetColor(kHeadLens); d.AddBox(cx, y + 0.028f * s, z + 0.035f, 0.42f * s, 0.030f * s, 0.03f);
            d.AddBox(cx + sd * 0.16f * s, y - 0.026f * s, z + 0.035f, 0.10f * s, 0.030f * s, 0.03f);
        } else {
            d.SetColor(kDarkSteel); d.AddBox(cx, y, z - 0.05f, 0.40f * s, 0.21f * s, 0.18f);
            d.SetColor(kHeadLens);  d.AddBox(cx, y, z + 0.04f, 0.32f * s, 0.145f * s, 0.03f);
            d.SetColor(kDarkSteel);
            for (int i = -1; i <= 1; ++i) d.AddBox(cx + i * 0.10f * s, y, z + 0.062f, 0.018f, 0.19f * s, 0.018f);
        }
    }
}

void AddFrontGear(Builder& d, int kind, float w, float y, float z, float s, const CarLook& k) {
    d.SetColor(kDarkSteel);
    d.AddMirroredBox(w * 0.52f, y, z + 0.02f, 0.13f, 0.16f * s, 0.34f); // Chassis arms
    if (kind == 0) {
        Pipe(d, { { w * 1.02f, y + 0.10f * s, z - 0.18f }, { w * 0.84f, y + 0.10f * s, z + 0.24f }, { -w * 0.84f, y + 0.10f * s, z + 0.24f }, { -w * 1.02f, y + 0.10f * s, z - 0.18f } }, 0.058f * s, 10);
        Pipe(d, { { w * 0.98f, y - 0.14f * s, z - 0.16f }, { w * 0.82f, y - 0.14f * s, z + 0.24f }, { -w * 0.82f, y - 0.14f * s, z + 0.24f }, { -w * 0.98f, y - 0.14f * s, z - 0.16f } }, 0.050f * s, 10);
        d.AddMirroredTube({ w * 0.50f, y - 0.16f * s, z + 0.24f }, { w * 0.50f, y + 0.30f * s, z + 0.20f }, 0.036f, 0.036f, 8, true, true);
        d.SetColor(kChrome);
        for (int i = -3; i <= 3; ++i) {
            const float x = static_cast<float>(i) * w * 0.27f;
            d.AddTube({ x, y + 0.10f * s, z + 0.26f }, { x, y + 0.13f * s, z + 0.58f }, 0.052f * s, 0.004f, 8, true, false);
        }
        for (int i = -2; i <= 2; ++i) {
            const float x = static_cast<float>(i) * w * 0.33f;
            d.AddTube({ x, y - 0.14f * s, z + 0.26f }, { x, y - 0.17f * s, z + 0.50f }, 0.044f * s, 0.004f, 8, true, false);
        }
    } else if (kind == 1) {
        // V-shaped plough: two curved blades, hazard-striped edge and hydraulic arms
        for (float sd : { 1.0f, -1.0f }) {
            const int n = 7;
            for (int i = 0; i < n; ++i) {
                const float a = static_cast<float>(i) / n, c = static_cast<float>(i + 1) / n;
                auto at = [&](float u, float v, float t) { // u: centre to tip, v: bottom to top
                    return Vector3{ sd * u * w * 1.10f, y - 0.30f * s + v * 0.66f * s, z + 0.66f * s - u * 0.40f * s - 0.22f * s * std::sin(v * PI * 0.85f) + t };
                };
                for (int j = 0; j < 5; ++j) {
                    const float v0 = j / 5.0f, v1 = (j + 1) / 5.0f;
                    d.SetColor(j == 4 ? ((i & 1) ? kHazard : kRubber) : (j == 0 ? kChrome : kPlate));
                    d.AddHexahedron(at(a, v0, -0.045f), at(c, v0, -0.045f), at(c, v1, -0.045f), at(a, v1, -0.045f),
                                    at(a, v0, 0.0f), at(c, v0, 0.0f), at(c, v1, 0.0f), at(a, v1, 0.0f));
                }
            }
        }
        d.SetColor(kChrome);
        d.AddMirroredTube({ w * 0.52f, y + 0.12f * s, z - 0.05f }, { w * 0.44f, y + 0.02f, z + 0.34f * s }, 0.045f, 0.030f, 8, true, true);
    } else if (kind == 2) {
        // Tall bull bar: lamps, mesh and winch
        const float t = y + 0.46f * s;
        Pipe(d, { { w * 0.92f, y - 0.16f * s, z - 0.10f }, { w * 0.80f, y - 0.16f * s, z + 0.22f }, { -w * 0.80f, y - 0.16f * s, z + 0.22f }, { -w * 0.92f, y - 0.16f * s, z - 0.10f } }, 0.052f * s, 10);
        Pipe(d, { { w * 0.92f, y + 0.12f * s, z - 0.10f }, { w * 0.80f, y + 0.12f * s, z + 0.24f }, { -w * 0.80f, y + 0.12f * s, z + 0.24f }, { -w * 0.92f, y + 0.12f * s, z - 0.10f } }, 0.052f * s, 10);
        Pipe(d, { { w * 0.60f, y - 0.16f * s, z + 0.24f }, { w * 0.50f, t, z + 0.10f }, { -w * 0.50f, t, z + 0.10f }, { -w * 0.60f, y - 0.16f * s, z + 0.24f } }, 0.045f * s, 10);
        for (int i = -4; i <= 4; ++i) d.AddTube({ i * w * 0.10f, y - 0.14f * s, z + 0.21f }, { i * w * 0.095f, t, z + 0.10f }, 0.012f, 0.012f, 5);
        d.SetColor(kChrome); d.AddTube({ -0.20f, y - 0.02f, z + 0.30f }, { 0.20f, y - 0.02f, z + 0.30f }, 0.075f * s, 0.075f * s, 12, true, true);
        for (float sd : { 1.0f, -1.0f }) {
            d.SetColor(kDarkSteel); d.AddTube({ sd * w * 0.36f, t + 0.10f * s, z + 0.02f }, { sd * w * 0.36f, t + 0.10f * s, z + 0.14f }, 0.075f * s, 0.105f * s, 12, true, false);
            d.SetColor(kHeadLens);  d.AddTube({ sd * w * 0.36f, t + 0.10f * s, z + 0.12f }, { sd * w * 0.36f, t + 0.10f * s, z + 0.135f }, 0.092f * s, 0.092f * s, 12, false, true);
        }
    } else {
        // Vertical blades welded on an I-beam
        d.AddBox(0.0f, y, z + 0.16f, w * 1.92f, 0.20f * s, 0.12f);
        d.SetColor(kRust); d.AddBox(0.0f, y + 0.12f * s, z + 0.16f, w * 1.96f, 0.035f, 0.18f); d.AddBox(0.0f, y - 0.12f * s, z + 0.16f, w * 1.96f, 0.035f, 0.18f);
        for (int i = -2; i <= 2; ++i) {
            const float x = static_cast<float>(i) * w * 0.44f, len = (0.62f - 0.08f * std::abs(i)) * s;
            d.SetColor(kChrome);
            d.AddHexahedron({ x + 0.022f, y - 0.20f * s, z + 0.20f }, { x - 0.022f, y - 0.20f * s, z + 0.20f }, { x - 0.022f, y + 0.30f * s, z + 0.16f }, { x + 0.022f, y + 0.30f * s, z + 0.16f },
                            { x + 0.004f, y - 0.10f * s, z + 0.20f + len }, { x - 0.004f, y - 0.10f * s, z + 0.20f + len }, { x - 0.004f, y - 0.02f * s, z + 0.24f + len }, { x + 0.004f, y - 0.02f * s, z + 0.24f + len });
            d.SetColor(Matte(k.tertiary, 185.0f));
            d.AddBox(x, y, z + 0.24f, 0.075f, 0.30f * s, 0.05f);
        }
    }
}

// Curved wing blade between -hw and +hw
void WingBlade(Builder& b, float hw, float y, float z, float chord, float thick, float rake) {
    const int n = 6;
    auto prof = [&](float t, float up) { // t: 0 = leading edge (front) .. 1 = trailing edge
        const float camber = rake * t * t;
        const float th = thick * std::sin(std::min(1.0f, 0.18f + t) * PI) + 0.006f;
        return Vector2{ z + chord * (0.5f - t), y + camber + (up > 0.0f ? th : -th * 0.35f) };
    };
    for (int i = 0; i < n; ++i) {
        const float a = static_cast<float>(i) / n, c = static_cast<float>(i + 1) / n;
        const Vector2 t0 = prof(a, 1), t1 = prof(c, 1), l0 = prof(a, -1), l1 = prof(c, -1);
        b.AddHexahedron({ hw, l1.y, l1.x }, { -hw, l1.y, l1.x }, { -hw, t1.y, t1.x }, { hw, t1.y, t1.x },
                        { hw, l0.y, l0.x }, { -hw, l0.y, l0.x }, { -hw, t0.y, t0.x }, { hw, t0.y, t0.x });
    }
}

void AddRearGear(Builder& paint, Builder& d, int kind, float w, float y, float z, float s, const CarLook& k) {
    paint.SetColor(WHITE);
    if (kind == 0) {
        const int n = 6;
        for (int i = 0; i < n; ++i) {
            const float a = -1.0f + 2.0f * i / n, c = -1.0f + 2.0f * (i + 1) / n;
            auto lip = [&](float u, float t) { return Vector3{ u * w * 0.92f, y - 0.03f + (0.04f + 0.17f * t * t) * (1.0f - 0.18f * u * u), z + 0.46f - 0.52f * t + 0.10f * u * u }; };
            for (int j = 0; j < 4; ++j) {
                const float t0 = j / 4.0f, t1 = (j + 1) / 4.0f;
                const Vector3 dn{ 0, -0.05f, 0 };
                paint.AddHexahedron(Vector3Add(lip(c, t1), dn), Vector3Add(lip(a, t1), dn), lip(a, t1), lip(c, t1),
                                    Vector3Add(lip(c, t0), dn), Vector3Add(lip(a, t0), dn), lip(a, t0), lip(c, t0));
            }
        }
        d.SetColor(kTailLens); d.AddBox(0.0f, y + 0.075f, z - 0.045f, w * 0.7f, 0.022f, 0.02f);
    } else if (kind == 1 || kind == 2) {
        const float top = y + (kind == 1 ? 0.44f : 0.56f) * s, hw = w * (kind == 1 ? 1.04f : 0.98f);
        d.SetColor(kDarkSteel);
        for (float sd : { 1.0f, -1.0f }) {
            const float x = sd * w * 0.52f;
            d.AddTaperedBox(x + 0.022f, x - 0.022f, y - 0.10f, top, z - 0.06f, x + 0.022f, x - 0.022f, y - 0.10f, top - 0.05f, z + 0.16f);
        }
        WingBlade(paint, hw, top, z + 0.02f, 0.40f, 0.030f, 0.07f);
        d.SetColor(kDarkSteel); WingBlade(d, hw, top + 0.115f, z - 0.17f, 0.13f, 0.012f, 0.05f);
        if (kind == 2) WingBlade(paint, hw, top - 0.27f * s, z + 0.08f, 0.34f, 0.026f, 0.06f);
        paint.SetColor(WHITE);
        for (float sd : { 1.0f, -1.0f }) {
            const float x = sd * hw, lo = (kind == 2) ? top - 0.36f * s : top - 0.12f;
            paint.AddTaperedBox(x + 0.016f, x - 0.016f, lo, top + 0.18f, z - 0.27f, x + 0.016f, x - 0.016f, lo + 0.03f, top + 0.05f, z + 0.27f);
        }
    } else {
        // Raider rack: tube frame, spare wheel, fuel cans
        d.SetColor(kDarkSteel);
        const float t = y + 0.40f * s;
        Pipe(d, { { w * 0.86f, y - 0.05f, z + 0.62f }, { w * 0.86f, t, z + 0.55f }, { w * 0.86f, t, z - 0.05f }, { w * 0.86f, y - 0.10f, z - 0.05f } }, 0.030f, 8, true);
        for (float zz : { 0.55f, 0.25f, -0.05f }) d.AddTube({ -w * 0.86f, t, z + zz }, { w * 0.86f, t, z + zz }, 0.026f, 0.026f, 8);
        d.SetColor(kRubber); d.AddTube({ w * 0.18f, y + 0.02f, z + 0.24f }, { w * 0.18f, y + 0.24f, z + 0.24f }, 0.36f * s, 0.36f * s, 18, true, true);
        d.SetColor(kPlate);  d.AddTube({ w * 0.18f, y + 0.23f, z + 0.24f }, { w * 0.18f, y + 0.26f, z + 0.24f }, 0.20f * s, 0.17f * s, 12, false, true);
        for (int i = 0; i < 2; ++i) {
            d.SetColor(i ? Color{ 72, 84, 52, 255 } : Color{ 158, 34, 28, 255 });
            const float zz = z + 0.40f - 0.27f * i;
            d.AddBox(-w * 0.56f, y + 0.18f * s, zz, 0.32f, 0.36f * s, 0.15f);
            d.SetColor(kDarkSteel); d.AddBox(-w * 0.56f, y + 0.38f * s, zz, 0.16f, 0.04f, 0.05f); d.AddTube({ -w * 0.56f + 0.12f, y + 0.36f * s, zz }, { -w * 0.56f + 0.15f, y + 0.42f * s, zz }, 0.028f, 0.028f, 8, false, true);
        }
        d.SetColor(Matte(k.tertiary)); d.AddTube({ -w * 0.86f, t, z - 0.05f }, { -w * 0.86f, t + 0.80f, z - 0.16f }, 0.010f, 0.006f, 5);
        d.AddTriOutward({ -w * 0.86f, t + 0.78f, z - 0.16f }, { -w * 0.86f, t + 0.56f, z - 0.13f }, { -w * 0.86f, t + 0.66f, z - 0.50f }, { 1, 0, 0 });
        d.AddTriOutward({ -w * 0.86f, t + 0.78f, z - 0.16f }, { -w * 0.86f, t + 0.56f, z - 0.13f }, { -w * 0.86f, t + 0.66f, z - 0.50f }, { -1, 0, 0 });
    }
}

void AddHoodGear(Builder& paint, Builder& accent, Builder& d, const BodyShape& s, int kind, float z0, float z1, float hw) {
    const float zm = 0.5f * (z0 + z1), len = z1 - z0;
    auto top = [&](float x, float z, float up = 0.0f) { return s.Top(x, z, up); };
    if (kind == 0) {
        d.SetColor(kRubber);
        for (int i = 0; i < 4; ++i) {
            const float z = z0 + len * (0.22f + 0.15f * i);
            TopPlate(d, s, z, z + 0.055f, hw * 0.24f, hw * 0.62f, 0.008f, 1);
        }
        d.SetColor(kDarkSteel);
        for (int i = 0; i < 4; ++i) {
            const float z = z0 + len * (0.22f + 0.15f * i) + 0.055f;
            TopPlate(d, s, z, z + 0.020f, hw * 0.22f, hw * 0.64f, 0.026f, 1);
        }
    } else if (kind == 1) {
        const Vector3 a = top(0, zm - len * 0.26f), c = top(0, zm + len * 0.16f);
        accent.SetColor(WHITE);
        accent.AddTaperedBox(hw * 0.26f, -hw * 0.26f, a.y - 0.08f, a.y + 0.02f, a.z, hw * 0.30f, -hw * 0.30f, c.y - 0.10f, c.y + 0.17f, c.z);
        accent.AddTaperedBox(hw * 0.30f, -hw * 0.30f, c.y + 0.13f, c.y + 0.17f, c.z, hw * 0.28f, -hw * 0.28f, c.y + 0.12f, c.y + 0.15f, c.z + 0.10f);
        d.SetColor(kWellDark); d.AddBox(0.0f, c.y + 0.045f, c.z + 0.004f, hw * 0.52f, 0.145f, 0.012f);
        d.SetColor(kPlate); for (int i = -1; i <= 1; ++i) d.AddBox(i * hw * 0.14f, c.y + 0.045f, c.z + 0.014f, 0.014f, 0.14f, 0.012f);
    } else if (kind == 2) {
        // Supercharger bursting through the bonnet
        const Vector3 c = top(0, zm);
        d.SetColor(kDarkSteel); d.AddBox(0.0f, c.y + 0.02f, zm, 0.44f, 0.12f, 0.62f);
        d.SetColor(kChrome);    d.AddTaperedBox(0.17f, -0.17f, c.y + 0.06f, c.y + 0.19f, zm - 0.25f, 0.17f, -0.17f, c.y + 0.06f, c.y + 0.17f, zm + 0.22f);
        d.SetColor(kDarkSteel); for (int i = 0; i < 6; ++i) d.AddBox(0.0f, c.y + 0.125f, zm - 0.20f + 0.075f * i, 0.36f, 0.12f, 0.018f);
        d.SetColor(kChrome);    d.AddTaperedBox(0.16f, -0.16f, c.y + 0.18f, c.y + 0.24f, zm - 0.20f, 0.19f, -0.19f, c.y + 0.17f, c.y + 0.30f, zm + 0.13f);
        d.SetColor(kWellDark);  d.AddBox(0.0f, c.y + 0.235f, zm + 0.136f, 0.33f, 0.10f, 0.012f);
        d.SetColor(Color{ 190, 40, 34, 255 }); for (float x : { -0.10f, 0.0f, 0.10f }) d.AddTube({ x, c.y + 0.235f, zm + 0.14f }, { x, c.y + 0.235f, zm + 0.155f }, 0.042f, 0.042f, 10, false, true);
        d.SetColor(kPlate);     d.AddTube({ 0.0f, c.y + 0.10f, zm + 0.23f }, { 0.0f, c.y + 0.10f, zm + 0.31f }, 0.085f, 0.085f, 14, true, true);
        d.SetColor(kRubber);    d.AddBox(0.0f, c.y + 0.02f, zm + 0.27f, 0.13f, 0.14f, 0.05f);
        d.SetColor(kChrome);
        for (int i = 0; i < 4; ++i) {
            const float z = zm - 0.20f + 0.13f * i;
            Pipe(d, { { 0.20f, c.y + 0.03f, z }, { 0.32f, c.y + 0.09f, z - 0.01f }, { 0.38f, c.y - 0.01f, z - 0.03f } }, 0.026f, 7, true);
        }
    } else {
        paint.SetColor(WHITE);
        const int n = 7;
        for (int i = 0; i < n; ++i) for (int j = 0; j < 6; ++j) {
            auto dome = [&](float u, float v) {
                const float z = z0 + len * (0.06f + 0.86f * u), x = (-1.0f + 2.0f * v) * hw * (0.34f + 0.10f * u);
                return top(x, z, 0.004f + 0.075f * std::sin(u * PI) * (0.6f + 0.4f * u) * std::pow(std::sin(v * PI), 0.6f));
            };
            const float u0 = static_cast<float>(i) / n, u1 = static_cast<float>(i + 1) / n, v0 = j / 6.0f, v1 = (j + 1) / 6.0f;
            paint.AddQuadOutward(dome(u0, v0), dome(u1, v0), dome(u1, v1), dome(u0, v1), { 0, 1, 0 });
        }
        d.SetColor(kChrome);
        for (float x : { hw * 0.66f }) { const Vector3 p = top(x, z0 + len * 0.88f); d.AddMirroredTube(p, { p.x, p.y + 0.035f, p.z }, 0.030f, 0.024f, 8, false, true); }
    }
}

void AddSideGear(Builder& accent, Builder& d, const BodyShape& s, int kind, const CarLook& k, bool truck) {
    const float z0 = s.wheelZ[0] + s.wellR[0] + 0.05f, z1 = s.wheelZ[1] - s.wellR[1] - 0.05f; // Between the wheels
    const BodySlice m = s.At(0.5f * (z0 + z1));
    accent.SetColor(WHITE);
    SidePlate(accent, s, z0, z1, m.yBot + 0.01f, m.yLow + 0.10f, 0.045f, 5);                  // Sills: always there
    if (kind == 1) {
        const float h = m.yTop - m.yLow;
        d.SetColor(kPlate);
        SidePlate(d, s, z0 + 0.06f, z0 + (z1 - z0) * 0.52f, m.yLow + h * 0.26f, m.yLow + h * 0.80f, 0.040f, 3);
        d.SetColor(kDarkSteel);
        SidePlate(d, s, z0 + (z1 - z0) * 0.55f, z1 - 0.05f, m.yLow + h * 0.20f, m.yLow + h * 0.68f, 0.052f, 3, k.scaleW > 1.0f ? 1 : 3);
        d.SetColor(kRust);
        SideRivets(d, s, z0 + 0.08f, z0 + (z1 - z0) * 0.50f, m.yLow + h * 0.34f, m.yLow + h * 0.72f, 0.040f, 4);
        SideRivets(d, s, z0 + (z1 - z0) * 0.57f, z1 - 0.07f, m.yLow + h * 0.28f, m.yLow + h * 0.60f, 0.052f, 4);
    } else if (kind == 2) {
        const float y = m.yLow + 0.10f, r = truck ? 0.075f : 0.055f;
        const float x = s.SideX(m, y) + r + 0.035f;
        d.SetColor(kChrome);
        Pipe(d, { { x - 0.12f, y + 0.14f, z1 - 0.02f }, { x, y, z1 - 0.18f }, { x, y, z0 + 0.10f } }, r, 12, true);
        d.SetColor(kRubber); d.AddMirroredTube({ x, y, z0 + 0.099f }, { x, y, z0 + 0.092f }, r * 0.72f, r * 0.72f, 12, false, true);
        d.SetColor(kDarkSteel);
        for (int i = 0; i < 9; ++i) { const float z = z0 + 0.34f + (z1 - z0 - 0.75f) * i / 8.0f; d.AddMirroredBox(x + 0.012f, y, z, r * 2.1f, r * 1.5f, 0.045f); }
    } else if (kind == 3) {
        d.SetColor(kDarkSteel);
        const float y = m.yLow + 0.06f, x = s.SideX(m, y) + 0.055f;
        d.AddMirroredTube({ x, y, z0 + 0.05f }, { x, y, z1 - 0.05f }, 0.042f, 0.042f, 8, true, true);
        d.SetColor(kChrome);
        const int n = truck ? 7 : 6;
        for (int i = 0; i < n; ++i) {
            const float z = z0 + 0.15f + (z1 - z0 - 0.30f) * static_cast<float>(i) / static_cast<float>(n - 1);
            d.AddMirroredTube({ x, y, z }, { x + 0.20f, y + 0.015f, z }, 0.036f, 0.003f, 7, true, false);
        }
    }
}

void AddRoofGear(Builder& d, Builder& accent, const Cabin& c, int kind, const CarLook& k) {
    const CabinSurf s{ c };
    if (kind == 1) {
        const Vector3 p = s.Roof(0.5f, 0.05f);
        d.SetColor(kDarkSteel); d.AddBox(0.0f, p.y + 0.055f, p.z - 0.02f, c.xRF * 1.72f, 0.035f, 0.10f);
        const int n = 6;
        for (int i = 0; i < n; ++i) {
            const float x = (-1.0f + 2.0f * (i + 0.5f) / n) * c.xRF * 0.84f;
            d.SetColor(kDarkSteel); d.AddTube({ x, p.y + 0.115f, p.z - 0.07f }, { x, p.y + 0.115f, p.z + 0.03f }, 0.045f, 0.068f, 10, true, false);
            d.SetColor((i == 0 || i == n - 1) ? kAmber : kHeadLens); d.AddTube({ x, p.y + 0.115f, p.z + 0.01f }, { x, p.y + 0.115f, p.z + 0.026f }, 0.060f, 0.060f, 10, false, true);
        }
    } else if (kind == 2) {
        for (float sd : { 1.0f, -0.55f }) {
            const Vector3 p = s.Roof(sd > 0 ? 0.10f : 0.86f, 0.90f);
            d.SetColor(kDarkSteel); d.AddTube(p, { p.x, p.y + 0.07f, p.z }, 0.030f, 0.018f, 8, false, true);
            d.AddTube({ p.x, p.y + 0.06f, p.z }, { p.x + 0.03f * sd, p.y + (sd > 0 ? 0.95f : 0.62f), p.z - 0.24f }, 0.008f, 0.004f, 5);
        }
        d.SetColor(Matte(k.tertiary)); const Vector3 q = s.Roof(0.10f, 0.90f);
        d.AddTube({ q.x + 0.03f, q.y + 0.92f, q.z - 0.235f }, { q.x + 0.031f, q.y + 0.99f, q.z - 0.255f }, 0.022f, 0.022f, 8, true, true);
    } else if (kind == 3) {
        const Vector3 p = s.Roof(0.5f, 0.12f);
        accent.SetColor(WHITE);
        accent.AddTaperedBox(0.15f, -0.15f, p.y - 0.02f, p.y + 0.03f, p.z - 0.26f, 0.19f, -0.19f, p.y - 0.02f, p.y + 0.11f, p.z + 0.02f);
        d.SetColor(kWellDark); d.AddBox(0.0f, p.y + 0.050f, p.z + 0.024f, 0.32f, 0.08f, 0.010f);
    }
}

void AddExhausts(Builder& d, const BodyShape& s, int kind, bool truck) {
    const BodySlice r = s.At(s.ZR());
    const float z = s.ZR(), y = r.yLow + 0.02f, rad = truck ? 0.075f : 0.058f;
    if (kind == 2) {
        const float zS = s.wheelZ[0] + s.wellR[0] * 0.9f;
        const Vector3 b0 = s.Top(s.At(zS).wTop * 0.90f, zS);
        d.SetColor(kChrome);
        Pipe(d, { { b0.x, b0.y - 0.10f, b0.z }, { b0.x, b0.y + 0.62f, b0.z }, { b0.x + 0.05f, b0.y + 0.74f, b0.z - 0.10f } }, rad, 12, true);
        d.SetColor(kDarkSteel);
        d.AddMirroredTube({ b0.x, b0.y + 0.08f, b0.z }, { b0.x, b0.y + 0.46f, b0.z }, rad * 1.45f, rad * 1.45f, 10, true, true);
        return;
    }
    const int per = (kind == 1) ? 2 : 1;
    for (int i = 0; i < per; ++i) {
        const float x = r.wBot * (kind == 1 ? 0.34f : 0.74f) + 0.17f * i;
        d.SetColor(kChrome);  d.AddMirroredTube({ x, y, z + 0.20f }, { x, y + 0.01f, z - 0.10f }, rad, rad * 1.12f, 14, false, false);
        d.SetColor(kWellDark); d.AddMirroredTube({ x, y, z - 0.02f }, { x, y, z - 0.03f }, rad * 1.02f, rad * 1.02f, 14, false, true);
        d.SetColor(kChrome);  d.AddMirroredTube({ x, y + 0.01f, z - 0.10f }, { x, y + 0.01f, z - 0.085f }, rad * 1.12f, rad * 0.84f, 14, false, false);
    }
}

void AddTailLamps(Builder& d, float w, float y, float z, int style, float s) {
    d.SetColor(kRubber); d.AddBox(0.0f, y, z + 0.02f, w * 1.72f, 0.19f * s, 0.06f);
    d.SetColor(kTailLens);
    if (style == 0) {
        d.AddBox(0.0f, y + 0.045f * s, z - 0.015f, w * 1.60f, 0.036f * s, 0.03f);
        d.AddMirroredBox(w * 0.66f, y - 0.03f * s, z - 0.015f, w * 0.28f, 0.05f * s, 0.03f);
    } else if (style == 1) {
        for (float x : { w * 0.70f, w * 0.44f }) {
            d.SetColor(kChrome);   d.AddMirroredTube({ x, y, z + 0.02f }, { x, y, z - 0.03f }, 0.088f * s, 0.088f * s, 14, false, true);
            d.SetColor(kTailLens); d.AddMirroredTube({ x, y, z - 0.028f }, { x, y, z - 0.045f }, 0.070f * s, 0.052f * s, 14, false, true);
        }
    } else {
        for (int i = 0; i < 4; ++i) d.AddMirroredBox(w * (0.78f - 0.10f * i), y, z - 0.015f, w * 0.055f, 0.14f * s, 0.03f);
    }
    d.SetColor(kAmber); d.AddMirroredBox(w * 0.90f, y, z + 0.0f, w * 0.05f, 0.10f * s, 0.05f);
}

BodyShape MakeShape(DmArchetype arch, const CarLook& k) {
    BodyShape s{};
    auto set = [&](std::initializer_list<BodySlice> l) { for (const auto& q : l) s.k[static_cast<size_t>(s.n++)] = q; };
    // Other silhouettes: only the top of a section moves. Wheels, floor and flanks stay, the car keeps its size
    auto change = [&](size_t i, float yTop, float yCrown, float wTop = 0.0f) {
        s.k[i].yTop = yTop; s.k[i].yCrown = yCrown;
        if (wTop > 0.0f) s.k[i].wTop = wTop;
    };
    //          z      wBot   yBot   wLow   yLow   wMid   yMid   wTop   yTop   yCrown
    if (arch == DmArchetype::Interceptor) {
        set({ { -2.30f, 0.66f, 0.34f, 0.74f, 0.40f, 0.84f, 0.62f, 0.70f, 0.82f, 0.84f },
              { -2.08f, 0.74f, 0.25f, 0.88f, 0.34f, 0.96f, 0.62f, 0.76f, 0.93f, 0.92f },
              { -1.38f, 0.78f, 0.20f, 0.92f, 0.30f, 1.00f, 0.62f, 0.80f, 0.98f, 0.93f },
              { -0.55f, 0.78f, 0.18f, 0.88f, 0.27f, 0.90f, 0.56f, 0.72f, 0.86f, 0.89f },
              {  0.35f, 0.78f, 0.18f, 0.88f, 0.27f, 0.90f, 0.54f, 0.72f, 0.81f, 0.86f },
              {  0.92f, 0.78f, 0.18f, 0.88f, 0.27f, 0.94f, 0.54f, 0.76f, 0.82f, 0.79f },
              {  1.40f, 0.76f, 0.19f, 0.88f, 0.28f, 0.97f, 0.54f, 0.78f, 0.84f, 0.70f },
              {  1.95f, 0.70f, 0.19f, 0.84f, 0.27f, 0.90f, 0.45f, 0.72f, 0.64f, 0.58f },
              {  2.30f, 0.60f, 0.22f, 0.70f, 0.27f, 0.76f, 0.36f, 0.62f, 0.44f, 0.45f } });
        if (k.body == 2) {        // Endurance prototype: low crown between tall wheel arches
            change(5, 0.90f, 0.70f); change(6, 0.92f, 0.62f); change(7, 0.66f, 0.50f); change(8, 0.42f, 0.40f);
            change(1, 0.98f, 0.86f); change(2, 1.02f, 0.88f); change(3, 0.90f, 0.86f);
        } else if (k.body == 3) { // Long bonnet, tapered tail
            change(4, 0.84f, 0.92f); change(5, 0.86f, 0.93f); change(6, 0.86f, 0.90f); change(7, 0.70f, 0.78f); change(8, 0.52f, 0.60f);
            change(0, 0.74f, 0.78f, 0.50f); change(1, 0.86f, 0.90f, 0.60f);
        }
        s.wheelZ[0] = -1.38f; s.wheelZ[1] = 1.40f; s.wheelR[0] = 0.40f; s.wheelR[1] = 0.365f;
    } else if (arch == DmArchetype::ArmoredMuscle) {
        set({ { -2.38f, 0.72f, 0.36f, 0.82f, 0.44f, 0.92f, 0.70f, 0.82f, 0.94f, 0.97f },
              { -2.16f, 0.78f, 0.27f, 0.94f, 0.38f, 1.01f, 0.69f, 0.88f, 1.03f, 1.06f },
              { -1.42f, 0.80f, 0.24f, 0.97f, 0.34f, 1.07f, 0.69f, 0.91f, 1.08f, 1.07f },
              { -0.45f, 0.80f, 0.22f, 0.95f, 0.32f, 0.99f, 0.63f, 0.86f, 0.96f, 1.00f },
              {  0.45f, 0.80f, 0.22f, 0.95f, 0.32f, 0.98f, 0.62f, 0.86f, 0.94f, 1.00f },
              {  1.02f, 0.80f, 0.22f, 0.95f, 0.32f, 1.00f, 0.62f, 0.88f, 0.97f, 1.01f },
              {  1.46f, 0.80f, 0.23f, 0.96f, 0.33f, 1.03f, 0.64f, 0.90f, 1.00f, 1.00f },
              {  2.12f, 0.78f, 0.25f, 0.93f, 0.35f, 0.98f, 0.62f, 0.87f, 0.94f, 0.95f },
              {  2.38f, 0.74f, 0.32f, 0.87f, 0.40f, 0.93f, 0.60f, 0.83f, 0.85f, 0.88f } });
        if (k.body == 3) {        // Hot rod: narrow tall bonnet between round wings
            change(4, 1.03f, 1.10f, 0.72f); change(5, 1.07f, 1.16f, 0.58f); change(6, 1.08f, 1.17f, 0.52f); change(7, 1.07f, 1.16f, 0.48f); change(8, 1.03f, 1.11f, 0.45f);
        }
        s.wheelZ[0] = -1.42f; s.wheelZ[1] = 1.46f; s.wheelR[0] = 0.445f; s.wheelR[1] = 0.415f;
    } else {
        s.hard = true;
        set({ { -2.68f, 0.86f, 0.62f, 0.98f, 0.70f, 1.10f, 0.96f, 1.00f, 1.32f, 1.35f },
              { -2.50f, 0.90f, 0.52f, 1.08f, 0.62f, 1.18f, 0.96f, 1.08f, 1.40f, 1.42f },
              { -1.60f, 0.90f, 0.47f, 1.12f, 0.58f, 1.22f, 0.96f, 1.11f, 1.42f, 1.44f },
              { -0.60f, 0.90f, 0.45f, 1.10f, 0.55f, 1.19f, 0.95f, 1.09f, 1.38f, 1.42f },
              {  0.55f, 0.90f, 0.45f, 1.10f, 0.55f, 1.19f, 0.95f, 1.08f, 1.36f, 1.42f },
              {  1.62f, 0.90f, 0.47f, 1.12f, 0.58f, 1.22f, 0.95f, 1.08f, 1.36f, 1.44f },
              {  2.40f, 0.88f, 0.53f, 1.05f, 0.63f, 1.15f, 0.93f, 1.01f, 1.30f, 1.37f },
              {  2.66f, 0.84f, 0.62f, 0.98f, 0.70f, 1.06f, 0.92f, 0.94f, 1.16f, 1.20f } });
        if (k.body == 2) {        // Tractor: long narrow bonnet
            change(4, 1.40f, 1.44f, 0.98f); change(5, 1.44f, 1.50f, 0.84f); change(6, 1.42f, 1.48f, 0.78f); change(7, 1.36f, 1.40f, 0.74f);
        } else if (k.body == 3) { // Wedge: the bonnet dives to the bumper
            change(5, 1.33f, 1.36f); change(6, 1.13f, 1.16f); change(7, 0.98f, 1.00f);
        }
        s.wheelZ[0] = -1.60f; s.wheelZ[1] = 1.62f; s.wheelR[0] = 0.575f; s.wheelR[1] = 0.560f;
    }
    for (int i = 0; i < s.n; ++i) {
        BodySlice& q = s.k[static_cast<size_t>(i)];
        for (float* w : { &q.wBot, &q.wLow, &q.wMid, &q.wTop }) *w *= k.scaleW;
        for (float* y : { &q.yTop, &q.yCrown }) *y = q.yMid + (*y - q.yMid) * (1.0f + (k.scaleH - 1.0f) * 2.0f);
    }
    return s;
}

} // namespace

void BuildCarModels(VehicleModelSet& out, DmArchetype arch, const CarLook& k) {
    const bool racer = (arch == DmArchetype::Interceptor), truck = (arch == DmArchetype::Juggernaut);
    BodyShape s = MakeShape(arch, k);

    // Wheels first: the wells are cut around them
    const float wWid[2] = { truck ? 0.46f : (racer ? 0.36f : 0.37f), truck ? 0.44f : (racer ? 0.29f : 0.31f) }; // Rear, front
    float wheelX[2];
    for (int w = 0; w < 2; ++w) {
        const BodySlice q = s.At(s.wheelZ[w]);
        s.wheelY[w] = s.wheelR[w];
        s.wellR[w]  = s.wheelR[w] + (truck ? 0.10f : 0.055f);
        wheelX[w]   = q.wMid - wWid[w] * 0.5f + 0.045f;
        s.wellIn[w] = wheelX[w] - wWid[w] * 0.5f - (w == 1 ? 0.10f : 0.05f);
    }

    Builder paint, accent, cabPaint, cabDet, det, glass, front, rearPaint, rear, mirL, mirR;
    SkinBody(paint, s);

    Cabin c{};
    if (racer)      c = {  0.96f, 0.64f, 0.77f,  0.16f, 0.50f, 1.19f, -0.62f, 0.48f, 1.18f, -1.62f, 0.60f, 0.90f, 0.13f, 0.085f, 0.50f };
    else if (truck) c = {  1.02f, 0.99f, 1.37f,  0.66f, 0.88f, 1.86f, -0.72f, 0.88f, 1.88f, -0.92f, 0.99f, 1.38f, 0.05f, 0.130f, 0.52f };
    else            c = {  0.50f, 0.78f, 0.95f, -0.06f, 0.61f, 1.40f, -0.86f, 0.58f, 1.39f, -1.86f, 0.72f, 1.03f, 0.10f, 0.100f, 0.52f };
    bool  roofTail = false;  // Estate and van: no boot, the rear equipment stands on the roof
    float turretV  = 0.56f;  // Place of the cannon along the roof
    if (racer) {
        if (k.body == 1)      { c = { 0.96f, 0.64f, 0.77f,  0.14f, 0.53f, 1.27f, -1.78f, 0.52f, 1.25f, -2.14f, 0.64f, 0.90f, 0.09f, 0.085f, 0.38f }; roofTail = true; turretV = 0.24f; }
        else if (k.body == 2)   c = { 1.24f, 0.54f, 0.72f,  0.50f, 0.38f, 1.10f, -0.34f, 0.35f, 1.09f, -1.50f, 0.32f, 0.88f, 0.17f, 0.085f, 0.46f };
        else if (k.body == 3)   c = { -0.08f, 0.62f, 0.89f, -0.44f, 0.50f, 1.14f, -1.25f, 0.46f, 1.12f, -1.80f, 0.52f, 0.90f, 0.09f, 0.090f, 0.52f };
    } else if (truck) {
        if (k.body == 1)      { c = { 1.52f, 1.00f, 1.38f,  1.16f, 0.90f, 1.90f, -2.32f, 0.90f, 1.90f, -2.54f, 1.00f, 1.40f, 0.04f, 0.130f, 0.31f }; roofTail = true; turretV = 0.38f; c.panelSide = c.panelRear = true; }
        else if (k.body == 2)   c = { 0.28f, 0.98f, 1.41f,  0.02f, 0.87f, 1.93f, -1.04f, 0.87f, 1.95f, -1.20f, 0.98f, 1.41f, 0.05f, 0.130f, 0.54f };
        else if (k.body == 3) { c = { 1.60f, 1.02f, 1.34f,  0.10f, 0.82f, 1.96f, -0.62f, 0.82f, 1.95f, -2.46f, 1.02f, 1.40f, 0.04f, 0.110f, 0.50f }; c.panelRear = true; }
    } else {
        if (k.body == 1)        c = { 0.62f, 0.80f, 0.96f,  0.08f, 0.63f, 1.41f, -0.74f, 0.62f, 1.41f, -0.94f, 0.76f, 0.99f, 0.08f, 0.100f, 0.56f };
        else if (k.body == 2) { c = { 0.50f, 0.78f, 0.95f, -0.04f, 0.66f, 1.50f, -2.00f, 0.65f, 1.52f, -2.24f, 0.77f, 1.02f, 0.07f, 0.095f, 0.40f }; roofTail = true; turretV = 0.26f; }
        else if (k.body == 3)   c = { -0.14f, 0.74f, 1.03f, -0.36f, 0.64f, 1.31f, -1.28f, 0.60f, 1.29f, -1.78f, 0.68f, 1.05f, 0.07f, 0.120f, 0.52f };
    }
    for (float* x : { &c.xF, &c.xRF, &c.xRR, &c.xR }) *x *= k.scaleW;
    for (float* z : { &c.zF, &c.zRF, &c.zRR, &c.zR }) *z += k.cabShift;
    for (float* y : { &c.yRF, &c.yRR }) *y = c.yF + (*y - c.yF) * (1.0f + (k.scaleH - 1.0f) * 1.5f);
    BuildCabin(cabPaint, glass, cabDet, c, k);
    AddRoofGear(cabDet, cabPaint, c, k.roof, k);

    const float zF = s.ZF(), zR = s.ZR(), sc = racer ? 0.80f : (truck ? 1.30f : 1.0f);
    const BodySlice nose = s.At(zF), tail = s.At(zR);

    // Truck bed: sloped armoured box behind the cabin
    float deckY = BodyShape::TopY(tail, 0.0f);
    if (truck && k.body == 0) {
        const float y0 = 1.36f, y1 = 1.70f, w0 = 1.04f * k.scaleW, w1 = 0.92f * k.scaleW;
        paint.SetColor(WHITE);
        paint.AddHexahedron({ w0, y0, -2.52f }, { -w0, y0, -2.52f }, { -w1, y1, -2.36f }, { w1, y1, -2.36f },
                            { w0, y0, -1.00f }, { -w0, y0, -1.00f }, { -w1, y1, -1.04f }, { w1, y1, -1.04f });
        det.SetColor(kDarkSteel);
        for (int i = 0; i < 4; ++i) det.AddBox(0.0f, y1 + 0.02f, -2.18f + 0.33f * i, w1 * 1.90f, 0.045f, 0.07f);
        det.AddMirroredTaperedBox(w0 + 0.02f, w0 - 0.10f, 1.42f, 1.60f, -2.20f, w0 + 0.02f, w0 - 0.10f, 1.42f, 1.60f, -1.95f);
        det.AddMirroredTaperedBox(w0 + 0.02f, w0 - 0.10f, 1.42f, 1.60f, -1.62f, w0 + 0.02f, w0 - 0.10f, 1.42f, 1.60f, -1.37f);
        deckY = y1;
    } else if (truck && k.body == 2) { // Bare chassis deck with its coupling plate
        deckY = s.Top(0.0f, -1.9f).y;
        det.SetColor(kDarkSteel);
        for (int i = 0; i < 5; ++i) det.AddBox(0.0f, deckY + 0.015f, -2.42f + 0.27f * i, 1.80f * k.scaleW, 0.04f, 0.10f);
        det.SetColor(kPlate); det.AddTube({ 0.0f, deckY + 0.02f, -1.62f }, { 0.0f, deckY + 0.09f, -1.62f }, 0.42f, 0.40f, 18, false, true);
    } else if (!truck && !racer && k.body == 1) { // Pick-up: rails around a dark bed
        const float w0 = 0.90f * k.scaleW, w1 = 0.78f * k.scaleW, y0 = 0.94f, y1 = 1.25f;
        paint.SetColor(WHITE);
        paint.AddMirroredTaperedBox(w0, w1, y0, y1 - 0.03f, -2.26f, w0, w1, y0, y1, -0.98f);
        paint.AddTaperedBox(w0, -w0, y0, y1 - 0.03f, -2.32f, w0, -w0, y0, y1 - 0.03f, -2.24f);
        det.SetColor(kWellDark); TopPlate(det, s, -2.24f, -1.00f, -w1, w1, 0.012f, 4, 6);
        det.SetColor(kDarkSteel); det.AddMirroredTube({ 0.5f * (w0 + w1), y1 + 0.03f, -2.16f }, { 0.5f * (w0 + w1), y1 + 0.05f, -1.04f }, 0.026f, 0.026f, 8, true, true);
    } else if (racer && k.body == 2) { // Twin fins on the rear wings
        paint.SetColor(WHITE);
        const float x = 0.70f * k.scaleW;
        paint.AddMirroredTaperedBox(x + 0.018f, x - 0.018f, 0.80f, 1.46f, -2.28f, x + 0.018f, x - 0.018f, 0.86f, 0.96f, -1.00f);
    }
    // Bonnet, flanks, exhausts. The racer has its engine behind: louvres on the rear deck too
    const float hoodBack = c.zF + c.bulge + 0.04f, hoodFront = truck ? 2.36f : (racer ? 1.95f : 2.14f);
    AddHoodGear(paint, accent, det, s, k.hood, hoodBack, hoodFront, s.At(0.5f * (hoodBack + hoodFront)).wTop);
    if (racer) {
        det.SetColor(kRubber);
        if (!roofTail) for (int i = 0; i < 5; ++i) TopPlate(det, s, -2.02f + 0.075f * i, -1.975f + 0.075f * i, -0.46f, 0.46f, 0.010f, 1, 4);
        for (float sd : { 1.0f, -1.0f }) { // Side air intakes
            const Vector3 p = s.Side(0.64f, -0.72f);
            det.SetColor(kWellDark); det.AddTaperedBox(sd * p.x + 0.012f, sd * p.x - 0.012f, 0.52f, 0.78f, -0.86f, sd * p.x + 0.012f, sd * p.x - 0.012f, 0.60f, 0.72f, -0.46f);
        }
    }
    AddSideGear(accent, det, s, k.side, k, truck);
    AddExhausts(det, s, k.exhaust, truck);

    // Wheel arch flares, bolted all around
    if (k.flares) {
        det.SetColor(truck ? kDarkSteel : Color{ 32, 34, 40, 255 });
        for (int w = 0; w < 2; ++w) {
            const BodySlice q = s.At(s.wheelZ[w]);
            const float xo = q.wMid + (truck ? 0.10f : 0.055f);
            det.AddMirroredWheelArch(s.wheelZ[w], s.wheelY[w], s.wellR[w] - 0.004f, s.wellR[w] + (truck ? 0.085f : 0.050f), s.wellIn[w] + 0.12f, xo, q.yLow + 0.02f, 14, -6.0f, 186.0f);
            det.SetColor(kRust);
            for (int i = 0; i < 7; ++i) {
                const float a = PI * (0.08f + 0.84f * i / 6.0f), rr = s.wellR[w] + (truck ? 0.042f : 0.024f);
                const float y = s.wheelY[w] + std::sin(a) * rr, z = s.wheelZ[w] + std::cos(a) * rr;
                det.AddMirroredTube({ xo - 0.01f, y, z }, { xo + 0.010f, y, z }, 0.015f, 0.011f, 6, false, true);
            }
            det.SetColor(truck ? kDarkSteel : Color{ 32, 34, 40, 255 });
        }
    }

    // Nose: grille, bumper, lamps
    const float gy0 = nose.yBot + 0.03f, gy1 = nose.yTop - 0.04f, gw = nose.wTop * (racer ? 1.30f : 1.12f);
    det.SetColor(kWellDark); det.AddBox(0.0f, 0.5f * (gy0 + gy1), zF + 0.004f, gw, gy1 - gy0, 0.02f);
    det.SetColor(truck ? kPlate : kChrome);
    const int slats = truck ? 7 : (racer ? 2 : 5);
    for (int i = 0; i < slats; ++i) {
        if (truck) det.AddBox((static_cast<float>(i) - 3.0f) * gw / 7.6f, 0.5f * (gy0 + gy1), zF + 0.022f, 0.050f, gy1 - gy0 + 0.02f, 0.04f);
        else       det.AddBox(0.0f, gy0 + (gy1 - gy0) * (static_cast<float>(i) + 0.5f) / static_cast<float>(slats), zF + 0.018f, gw, 0.014f, 0.022f);
    }
    accent.SetColor(WHITE);
    accent.AddTaperedBox(nose.wLow * 1.04f, -nose.wLow * 1.04f, nose.yBot - 0.05f, nose.yBot + 0.05f, zF - 0.30f,
                         nose.wLow * 0.96f, -nose.wLow * 0.96f, nose.yBot - 0.05f, nose.yBot + 0.01f, zF + 0.12f); // Splitter
    float lampX, lampY, lampZ;
    if (racer) { lampZ = 1.98f; lampX = 0.60f * k.scaleW; lampY = s.Top(lampX, lampZ).y - 0.015f; }
    else       { lampZ = zF + 0.02f; lampX = nose.wTop * (truck ? 0.80f : 0.76f); lampY = nose.yTop - (truck ? 0.13f : 0.12f); }
    AddLamp(det, lampX, lampY, lampZ, k.headlight, racer ? 0.80f : (truck ? 1.15f : 0.95f));

    // Tail
    const float tailY = 0.5f * (tail.yMid + tail.yTop) + 0.02f;
    AddTailLamps(det, tail.wTop, tailY, zR - 0.015f, k.taillight, racer ? 0.85f : (truck ? 1.35f : 1.0f));
    det.SetColor(kDarkSteel);
    det.AddTaperedBox(tail.wMid * 0.98f, -tail.wMid * 0.98f, tail.yLow, tail.yLow + 0.15f * sc, zR - 0.12f, tail.wMid * 1.02f, -tail.wMid * 1.02f, tail.yLow, tail.yLow + 0.15f * sc, zR + 0.10f);
    if (racer) for (int i = -2; i <= 2; ++i) det.AddTaperedBox(i * 0.20f + 0.012f, i * 0.20f - 0.012f, 0.20f, 0.36f, zR - 0.10f, i * 0.20f + 0.012f, i * 0.20f - 0.012f, 0.22f, 0.30f, zR + 0.25f);
    det.SetColor(Color{ 186, 188, 178, 255 }); det.AddBox(0.0f, tail.yLow + 0.075f * sc, zR - 0.125f, 0.40f, 0.10f, 0.012f);

    // Detachable parts
    AddFrontGear(front, k.front, nose.wMid * (racer ? 1.10f : 1.0f), nose.yBot + (truck ? 0.22f : (racer ? 0.14f : 0.20f)), zF + 0.04f, sc, k);
    const CabinSurf roof{ c };
    const float rearZ = roofTail ? c.zRR + 0.10f : (truck ? -2.30f : zR + 0.20f);
    const float rearY = roofTail ? c.yRR + 0.01f : (truck ? deckY : s.Top(0.0f, rearZ).y);
    AddRearGear(rearPaint, rear, k.rear, roofTail ? c.xRR : tail.wTop * (truck ? 0.90f : 1.0f), rearY, rearZ, roofTail ? 0.60f : (truck ? 1.15f : 1.0f), k);

    // Mirrors: stalk, painted-steel shell and glass
    const float mz = c.zF - (truck ? 0.10f : 0.24f), my = c.yF + (truck ? 0.18f : 0.12f), mx = c.xF + (truck ? 0.26f : 0.27f);
    for (float sd : { 1.0f, -1.0f }) {
        Builder& m = (sd > 0.0f) ? mirL : mirR;
        m.SetColor(kDarkSteel);
        m.AddTube({ sd * (c.xF - 0.04f), my - 0.05f, mz }, { sd * (mx - 0.06f), my, mz }, 0.020f, 0.016f, 7);
        const float h = truck ? 0.17f : 0.075f;
        m.AddTaperedBox(sd * mx + 0.10f, sd * mx - 0.10f, my - h, my + h, mz - 0.05f, sd * mx + 0.07f, sd * mx - 0.07f, my - h * 0.7f, my + h * 0.7f, mz + 0.09f);
        m.SetColor(kChrome); m.AddBox(sd * mx, my, mz - 0.053f, 0.17f, h * 1.7f, 0.006f);
    }

    ShadeByHeight(paint, 0.15f, nose.yMid + 0.12f, 0.45f);
    ShadeByHeight(accent, 0.10f, nose.yMid + 0.05f, 0.55f);
    for (Builder* b : { &paint, &accent, &cabPaint, &rearPaint, &glass }) b->SmoothNormals(38.0f);
    for (Builder* b : { &det, &cabDet, &front, &rear, &mirL, &mirR })     b->SmoothNormals(33.0f);

    out.primaryBody      = paint.BuildModel();
    out.accentBody       = accent.BuildModel();
    out.cabinPrimaryBody = cabPaint.BuildModel();
    out.cabinDetailBody  = cabDet.BuildModel();
    out.detailBody       = det.BuildModel();
    out.glassBody        = glass.BuildModel();

    out.turretPivot = roof.Roof(0.5f, turretV);
    out.mountSide   = Vector3Add(roof.Roof(0.02f, turretV), { racer ? 0.10f : 0.02f, 0.14f, 0.0f });
    out.mountRear   = truck ? Vector3{ 0.0f, deckY + 0.03f, -1.45f } : s.Top(0.0f, zR + (racer ? 0.46f : 0.44f), 0.02f);
    if (roofTail)                 out.mountRear = Vector3Add(roof.Roof(0.5f, racer ? 0.80f : 0.76f), { 0.0f, 0.02f, 0.0f });
    else if (truck && k.body == 3) out.mountRear = Vector3Add(roof.Rear(0.5f, 0.56f), { 0.0f, 0.03f, 0.0f });

    {
        const BodySlice at = s.At(truck ? -0.45f : -0.30f);
        out.mountFlank = { at.wTop + (truck ? 0.17f : 0.15f), at.yTop + (racer ? 0.10f : 0.13f), truck ? -0.45f : -0.30f };
        out.mountFlare = { out.mountFlank.x * 0.74f, out.mountRear.y, out.mountRear.z - 0.12f };
        if (roofTail)                             out.mountFlare = { c.xRR * 0.80f, c.yRR + 0.02f, c.zRR + 0.34f };
        else if (racer && k.body == 2)            out.mountFlare.x = 0.48f;
        else if (!racer && !truck && k.body == 1) out.mountFlare = { 0.84f * k.scaleW, 1.26f, -1.90f };
        const Vector3 back = roof.Roof(0.5f, 0.98f);
        out.mountTop   = { 0.0f, std::max(back.y, out.turretPivot.y - 0.05f), out.turretPivot.z - 0.74f };
        out.mountNose  = { 0.0f, nose.yBot + (truck ? 0.20f : 0.14f), zF + 0.10f };
        // Accessories: on top of whatever is really there, scoop, ram or tail lamps
        auto reach = [](std::initializer_list<const Builder*> from, int axis, float sign, float start, Vector3 lo, Vector3 hi) {
            float best = start;
            for (const Builder* b : from) for (size_t i = 0; i + 2 < b->verts.size(); i += 3) {
                const float* p = &b->verts[i];
                if (p[0] < lo.x || p[0] > hi.x || p[1] < lo.y || p[1] > hi.y || p[2] < lo.z || p[2] > hi.z) continue;
                best = sign > 0.0f ? std::max(best, p[axis]) : std::min(best, p[axis]);
            }
            return best;
        };
        const float hz = zF - (truck ? 0.34f : 0.30f), hy = s.Top(0.0f, hz).y;
        out.mountHood   = { 0.0f, reach({ &paint, &accent, &det }, 1, 1.0f, hy, { -0.20f, hy - 0.05f, hz - 0.16f }, { 0.20f, hy + 0.30f, hz + 0.16f }) - 0.01f, hz };
        const float barTop = reach({ &front }, 1, 1.0f, 0.0f, { -0.30f, 0.0f, zF - 0.05f }, { 0.30f, 1.0f, zF + 1.2f }); // Bumper, blade or spikes
        const float gy = std::max(0.5f * (gy0 + gy1) + (truck ? 0.04f : 0.02f), barTop + 0.03f);
        out.mountGrille = { 0.0f, gy, reach({ &front }, 2, 1.0f, zF + 0.05f, { -0.55f, gy - 0.14f, zF - 0.2f }, { 0.55f, gy + 0.14f, zF + 1.2f }) + 0.03f };
        const float ty = 0.5f * (tail.yLow + tail.yTop) + 0.10f;
        out.mountTail   = { 0.0f, ty, reach({ &det, &paint }, 2, -1.0f, zR, { -0.25f, ty - 0.25f, zR - 0.6f }, { 0.25f, ty + 0.35f, zR + 0.3f }) + 0.01f };
    }
    out.frontPart.detail = front.BuildModel();
    out.frontPart.pivot  = { 0.0f, nose.yBot + 0.2f, zF + 0.05f };
    out.frontPart.valid  = true;
    out.rearPart.primary = rearPaint.BuildModel(); // Empty for the cargo rack
    out.rearPart.detail  = rear.BuildModel();
    out.rearPart.pivot   = { 0.0f, rearY + 0.15f, rearZ };
    out.rearPart.valid   = true;
    out.mirrorLeft.detail  = mirL.BuildModel();
    out.mirrorLeft.pivot   = { mx, my, mz };
    out.mirrorLeft.valid   = true;
    out.mirrorRight.detail = mirR.BuildModel();
    out.mirrorRight.pivot  = { -mx, my, mz };
    out.mirrorRight.valid  = true;

    const int tread = racer ? 1 : 2;
    const float rim = truck ? 0.56f : 0.62f;
    out.frontWheel = BuildDetailedWheelModel(s.wheelR[1], wWid[1], k.rim, kChrome, k.rimStyle, rim, 0.74f, { 0, 0, 0, 0 }, tread, k.hubSpikes);
    out.rearWheel  = BuildDetailedWheelModel(s.wheelR[0], wWid[0], k.rim, kChrome, k.rimStyle, rim, 0.74f, { 0, 0, 0, 0 }, tread, k.hubSpikes);
    out.frontHub   = BuildBrakeHubModel(s.wheelR[1], rim, Matte(k.caliper), true);
    out.rearHub    = BuildBrakeHubModel(s.wheelR[0], rim, Matte(k.caliper), false);
    out.wheels = {{
        { {  wheelX[1], s.wheelR[1], s.wheelZ[1] }, s.wheelR[1], wWid[1], true  },
        { { -wheelX[1], s.wheelR[1], s.wheelZ[1] }, s.wheelR[1], wWid[1], true  },
        { {  wheelX[0], s.wheelR[0], s.wheelZ[0] }, s.wheelR[0], wWid[0], false },
        { { -wheelX[0], s.wheelR[0], s.wheelZ[0] }, s.wheelR[0], wWid[0], false }
    }};

    out.cockpitEyeOffset = { 0.0f, c.yRF - 0.06f + (k.hood == 2 ? (!racer && !truck && k.body == 3 ? 0.42f : 0.16f) : 0.0f), c.zF - (truck ? 0.30f : 0.42f) };
    out.mirrorEyeOffset  = { 0.0f, c.yRF + 0.70f, c.zRR };
    out.headlights[0]    = { {  lampX, lampY, lampZ + 0.06f } };
    out.headlights[1]    = { { -lampX, lampY, lampZ + 0.06f } };
    out.taillights[0]    = { {  tail.wTop * 0.66f, tailY, zR - 0.08f } };
    out.taillights[1]    = { { -tail.wTop * 0.66f, tailY, zR - 0.08f } };
    out.exhaustPos       = { tail.wBot * (k.exhaust == 1 ? 0.42f : 0.74f), tail.yLow + 0.03f, zR - 0.12f };
    out.doorLines        = { c.zF - 0.16f, Vector3Lerp({ 0, 0, c.zF }, { 0, 0, c.zR }, c.pillarZ).z, s.At(0.0f).yLow + 0.12f, hoodBack + 0.02f };
    const float roofTop  = std::max(c.yRF, c.yRR) + 0.03f;
    out.flagTops         = { roofTop, c.panelRear ? roofTop : std::max(1.15f, truck ? deckY + 0.02f : 0.0f) };
}

// ============================================================================
// Weapons, projectiles and pickups (shared by every car)
// ============================================================================

namespace {

Model Finish(Builder& b, float crease = 33.0f) { b.SmoothNormals(crease); return b.BuildModel(); }

// Solid of revolution along +Z: list of (z, radius)
void Lathe(Builder& b, float x, float y, std::initializer_list<Vector2> prof, int sides) {
    const Vector2* p = prof.begin();
    for (size_t i = 0; i + 1 < prof.size(); ++i) b.AddTube({ x, y, p[i].x }, { x, y, p[i + 1].x }, p[i].y, p[i + 1].y, sides, i == 0, i + 2 == prof.size());
}

void Fins(Builder& b, float r, float span, float z0, float z1, float sweep, float rot = 0.0f) {
    for (int i = 0; i < 4; ++i) {
        const float a = rot + static_cast<float>(i) * PI * 0.5f;
        const Vector3 o{ std::cos(a), std::sin(a), 0.0f }, t{ -o.y * 0.008f, o.x * 0.008f, 0.0f };
        auto q = [&](float rr, float z, float sd) { return Vector3{ o.x * rr + t.x * sd, o.y * rr + t.y * sd, z }; };
        b.AddHexahedron(q(r, z0, 1), q(r, z0, -1), q(r + span, z0 - sweep, -1), q(r + span, z0 - sweep, 1),
                        q(r, z1, 1), q(r, z1, -1), q(r + span, z0 + 0.35f * (z1 - z0) - sweep, -1), q(r + span, z0 + 0.35f * (z1 - z0) - sweep, 1));
    }
}

} // namespace

void BuildWeaponModels(WeaponModelSet& out) {
    // Rotary cannon: turntable, armoured cradle, ammunition drum with its feed chute, six barrels
    {
        Builder b;
        b.SetColor(kDarkSteel);
        b.AddTube({ 0, -0.06f, 0 }, { 0, 0.05f, 0 }, 0.30f, 0.27f, 20, false, true);
        b.SetColor(kPlate);
        b.AddTube({ 0, 0.05f, 0 }, { 0, 0.10f, 0 }, 0.21f, 0.19f, 16, false, true);
        for (int i = 0; i < 10; ++i) { const float a = 2 * PI * i / 10.0f; b.SetColor(kChrome); b.AddTube({ std::cos(a) * 0.24f, 0.04f, std::sin(a) * 0.24f }, { std::cos(a) * 0.24f, 0.062f, std::sin(a) * 0.24f }, 0.016f, 0.012f, 6, false, true); }
        b.SetColor(kDarkSteel);
        b.AddMirroredTaperedBox(0.17f, 0.125f, 0.08f, 0.34f, -0.18f, 0.17f, 0.125f, 0.08f, 0.38f, 0.12f);   // Yoke
        b.SetColor(kPlate);
        b.AddTaperedBox(0.115f, -0.115f, 0.17f, 0.40f, -0.36f, 0.125f, -0.125f, 0.16f, 0.43f, 0.14f);        // Receiver
        b.SetColor(kDarkSteel);
        b.AddTube({ 0, kGatlingAxisY, -0.52f }, { 0, kGatlingAxisY, -0.34f }, 0.075f, 0.105f, 14, true, false); // Motor
        b.AddBox(0.0f, 0.445f, -0.10f, 0.10f, 0.035f, 0.30f);
        for (float sd : { 1.0f, -1.0f }) { // Sloped gun shields
            b.SetColor(kPlate);
            b.AddHexahedron({ sd * 0.20f, 0.10f, 0.10f }, { sd * 0.46f, 0.06f, -0.06f }, { sd * 0.43f, 0.46f, -0.14f }, { sd * 0.20f, 0.56f, 0.02f },
                            { sd * 0.20f, 0.10f, 0.13f }, { sd * 0.46f, 0.06f, -0.03f }, { sd * 0.43f, 0.46f, -0.11f }, { sd * 0.20f, 0.56f, 0.05f });
            b.SetColor(kRust);
            for (float y : { 0.18f, 0.40f }) b.AddTube({ sd * 0.36f, y, -0.01f }, { sd * 0.37f, y, 0.035f }, 0.016f, 0.012f, 6, false, true);
        }
        b.SetColor(Color{ 70, 78, 58, 255 });
        b.AddTube({ -0.20f, 0.24f, -0.30f }, { -0.44f, 0.24f, -0.30f }, 0.17f, 0.17f, 18, true, true);       // Drum
        b.SetColor(kDarkSteel);
        for (float x : { -0.24f, -0.40f }) b.AddTube({ x, 0.24f, -0.30f }, { x - 0.02f, 0.24f, -0.30f }, 0.180f, 0.180f, 18, true, true);
        for (int i = 0; i < 6; ++i) { // Belt of cartridges
            const float t = i / 5.0f, y = 0.40f + 0.06f * std::sin(t * PI);
            b.SetColor(Color{ 184, 142, 54, 255 });
            b.AddTube({ -0.30f + 0.22f * t, y, -0.24f + 0.16f * t }, { -0.30f + 0.22f * t, y, -0.10f + 0.16f * t }, 0.017f, 0.012f, 7, true, true);
        }
        out.turretBase = Finish(b);

        Builder g; // Built around its own axis: spins true
        g.SetColor(Color{ 112, 118, 130, 255 });
        for (int i = 0; i < 6; ++i) {
            const float a = i * PI / 3.0f, x = std::cos(a) * 0.066f, y = std::sin(a) * 0.066f;
            g.AddTube({ x, y, 0.12f }, { x, y, kGatlingMuzzleZ }, 0.0225f, 0.0205f, 9, false, false);
            g.SetColor(kWellDark); g.AddTube({ x, y, kGatlingMuzzleZ - 0.012f }, { x, y, kGatlingMuzzleZ - 0.010f }, 0.018f, 0.018f, 9, false, true);
            g.SetColor(Color{ 112, 118, 130, 255 });
        }
        g.SetColor(kDarkSteel);
        g.AddTube({ 0, 0, 0.10f }, { 0, 0, 0.26f }, 0.108f, 0.100f, 16, true, true);
        g.AddTube({ 0, 0, 0.62f }, { 0, 0, 0.67f }, 0.098f, 0.098f, 16, true, true);
        g.AddTube({ 0, 0, 1.00f }, { 0, 0, 1.06f }, 0.098f, 0.098f, 16, true, true);
        g.SetColor(kHazard); g.AddBox(0.0f, 0.099f, 0.18f, 0.045f, 0.018f, 0.09f); // Mark that makes the spin readable
        out.turretBarrel = Finish(g);
    }
    // Unguided rocket
    {
        Builder b;
        b.SetColor(Color{ 92, 104, 74, 255 }); Lathe(b, 0, 0, { { -0.44f, 0.050f }, { -0.40f, 0.062f }, { 0.20f, 0.062f } }, 14);
        b.SetColor(kHazard);                   Lathe(b, 0, 0, { { 0.02f, 0.064f }, { 0.07f, 0.064f } }, 14);
        b.SetColor(Color{ 186, 38, 30, 255 }); Lathe(b, 0, 0, { { 0.20f, 0.072f }, { 0.28f, 0.076f }, { 0.40f, 0.056f }, { 0.50f, 0.012f } }, 14);
        b.SetColor(kDarkSteel); Lathe(b, 0, 0, { { -0.50f, 0.052f }, { -0.44f, 0.034f } }, 12);
        b.SetColor(kPlate); Fins(b, 0.055f, 0.085f, -0.42f, -0.20f, 0.05f, PI * 0.25f);
        out.rocket = Finish(b);
    }
    // Homing missile: longer, white, glass seeker head, two sets of fins
    {
        Builder b;
        b.SetColor(Color{ 214, 218, 224, 255 }); Lathe(b, 0, 0, { { -0.62f, 0.060f }, { -0.58f, 0.078f }, { 0.42f, 0.078f } }, 16);
        b.SetColor(Color{ 176, 30, 112, 255 });  Lathe(b, 0, 0, { { 0.20f, 0.081f }, { 0.28f, 0.081f } }, 16); Lathe(b, 0, 0, { { -0.44f, 0.081f }, { -0.40f, 0.081f } }, 16);
        b.SetColor(kDarkSteel); Lathe(b, 0, 0, { { 0.42f, 0.078f }, { 0.52f, 0.070f } }, 16); Lathe(b, 0, 0, { { -0.68f, 0.062f }, { -0.62f, 0.040f } }, 12);
        b.SetColor(Color{ 255, 60, 170, 255 });  Lathe(b, 0, 0, { { 0.52f, 0.066f }, { 0.59f, 0.052f }, { 0.64f, 0.014f } }, 16);
        b.SetColor(kPlate); Fins(b, 0.075f, 0.120f, -0.58f, -0.28f, 0.06f, PI * 0.25f); Fins(b, 0.075f, 0.070f, 0.08f, 0.22f, 0.03f, PI * 0.25f);
        out.missile = Finish(b);
    }
    // Shell of the orbital mortar: fat, golden, red band, four fins
    {
        Builder b;
        b.SetColor(Color{ 212, 172, 60, 255 }); Lathe(b, 0, 0, { { -0.20f, 0.034f }, { -0.08f, 0.070f }, { 0.14f, 0.074f }, { 0.27f, 0.050f }, { 0.36f, 0.010f } }, 14);
        b.SetColor(Color{ 190, 40, 30, 255 });  Lathe(b, 0, 0, { { 0.06f, 0.0755f }, { 0.12f, 0.0765f } }, 14);
        b.SetColor(kDarkSteel); Lathe(b, 0, 0, { { -0.34f, 0.026f }, { -0.20f, 0.034f } }, 10); Fins(b, 0.030f, 0.066f, -0.34f, -0.20f, 0.02f, PI * 0.25f);
        out.microRocket = Finish(b);
    }
    // Proximity mine: spiked steel shell with a sensor dome
    {
        Builder b;
        b.SetColor(kDarkSteel); b.AddTube({ 0, 0.0f, 0 }, { 0, 0.09f, 0 }, 0.46f, 0.52f, 20, true, false); b.AddTube({ 0, 0.09f, 0 }, { 0, 0.20f, 0 }, 0.52f, 0.34f, 20, false, true);
        b.SetColor(kHazard);
        for (int i = 0; i < 20; i += 2) {
            const float a0 = 2 * PI * i / 20.0f, a1 = 2 * PI * (i + 1) / 20.0f;
            b.AddQuadOutward({ std::cos(a0) * 0.50f, 0.115f, std::sin(a0) * 0.50f }, { std::cos(a1) * 0.50f, 0.115f, std::sin(a1) * 0.50f },
                             { std::cos(a1) * 0.40f, 0.183f, std::sin(a1) * 0.40f }, { std::cos(a0) * 0.40f, 0.183f, std::sin(a0) * 0.40f }, { 0, 1, 0 });
        }
        b.SetColor(kChrome);
        for (int i = 0; i < 8; ++i) { const float a = 2 * PI * i / 8.0f; b.AddTube({ std::cos(a) * 0.48f, 0.09f, std::sin(a) * 0.48f }, { std::cos(a) * 0.68f, 0.15f, std::sin(a) * 0.68f }, 0.035f, 0.004f, 7, true, false); }
        b.SetColor(kPlate); b.AddTube({ 0, 0.19f, 0 }, { 0, 0.25f, 0 }, 0.20f, 0.17f, 16, false, true);
        b.SetColor(kDarkSteel); b.AddTube({ 0, 0.25f, 0 }, { 0, 0.31f, 0 }, 0.10f, 0.05f, 12, false, true);
        out.mine = Finish(b);
    }
    // Launchers, one per car: 0 = slim and faired, 1 = standard, 2 = armoured
    for (int k = 0; k < 3; ++k) {
        const Color shell = k == 0 ? Color{ 64, 70, 82, 255 } : (k == 1 ? Color{ 84, 92, 66, 255 } : Color{ 104, 96, 78, 255 });
        { // Two rocket tubes, one above the other
            Builder b;
            for (float y : { -0.115f, 0.115f }) {
                b.SetColor(shell);      b.AddTube({ 0, y, -0.56f }, { 0, y, 0.52f }, 0.108f, 0.108f, 18, false, false); b.AddTube({ 0, y, 0.52f }, { 0, y, -0.40f }, 0.094f, 0.094f, 18, false, false);
                b.SetColor(kDarkSteel); b.AddTube({ 0, y, 0.46f }, { 0, y, 0.55f }, 0.118f, 0.118f, 18, false, false);  b.AddTube({ 0, y, -0.64f }, { 0, y, -0.52f }, 0.088f, 0.118f, 18, false, false);
                b.SetColor(kWellDark);  b.AddTube({ 0, y, -0.42f }, { 0, y, -0.40f }, 0.094f, 0.094f, 18, true, true);
            }
            b.SetColor(kDarkSteel);
            for (float z : { -0.26f, 0.24f }) b.AddBox(0, 0, z, 0.25f, 0.12f, 0.07f);
            b.AddBox(0, -0.27f, 0, 0.09f, 0.14f, 0.44f);
            b.SetColor(kHazard); b.AddBox(0, 0, 0.50f, 0.17f, 0.035f, 0.05f);
            if (k == 0) { b.SetColor(shell); b.AddTaperedBox(0.022f, -0.022f, 0.21f, 0.36f, -0.52f, 0.010f, -0.010f, 0.21f, 0.23f, 0.10f); }
            if (k == 2) {
                b.SetColor(kPlate);
                for (float x : { -0.15f, 0.15f }) b.AddBox(x, 0, -0.03f, 0.035f, 0.50f, 0.92f);
                b.AddBox(0, 0.255f, -0.03f, 0.33f, 0.035f, 0.92f);
                b.SetColor(kRust); for (float z : { -0.38f, 0.0f, 0.34f }) for (float y : { -0.18f, 0.18f }) { b.AddBox(0.172f, y, z, 0.02f, 0.045f, 0.045f); b.AddBox(-0.172f, y, z, 0.02f, 0.045f, 0.045f); }
            }
            out.rocketPod[k] = Finish(b);
        }
        { // Twin missile launcher on a turntable
            Builder b;
            b.SetColor(kDarkSteel);
            b.AddTube({ 0, -0.34f, 0 }, { 0, 0.02f, 0 }, 0.17f, 0.15f, 16, true, true); b.AddTube({ 0, 0.00f, 0 }, { 0, 0.05f, 0 }, 0.24f, 0.22f, 18, true, true);
            b.AddBox(0, 0.13f, 0, 0.12f, 0.20f, 0.30f);
            for (float x : { -0.21f, 0.21f }) { b.AddBox(x, 0.185f, 0.0f, 0.08f, 0.05f, 1.02f); b.AddBox(x, 0.155f, -0.02f, 0.13f, 0.05f, 0.30f); }
            b.SetColor(shell); b.AddBox(0, 0.17f, 0, 0.44f, 0.05f, 0.16f); b.AddBox(0, 0.17f, -0.34f, 0.44f, 0.04f, 0.08f);
            b.SetColor(kHazard); for (float x : { -0.21f, 0.21f }) b.AddBox(x, 0.213f, 0.46f, 0.085f, 0.012f, 0.08f);
            b.SetColor(Color{ 60, 220, 255, 255 }); b.AddBox(0, 0.24f, 0.20f, 0.07f, 0.06f, 0.05f); // Seeker eye
            if (k >= 1) { b.SetColor(shell); for (float x : { -0.36f, 0.36f }) b.AddTaperedBox(x + 0.018f, x - 0.018f, 0.14f, 0.40f, -0.46f, x + 0.018f, x - 0.018f, 0.14f, 0.32f, 0.30f); }
            if (k == 2) { b.SetColor(kPlate); b.AddBox(0, 0.455f, -0.10f, 0.78f, 0.035f, 0.76f); b.AddBox(0, 0.30f, -0.02f, 0.03f, 0.30f, 0.70f); b.AddBox(0.37f, 0.40f, -0.10f, 0.04f, 0.10f, 0.76f); b.AddBox(-0.37f, 0.40f, -0.10f, 0.04f, 0.10f, 0.76f); }
            out.missileRail[k] = Finish(b);
        }
        { // Orbital mortar: three tubes in a row, golden. It stands up on the side of the car once out
            Builder b;
            b.SetColor(Color{ 190, 146, 44, 255 });
            for (float x : { -0.135f, 0.135f }) b.AddBox(x, 0, -0.05f, 0.03f, 0.78f, 0.62f);
            for (float y : { -0.385f, 0.385f }) b.AddBox(0, y, -0.05f, 0.30f, 0.03f, 0.62f);
            b.SetColor(kDarkSteel); b.AddBox(0, 0, -0.35f, 0.28f, 0.78f, 0.05f);
            for (float y : { -0.12f, 0.12f }) b.AddBox(0, y, 0.20f, 0.26f, 0.02f, 0.10f);
            for (float y : { -0.24f, 0.0f, 0.24f }) {
                b.SetColor(kChrome);   b.AddTube({ 0, y, 0.24f }, { 0, y, 0.40f }, 0.118f, 0.118f, 14, false, false); b.AddTube({ 0, y, 0.40f }, { 0, y, -0.20f }, 0.102f, 0.102f, 14, false, false);
                b.SetColor(kHazard);   b.AddTube({ 0, y, 0.30f }, { 0, y, 0.34f }, 0.121f, 0.121f, 14, false, false);
                b.SetColor(kWellDark); b.AddTube({ 0, y, -0.22f }, { 0, y, -0.20f }, 0.102f, 0.102f, 14, true, true);
            }
            if (k == 2) { b.SetColor(kPlate); for (float x : { -0.165f, 0.165f }) b.AddBox(x, 0, -0.05f, 0.035f, 0.64f, 0.46f); }
            out.orbitalPod[k] = Finish(b);
        }
    }
    { // Mine dispenser: four posts around the stack, slide towards the road, and its hatch
        Builder b;
        b.SetColor(kDarkSteel); b.AddBox(0, -0.02f, 0, 0.92f, 0.06f, 0.86f);
        for (float x : { -0.42f, 0.42f }) for (float z : { -0.36f, 0.36f }) b.AddBox(x, 0.32f, z, 0.05f, 0.66f, 0.05f);
        for (float x : { -0.42f, 0.42f }) { b.AddBox(x, 0.64f, 0, 0.05f, 0.05f, 0.76f); b.AddBox(x, 0.30f, 0, 0.03f, 0.05f, 0.76f); }
        b.SetColor(kPlate); b.AddBox(0, 0.32f, 0.40f, 0.86f, 0.62f, 0.03f);
        for (float x : { -0.30f, 0.30f }) b.AddHexahedron({ x - 0.04f, -0.01f, -0.42f }, { x + 0.04f, -0.01f, -0.42f }, { x + 0.04f, 0.03f, -0.42f }, { x - 0.04f, 0.03f, -0.42f },
                                                         { x - 0.04f, -0.36f, -0.80f }, { x + 0.04f, -0.36f, -0.80f }, { x + 0.04f, -0.32f, -0.80f }, { x - 0.04f, -0.32f, -0.80f });
        out.mineRack = Finish(b);
        Builder h; // Hinged at its bottom edge
        h.SetColor(kPlate); h.AddBox(0, 0.13f, 0, 0.82f, 0.26f, 0.03f);
        h.SetColor(kHazard); for (int i = -2; i <= 2; ++i) h.AddBox(i * 0.16f, 0.13f, -0.018f, 0.06f, 0.20f, 0.01f);
        out.mineHatch = Finish(h);
    }
    { // Flare ejector: six short tubes in a box
        Builder b;
        b.SetColor(kDarkSteel); b.AddBox(0, 0.06f, 0, 0.22f, 0.13f, 0.20f);
        for (int i = 0; i < 6; ++i) {
            const float x = -0.065f + 0.065f * static_cast<float>(i % 3), y = 0.035f + 0.055f * static_cast<float>(i / 3);
            b.SetColor(Color{ 226, 96, 40, 255 }); b.AddTube({ x, y, -0.10f }, { x, y, -0.135f }, 0.024f, 0.024f, 9, false, true);
        }
        out.flareBox = Finish(b);
    }
    { // Blade of the ram, one metre wide on each side: scaled to the car
        Builder b;
        for (float sd : { 1.0f, -1.0f }) {
            b.SetColor(kPlate);
            b.AddHexahedron({ 0, -0.16f, 0.42f }, { sd * 1.0f, -0.12f, 0.02f }, { sd * 1.0f, 0.26f, 0.0f }, { 0, 0.34f, 0.30f },
                            { 0, -0.16f, 0.36f }, { sd * 1.0f, -0.12f, -0.05f }, { sd * 1.0f, 0.26f, -0.07f }, { 0, 0.34f, 0.24f });
            b.SetColor(kChrome);
            for (int i = 0; i < 4; ++i) { const float x = sd * (0.12f + 0.26f * static_cast<float>(i)), z = 0.36f - 0.40f * std::fabs(x); b.AddTube({ x, 0.06f, z }, { x * 1.04f, 0.05f, z + 0.52f }, 0.060f, 0.004f, 9, true, false); }
            b.SetColor(kDarkSteel); b.AddBox(sd * 0.55f, 0.0f, -0.10f, 0.08f, 0.10f, 0.40f);
            b.SetColor(kHazard);    b.AddHexahedron({ 0, 0.30f, 0.335f }, { sd * 1.0f, 0.22f, 0.012f }, { sd * 1.0f, 0.26f, 0.010f }, { 0, 0.34f, 0.31f },
                                                    { 0, 0.30f, 0.30f }, { sd * 1.0f, 0.22f, -0.02f }, { sd * 1.0f, 0.26f, -0.02f }, { 0, 0.34f, 0.28f });
        }
        out.ramBlade = Finish(b);
    }
    {
        Builder b; // Switch: two arrows chasing each other around a ring
        b.SetColor(kDarkSteel); b.AddTube({ 0, 0, 0 }, { 0, 0.08f, 0 }, 0.20f, 0.16f, 16, false, true); b.AddTube({ 0, 0.08f, 0 }, { 0, 0.15f, 0 }, 0.05f, 0.04f, 10, false, true);
        b.SetColor(Color{ 184, 104, 255, 255 });
        for (int half = 0; half < 2; ++half) {
            const float from = PI * static_cast<float>(half) - 0.35f, R = 0.20f;
            auto on = [&](float a) { return Vector3{ std::cos(a) * R, 0.38f + std::sin(a) * R, 0.0f }; };
            for (int i = 0; i < 8; ++i) { const float a = from + 0.27f * static_cast<float>(i); b.AddTube(on(a), on(a + 0.27f), 0.036f, 0.036f, 8, i == 0, false); }
            b.AddTube(on(from + 2.10f), on(from + 2.72f), 0.092f, 0.004f, 12, true, true);
        }
        b.SetColor(kChrome); b.AddTube({ 0, 0.38f, -0.05f }, { 0, 0.38f, 0.05f }, 0.055f, 0.055f, 12, true, true);
        out.switchCore = Finish(b);
    }
    {
        Builder b; // Hot potato: round bomb, brass collar and burning fuse
        b.SetColor(kDarkSteel);              b.AddTube({ 0, 0, 0 }, { 0, 0.05f, 0 }, 0.17f, 0.14f, 16, true, true);
        b.SetColor(Color{ 44, 46, 54, 255 }); b.AddHelmet(0, 0.25f, 0, 0.23f); b.AddTube({ 0, 0.05f, 0 }, { 0, 0.25f, 0 }, 0.12f, 0.23f, 18);
        b.SetColor(kHazard);                 b.AddTube({ 0, 0.235f, 0 }, { 0, 0.275f, 0 }, 0.238f, 0.238f, 20, true, true);
        b.SetColor(Color{ 176, 104, 52, 255 }); b.AddTube({ 0, 0.44f, 0 }, { 0, 0.51f, 0 }, 0.075f, 0.065f, 12, true, true);
        b.SetColor(Color{ 206, 190, 160, 255 }); b.AddTube({ 0, 0.51f, 0 }, { 0.05f, 0.58f, 0 }, 0.018f, 0.018f, 8); b.AddTube({ 0.05f, 0.58f, 0 }, { 0.12f, 0.61f, 0.02f }, 0.018f, 0.018f, 8);
        b.SetColor(Color{ 255, 132, 40, 255 }); b.AddTube({ 0.12f, 0.61f, 0.02f }, { 0.17f, 0.64f, 0.03f }, 0.034f, 0.004f, 8, true, false);
        out.hotPotato = Finish(b);
    }
    {
        Builder b; // Black hole: dark heart held between two crossed rings
        b.SetColor(kDarkSteel); b.AddTube({ 0, 0, 0 }, { 0, 0.08f, 0 }, 0.20f, 0.16f, 16, false, true); b.AddTube({ 0, 0.08f, 0 }, { 0, 0.14f, 0 }, 0.05f, 0.04f, 10, false, true);
        b.SetColor(Color{ 142, 92, 255, 255 });
        for (int ring = 0; ring < 2; ++ring) for (int i = 0; i < 20; ++i) {
            auto on = [&](float a) { const float x = std::cos(a) * 0.24f, y = std::sin(a) * 0.24f; return ring ? Vector3{ x, 0.38f + y * 0.35f, y * 0.94f } : Vector3{ x * 0.35f, 0.38f + y, x * 0.94f }; };
            b.AddTube(on(2.0f * PI * i / 20.0f), on(2.0f * PI * (i + 1) / 20.0f), 0.022f, 0.022f, 6);
        }
        b.SetColor(Color{ 12, 8, 24, 255 }); b.AddHelmet(0, 0.38f, 0, 0.14f); b.AddTube({ 0, 0.27f, 0 }, { 0, 0.38f, 0 }, 0.04f, 0.14f, 14, true, false);
        out.vortexCore = Finish(b);
    }
    {
        Builder b; // Ghost: rounded head, wavy hem, two dark eyes
        b.SetColor(kDarkSteel); b.AddTube({ 0, 0, 0 }, { 0, 0.06f, 0 }, 0.20f, 0.17f, 16, false, true);
        b.SetColor(Color{ 196, 244, 234, 255 }); b.AddHelmet(0, 0.44f, 0, 0.18f); b.AddTube({ 0, 0.18f, 0 }, { 0, 0.44f, 0 }, 0.21f, 0.18f, 18);
        for (int i = 0; i < 6; ++i) { const float a = 2.0f * PI * i / 6.0f; b.AddTube({ std::cos(a) * 0.15f, 0.20f, std::sin(a) * 0.15f }, { std::cos(a) * 0.16f, 0.09f, std::sin(a) * 0.16f }, 0.075f, 0.008f, 10); }
        b.SetColor(Color{ 18, 30, 40, 255 }); for (float s : { -1.0f, 1.0f }) for (float x : { -0.065f, 0.065f }) b.AddTube({ x, 0.45f, s * 0.12f }, { x, 0.45f, s * 0.175f }, 0.034f, 0.030f, 12, false, true);
        out.ghostCore = Finish(b);
    }
    {
        Builder b; // Orbital strike: dish pointed at the sky
        b.SetColor(kDarkSteel); b.AddTube({ 0, 0, 0 }, { 0, 0.08f, 0 }, 0.22f, 0.18f, 16, false, true); b.AddTube({ 0, 0.08f, 0 }, { 0, 0.26f, 0 }, 0.05f, 0.04f, 10);
        b.SetColor(kChrome);    b.AddTube({ 0, 0.24f, 0 }, { 0, 0.32f, 0 }, 0.05f, 0.19f, 20, true, false); b.AddTube({ 0, 0.32f, 0 }, { 0, 0.44f, 0 }, 0.19f, 0.29f, 20); b.AddTube({ 0, 0.44f, 0 }, { 0, 0.32f, 0 }, 0.28f, 0.17f, 20);
        b.SetColor(Color{ 70, 74, 86, 255 }); b.AddTube({ 0, 0.31f, 0 }, { 0, 0.33f, 0 }, 0.18f, 0.18f, 20, false, true);
        b.SetColor(Color{ 255, 84, 48, 255 }); b.AddTube({ 0, 0.32f, 0 }, { 0, 0.60f, 0 }, 0.022f, 0.012f, 8); b.AddHelmet(0, 0.60f, 0, 0.045f);
        out.strikeDish = Finish(b);
    }
    {
        Builder b; // Tesla coil
        b.SetColor(kDarkSteel); b.AddTube({ 0, 0, 0 }, { 0, 0.08f, 0 }, 0.24f, 0.20f, 16, false, true);
        b.SetColor(Color{ 176, 104, 52, 255 }); for (int i = 0; i < 8; ++i) b.AddTube({ 0, 0.09f + 0.045f * i, 0 }, { 0, 0.12f + 0.045f * i, 0 }, 0.092f - 0.005f * i, 0.092f - 0.005f * i, 14, true, true);
        b.SetColor(kChrome); for (int i = 0; i < 16; ++i) { const float a = 2 * PI * i / 16.0f, c = 2 * PI * (i + 1) / 16.0f; b.AddTube({ std::cos(a) * 0.17f, 0.50f, std::sin(a) * 0.17f }, { std::cos(c) * 0.17f, 0.50f, std::sin(c) * 0.17f }, 0.045f, 0.045f, 8); }
        b.SetColor(Color{ 60, 220, 255, 255 }); b.AddHelmet(0, 0.56f, 0, 0.09f);
        out.empCoil = Finish(b);
    }
    {
        Builder b; // Twin nitro bottles feeding a jet nozzle
        for (float x : { -0.17f, 0.17f }) {
            b.SetColor(Color{ 32, 92, 190, 255 }); b.AddTube({ x, 0.12f, -0.26f }, { x, 0.12f, 0.26f }, 0.10f, 0.10f, 16, false, false); b.AddTube({ x, 0.12f, 0.26f }, { x, 0.12f, 0.35f }, 0.10f, 0.035f, 16, false, true); b.AddTube({ x, 0.12f, -0.33f }, { x, 0.12f, -0.26f }, 0.05f, 0.10f, 16, true, false);
            b.SetColor(kChrome); b.AddTube({ x, 0.12f, 0.35f }, { x, 0.12f, 0.41f }, 0.028f, 0.028f, 10, false, true); b.AddTube({ x, 0.12f, -0.02f }, { x, 0.12f, 0.03f }, 0.104f, 0.104f, 16, true, true);
        }
        b.SetColor(kDarkSteel); b.AddTube({ 0, 0.20f, -0.10f }, { 0, 0.20f, -0.42f }, 0.07f, 0.09f, 16, true, false); b.AddTube({ 0, 0.20f, -0.42f }, { 0, 0.20f, -0.60f }, 0.09f, 0.15f, 16, false, false);
        b.SetColor(kWellDark);  b.AddTube({ 0, 0.20f, -0.50f }, { 0, 0.20f, -0.52f }, 0.12f, 0.12f, 16, false, true);
        out.nitroRig = Finish(b);
    }
    // Supply crate floating above the weapon pads, and repair cross
    {
        Builder b;
        b.SetColor(Color{ 74, 82, 58, 255 }); b.AddBox(0, 0, 0, 1.06f, 0.60f, 0.66f);
        b.SetColor(kDarkSteel);
        for (float x : { -0.50f, 0.50f }) for (float y : { -0.28f, 0.28f }) b.AddBox(x, y, 0, 0.12f, 0.12f, 0.76f);
        for (float z : { -0.34f, 0.34f }) for (float y : { -0.28f, 0.28f }) b.AddBox(0, y, z, 1.12f, 0.10f, 0.08f);
        b.SetColor(kHazard); for (int i = -2; i <= 2; ++i) b.AddBox(i * 0.17f, 0.302f, 0, 0.07f, 0.01f, 0.56f);
        b.SetColor(Color{ 255, 96, 28, 255 }); b.AddBox(0, 0, 0.335f, 0.46f, 0.10f, 0.02f); b.AddBox(0, 0, -0.335f, 0.46f, 0.10f, 0.02f);
        out.weaponCrate = Finish(b);
        Builder r;
        r.SetColor(Color{ 226, 232, 236, 255 }); r.AddBox(0, 0, 0, 0.96f, 0.70f, 0.40f);
        r.SetColor(kDarkSteel); r.AddBox(0, 0.42f, 0, 0.36f, 0.05f, 0.08f); r.AddMirroredBox(0.16f, 0.38f, 0, 0.05f, 0.10f, 0.08f); r.AddBox(0, 0.10f, 0, 0.98f, 0.03f, 0.42f);
        r.SetColor(Color{ 40, 255, 130, 255 }); for (float z : { -0.21f, 0.21f }) { r.AddBox(0, -0.03f, z, 0.40f, 0.13f, 0.02f); r.AddBox(0, -0.03f, z, 0.13f, 0.40f, 0.02f); }
        out.repairKit = Finish(r);
    }
}

// ============================================================================
// Civilian cars and drones
// ============================================================================

void BuildTrafficModels(Model& sedan, Model& van, Model& droneBody, Model& droneGlow, Model& convoyTruck) {
    auto civil = [](bool isVan) {
        BodyShape s{};
        auto set = [&](std::initializer_list<BodySlice> l) { for (const auto& q : l) s.k[static_cast<size_t>(s.n++)] = q; };
        if (isVan) set({ { -2.36f, 0.78f, 0.34f, 0.90f, 0.42f, 0.98f, 0.80f, 0.90f, 1.88f, 1.95f }, { -2.10f, 0.80f, 0.26f, 0.94f, 0.36f, 1.01f, 0.80f, 0.93f, 1.94f, 2.02f },
                         { 0.60f, 0.80f, 0.24f, 0.94f, 0.34f, 1.01f, 0.80f, 0.92f, 1.92f, 2.00f }, { 0.98f, 0.80f, 0.24f, 0.94f, 0.34f, 1.00f, 0.80f, 0.86f, 1.72f, 1.82f },
                         { 1.62f, 0.78f, 0.24f, 0.93f, 0.34f, 0.98f, 0.72f, 0.80f, 1.12f, 1.18f }, { 2.12f, 0.72f, 0.28f, 0.88f, 0.36f, 0.92f, 0.62f, 0.76f, 0.88f, 0.92f } });
        else       set({ { -2.08f, 0.66f, 0.34f, 0.78f, 0.42f, 0.84f, 0.66f, 0.72f, 0.88f, 0.92f }, { -1.80f, 0.72f, 0.24f, 0.86f, 0.34f, 0.91f, 0.66f, 0.78f, 0.95f, 0.98f },
                         { -0.40f, 0.74f, 0.20f, 0.87f, 0.30f, 0.92f, 0.62f, 0.78f, 0.90f, 0.93f }, { 0.80f, 0.74f, 0.20f, 0.87f, 0.30f, 0.91f, 0.60f, 0.77f, 0.86f, 0.90f },
                         { 1.70f, 0.70f, 0.22f, 0.84f, 0.32f, 0.88f, 0.56f, 0.73f, 0.76f, 0.79f }, { 2.08f, 0.60f, 0.28f, 0.74f, 0.36f, 0.79f, 0.52f, 0.66f, 0.64f, 0.67f } });
        const float r = isVan ? 0.36f : 0.335f, wz = isVan ? 1.45f : 1.30f;
        for (int w = 0; w < 2; ++w) {
            s.wheelZ[w] = w ? wz : -wz; s.wheelR[w] = r; s.wheelY[w] = r; s.wellR[w] = r + 0.05f;
            s.wellIn[w] = s.At(s.wheelZ[w]).wMid - 0.30f;
        }
        Builder b, glass;
        SkinBody(b, s);
        ShadeByHeight(b, 0.15f, 0.75f, 0.45f);
        const Color pane{ 26, 32, 42, 255 };
        if (isVan) {
            b.SetColor(pane);
            TopPlate(b, s, 1.02f, 1.52f, -0.70f, 0.70f, 0.012f, 4, 6);
            SidePlate(b, s, 0.42f, 1.10f, 1.12f, 1.52f, 0.008f, 4);
            b.SetColor(Color{ 60, 64, 72, 255 }); SidePlate(b, s, -2.0f, 0.2f, 0.62f, 0.68f, 0.018f, 6);
        } else {
            Cabin c{ 0.78f, 0.70f, 0.85f, 0.10f, 0.56f, 1.32f, -0.80f, 0.55f, 1.31f, -1.42f, 0.68f, 0.91f, 0.10f, 0.09f, 0.50f };
            const CabinSurf cs{ c };
            b.SetColor(WHITE);
            FramedPane(b, glass, [&](float u, float v) { return cs.Wind(u, v); }, 0.07f, 0.09f, 6, 3, { 0, 0.6f, 1 });
            FramedPane(b, glass, [&](float u, float v) { return cs.Rear(u, v); }, 0.09f, 0.10f, 6, 3, { 0, 0.6f, -1 });
            PatchGrid(b, [&](float u, float v) { return cs.Roof(u, v); }, 0, 1, 0, 1, 6, 4, { 0, 1, 0 });
            for (float sd : { 1.0f, -1.0f }) {
                FramedPane(b, glass, [&](float u, float v) { return cs.Flank(u * 0.5f, v, sd); }, 0.07f, 0.10f, 3, 3, { sd, 0.25f, 0 });
                FramedPane(b, glass, [&](float u, float v) { return cs.Flank(0.5f + u * 0.5f, v, sd); }, 0.09f, 0.10f, 3, 3, { sd, 0.25f, 0 });
            }
            for (size_t i = 0; i < glass.cols.size(); i += 4) { glass.cols[i] = pane.r; glass.cols[i + 1] = pane.g; glass.cols[i + 2] = pane.b; glass.cols[i + 3] = 255; }
            b.verts.insert(b.verts.end(), glass.verts.begin(), glass.verts.end()); b.norms.insert(b.norms.end(), glass.norms.begin(), glass.norms.end());
            b.uvs.insert(b.uvs.end(), glass.uvs.begin(), glass.uvs.end());         b.cols.insert(b.cols.end(), glass.cols.begin(), glass.cols.end());
        }
        for (int w = 0; w < 2; ++w) {
            const float x = s.At(s.wheelZ[w]).wMid, z = s.wheelZ[w];
            b.SetColor(Color{ 24, 25, 29, 255 });    b.AddMirroredTube({ x - 0.23f, r, z }, { x - 0.01f, r, z }, r, r * 0.96f, 18, true, true);
            b.SetColor(Color{ 150, 156, 166, 255 }); b.AddMirroredTube({ x - 0.02f, r, z }, { x + 0.004f, r, z }, r * 0.60f, r * 0.52f, 12, false, true);
        }
        const float zF = s.ZF(), zR = s.ZR(), lw = isVan ? 0.62f : 0.56f, ly = isVan ? 0.74f : 0.57f;
        b.SetColor(Color{ 30, 32, 38, 255 });    b.AddBox(0, ly - 0.16f, zF + 0.005f, 0.90f, 0.16f, 0.02f); b.AddBox(0, 0.40f, zR - 0.03f, 1.50f, 0.14f, 0.12f); b.AddBox(0, 0.36f, zF + 0.01f, 1.34f, 0.12f, 0.10f);
        b.SetColor(Color{ 255, 244, 214, 255 }); b.AddMirroredBox(lw, ly, zF - 0.01f, 0.24f, 0.10f, 0.06f);
        b.SetColor(Color{ 255, 40, 40, 255 });   b.AddMirroredBox(isVan ? 0.82f : 0.64f, isVan ? 1.05f : 0.76f, zR - 0.01f, isVan ? 0.10f : 0.26f, isVan ? 0.34f : 0.10f, 0.05f);
        return Finish(b, 38.0f);
    };
    sedan = civil(false);
    van   = civil(true);

    Builder d, g;
    d.SetColor(Color{ 58, 66, 82, 255 });
    d.AddTube({ 0, -0.16f, 0 }, { 0, 0.02f, 0 }, 0.30f, 0.52f, 16, true, false); d.AddTube({ 0, 0.02f, 0 }, { 0, 0.20f, 0 }, 0.52f, 0.26f, 16, false, true);
    for (int i = 0; i < 4; ++i) {
        const float a = PI * 0.25f + i * PI * 0.5f, x = std::cos(a), z = std::sin(a);
        d.SetColor(kDarkSteel); d.AddTube({ x * 0.44f, 0.04f, z * 0.44f }, { x * 1.02f, 0.12f, z * 1.02f }, 0.055f, 0.040f, 8);
        d.AddTube({ x * 1.02f, 0.06f, z * 1.02f }, { x * 1.02f, 0.22f, z * 1.02f }, 0.075f, 0.055f, 10, true, true);
        for (int j = 0; j < 14; ++j) { // Ducted rotor ring
            const float b0 = 2 * PI * j / 14.0f, b1 = 2 * PI * (j + 1) / 14.0f;
            d.AddTube({ x * 1.02f + std::cos(b0) * 0.42f, 0.16f, z * 1.02f + std::sin(b0) * 0.42f }, { x * 1.02f + std::cos(b1) * 0.42f, 0.16f, z * 1.02f + std::sin(b1) * 0.42f }, 0.030f, 0.030f, 5);
        }
        d.SetColor(kPlate); d.AddBox(x * 1.02f, 0.20f, z * 1.02f, 0.76f, 0.012f, 0.06f); d.AddBox(x * 1.02f, 0.20f, z * 1.02f, 0.06f, 0.012f, 0.76f);
    }
    g.SetColor(Color{ 255, 42, 92, 255 }); g.AddHelmet(0, -0.20f, 0.10f, 0.17f);
    droneBody = Finish(d);
    droneGlow = Finish(g);

    Builder t; // Armoured truck of the convoy: 6.8 m, slit windows, riveted plates, an open bed for the super weapon
    const Color steel{ 58, 62, 58, 255 }, plate{ 78, 82, 76, 255 }, seam{ 34, 36, 36, 255 }, slit{ 14, 18, 24, 255 }, gold{ 214, 164, 40, 255 };
    t.SetColor(seam);  t.AddBox(0, 0.72f, 0, 1.70f, 0.34f, 6.50f);
    t.SetColor(steel); t.AddBox(0, 1.26f, 2.72f, 2.20f, 0.80f, 1.10f);               // Bonnet
    t.AddBox(0, 1.62f, 1.38f, 2.36f, 1.52f, 1.62f);                                  // Cab
    t.AddTaperedBox(-1.18f, 1.18f, 1.66f, 2.38f, 2.19f, -1.10f, 1.10f, 1.66f, 1.70f, 2.78f); // Sloped windscreen plate
    t.SetColor(plate); t.AddBox(0, 1.28f, -1.40f, 2.50f, 0.86f, 3.80f);              // Bed
    t.AddMirroredBox(1.19f, 2.02f, -1.40f, 0.12f, 0.66f, 3.80f); t.AddBox(0, 2.02f, -3.24f, 2.38f, 0.66f, 0.12f); t.AddBox(0, 2.14f, 0.48f, 2.38f, 0.90f, 0.12f);
    t.SetColor(seam);
    for (int i = 0; i < 5; ++i) t.AddMirroredBox(1.27f, 1.60f, -3.05f + 0.82f * i, 0.05f, 1.48f, 0.12f);
    t.AddMirroredBox(1.27f, 1.70f, -1.40f, 0.05f, 0.08f, 3.80f);
    for (int i = 0; i < 6; ++i) t.AddBox(0, 1.02f + 0.11f * i, 3.29f, 1.50f, 0.05f, 0.05f);
    t.AddBox(0, 0.78f, 3.52f, 2.50f, 0.42f, 0.24f); t.AddMirroredBox(0.95f, 1.20f, 3.50f, 0.12f, 0.80f, 0.16f); t.AddBox(0, 1.56f, 3.50f, 2.00f, 0.12f, 0.14f); // Ram
    t.SetColor(slit);  t.AddMirroredBox(1.19f, 2.02f, 1.50f, 0.03f, 0.22f, 0.90f); t.AddMirroredBox(0.52f, 2.12f, 2.44f, 0.78f, 0.17f, 0.28f);
    t.SetColor(gold);  t.AddMirroredBox(1.265f, 1.30f, 1.38f, 0.02f, 0.16f, 1.40f); t.AddMirroredBox(1.275f, 1.98f, -1.40f, 0.02f, 0.14f, 3.60f); t.AddBox(0, 1.30f, -3.32f, 2.30f, 0.16f, 0.03f);
    t.SetColor(kHazard); for (int i = -3; i <= 3; ++i) t.AddBox(i * 0.34f, 0.80f, 3.645f, 0.15f, 0.34f, 0.01f);
    for (float z : { 2.45f, -1.55f, -2.65f }) {
        t.SetColor(Color{ 22, 23, 26, 255 });  t.AddMirroredTube({ 0.88f, 0.54f, z }, { 1.26f, 0.54f, z }, 0.54f, 0.52f, 20, true, true);
        t.SetColor(Color{ 96, 100, 98, 255 }); t.AddMirroredTube({ 1.25f, 0.54f, z }, { 1.29f, 0.54f, z }, 0.30f, 0.22f, 12, false, true);
    }
    t.SetColor(Color{ 255, 244, 214, 255 }); t.AddMirroredBox(0.86f, 1.30f, 3.28f, 0.26f, 0.18f, 0.06f);
    t.SetColor(Color{ 255, 40, 40, 255 });   t.AddMirroredBox(1.02f, 1.02f, -3.32f, 0.22f, 0.16f, 0.05f);
    convoyTruck = Finish(t);
}

} // namespace game
