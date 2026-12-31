#include "city_buildings.h"
#include "city_plan.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

// Wall styles, carried by the vertex alpha and decoded by the facade branch of the lighting shader
constexpr unsigned char kWallPlain = 255;
constexpr unsigned char kWallHomes = 204; // Framed windows
constexpr unsigned char kWallGlass = 153; // Office curtain wall
constexpr unsigned char kWallShops = 102; // Lit storefronts

constexpr float kStreetFloorH = 5.0f;

// One vertical side of a volume: u runs along t, v goes up, o goes outwards along n
struct Face {
    Vector3 base{ 0, 0, 0 }; // Center of the bottom edge
    Vector3 t{ 1, 0, 0 };    // Always up x n, so that quads keep the same winding
    Vector3 n{ 0, 0, 1 };
    float   half = 1.0f;
    float   miterL = 0.0f, miterR = 0.0f; // Sides of a ring: extra length at each end per metre outwards, to meet the next side exactly

    float   Left(float o)  const { return -half - miterL * o; }
    float   Right(float o) const { return  half + miterR * o; }
    Vector3 At(float u, float v, float o) const {
        return { base.x + t.x * u + n.x * o, base.y + v, base.z + t.z * u + n.z * o };
    }
};

struct Volume {
    float cx, cz, hw, hd, y0, y1;
};

Face FaceOf(const Volume& v, int f) {
    if (f == 0) return { { v.cx, v.y0, v.cz + v.hd }, {  1, 0, 0 }, { 0, 0,  1 }, v.hw };
    if (f == 1) return { { v.cx, v.y0, v.cz - v.hd }, { -1, 0, 0 }, { 0, 0, -1 }, v.hw };
    if (f == 2) return { { v.cx + v.hw, v.y0, v.cz }, { 0, 0, -1 }, {  1, 0, 0 }, v.hd };
    return             { { v.cx - v.hw, v.y0, v.cz }, { 0, 0,  1 }, { -1, 0, 0 }, v.hd };
}

Color Shade(Color c, float k) {
    auto s = [&](unsigned char v) { return static_cast<unsigned char>(std::clamp(static_cast<float>(v) * k, 0.0f, 255.0f)); };
    return { s(c.r), s(c.g), s(c.b), c.a };
}

// Strokes on a 9 x 9 grid: "xyxyxy xyxy" = two polylines
const char* NeonLetter(char c) {
    static const char* k[26] = {
        "10487810 2464", "10185868776654145464735210 1454", "7668281602205072", "10185876725010", "70101878 1464", "101878 1464", "76682816022050707454", "1018 7078 1474",
        "4048", "2010307178", "1018 781470", "181070", "1018447870", "10187078", "20025628687672502021", "101868777564144", "200226386876725020 5371", "1018687775641454 5470",
        "77682817163472716020 1120", "4048 0888", "181120607178", "184078", "1820446078", "1078 1870", "184478 4440", "18781070" };
    return (c >= 'A' && c <= 'Z') ? k[c - 'A'] : "";
}

const char* NeonWord(int len, uint32_t h) {
    static const char* w3[4] = { "BAR", "GYM", "PUB", "DJS" };
    static const char* w4[8] = { "CAFE", "CLUB", "TAXI", "JAZZ", "OPEN", "FILM", "WINE", "SHOP" };
    static const char* w5[8] = { "HOTEL", "PIZZA", "SUSHI", "MOTEL", "RADIO", "DISCO", "GRILL", "RAMEN" };
    static const char* w6[4] = { "CINEMA", "CASINO", "BAZAAR", "TATTOO" };
    static const char* w7[3] = { "KARAOKE", "THEATRE", "ARCADES" };
    if (len == 3) return w3[h % 4u];
    if (len == 4) return w4[h % 8u];
    if (len == 5) return w5[h % 8u];
    if (len == 6) return w6[h % 4u];
    if (len == 7) return w7[h % 3u];
    return nullptr;
}

const char* NeonSign(uint32_t h) {
    static const char* k[20] = {
        "1656 0686 484210 4270",                          // large
        "174747 17137377 1777 4840",                      // centre
        "4841 161272 7276",                               // mountain
        "18107078 1878 1474",                             // sun
        "1818 1878 1474 1070 4840",                       // king
        "17777010 17",                                    // mouth
        "18781018 78701070 4840 1474",                    // field
        "2878 0585 4825 0541 4580",                       // sky
        "0686 4840 4510 4571",                           // tree
        "4848 484510 455570 2635 6655",                   // fire
        "4840 1636 3510 6845 4580",                       // water
        "1777 4740 0080",                                 // work
        "2676 4841 0181 ",                                // earth
        "0787 4740 4562",                                 // below
        "4841 4474 0181",                                 // above
        "4848 4710 4780",                                 // person
        "0010 1018 18383515 7078 78585575",               // gate
        "4841 163333 1636 7656 1303 13102000 7370 1070",  // go out
        "4806 4886 2565 1454 4841 2332 6352 0181",        // gold
        "0787 2838 5868 17137377 1575 1373 4730 5781"     // wine
    };
    return k[h % 20u];
}

class BuildingWriter {
public:
    BuildingWriter(const CityArena& arena, const CityBuilding& b, int index, ArenaMeshBuilder& body, ArenaMeshBuilder& neon, std::vector<CityScreen>& screens, bool simple)
        : arena_(arena), b_(b), index_(index), g_(body), n_(neon), screens_(screens), rng_(b.seed | 1u), simple_(simple) {}

    void Build() {
        static const Color kWalls[8] = {
            Color{ 104,  72,  62, 255 }, Color{ 126, 118, 108, 255 }, Color{  86,  96, 112, 255 }, Color{ 112,  92,  76, 255 },
            Color{  66,  74,  92, 255 }, Color{  74, 100, 104, 255 }, Color{ 132, 108,  92, 255 }, Color{  84,  72,  98, 255 }
        };
        wall_ = kWalls[RngNext(rng_) % 8u];
        trim_ = Shade(wall_, 0.62f);
        neonB_ = (Rng01(rng_) < 0.5f) ? Color{ 255, 70, 60, 255 } : Color{ 240, 248, 255, 255 };
        uvSeed_ = static_cast<float>(RngNext(rng_) % 400u) * 8.0f;
        switch (b_.style) {
            case CityStyle::Deco:         DecoHotel();    return;
            case CityStyle::Condo:        Condo();        return;
            case CityStyle::Tenement:     Tenement();     return;
            case CityStyle::HarbourTower: HarbourTower(); return;
            case CityStyle::Containers:   Containers();   return;
            case CityStyle::Warehouse:    Warehouse();    return;
            case CityStyle::Skeleton:     Skeleton();     return;
            default: break;
        }

        static const Color kCold[4]  = { Color{ 86, 96, 112, 255 }, Color{ 66, 74, 92, 255 }, Color{ 104, 110, 118, 255 }, Color{ 74, 100, 104, 255 } };
        static const Color kBrick[6] = { Color{ 124, 70, 54, 255 }, Color{ 146, 98, 66, 255 }, Color{ 150, 128, 96, 255 }, Color{ 104, 60, 52, 255 }, Color{ 138, 112, 88, 255 }, Color{ 112, 104, 78, 255 } };
        if (b_.district == District::Business) wall_ = kCold[b_.seed % 4u];
        if (b_.district == District::OldTown)  wall_ = kBrick[b_.seed % 6u];
        if (b_.district != District::Mixed) trim_ = Shade(wall_, 0.62f);
        if (arena_.HasHills()) Foundation();
        Podium();
        uint32_t pick = RngNext(rng_) % 10u;
        if (b_.district == District::Business) { static const uint32_t kPick[10] = { 0, 1, 2, 0, 3, 5, 6, 7, 1, 8 }; pick = kPick[pick]; } // Glass first
        if (b_.district == District::OldTown || b_.district == District::Park) pick = pick < 8u ? 0u : 7u;                              // Flats above the shops
        if (b_.height >= kDM.buildingTallThreshH) {
            if (pick < 3)      OfficeTower();
            else if (pick < 5) DecoTower();
            else if (pick < 7) RoundTower();
            else if (pick < 8) TwinTowers();
            else               StackedBlocks();
        } else {
            if (pick < 5)      Homes();
            else if (pick < 7) Workshop();
            else if (pick < 9) StackedBlocks();
            else               OfficeTower();
        }
        BladeSigns();
    }

private:
    const CityArena&         arena_;
    const CityBuilding&      b_;
    int                      index_;
    ArenaMeshBuilder&        g_;
    ArenaMeshBuilder&        n_;
    std::vector<CityScreen>& screens_;
    uint32_t                 rng_;
    bool                     simple_; // Every random value is still drawn, so that both versions match
    Color                    wall_{}, trim_{}, neonB_{};
    float                    uvSeed_ = 0.0f;

    // Box standing on a face, whatever the direction it looks at
    void BoxOn(ArenaMeshBuilder& mb, const Face& f, float u, float v, float hu, float hv, float o0, float o1) const {
        const bool lit = &mb == &n_;
        if (simple_ && !lit && std::min(hu, hv) < 0.30f && std::max(std::min(hu, hv) * 2.0f, o1 - o0) < 0.9f) return;
        const Vector3 c = f.At(u, v, (o0 + o1) * 0.5f);
        Vector3 p[8];
        for (int i = 0; i < 8; ++i) p[i] = f.At(u + ((i & 1) ? hu : -hu), v + ((i & 2) ? hv : -hv), (i & 4) ? o1 : o0);
        mb.AddQuadOut(p[4], p[5], p[7], p[6], c);
        if (simple_) { // Only the faces that still cover a few pixels
            if (o1 - o0 > 0.45f && hv > 0.3f) { mb.AddQuadOut(p[0], p[4], p[6], p[2], c); mb.AddQuadOut(p[1], p[5], p[7], p[3], c); }
            if (o1 - o0 > 0.45f && !lit)        mb.AddQuadOut(p[2], p[3], p[7], p[6], c);
            return;
        }
        if (o0 != 0.0f) mb.AddQuadOut(p[0], p[1], p[3], p[2], c); // Against the wall: never seen
        mb.AddQuadOut(p[0], p[4], p[6], p[2], c);
        mb.AddQuadOut(p[1], p[5], p[7], p[3], c);
        mb.AddQuadOut(p[2], p[3], p[7], p[6], c);
        mb.AddQuadOut(p[0], p[1], p[5], p[4], c);
    }

    // Flat luminous rectangle lying on a face
    void Pane(const Face& f, float u, float v, float hu, float hv, float o, Color c) {
        n_.SetColor(c);
        n_.AddQuad(f.At(u - hu, v - hv, o), f.At(u + hu, v - hv, o), f.At(u + hu, v + hv, o), f.At(u - hu, v + hv, o));
    }

    void WallPanel(const Face& f, float height, float cellW, float cellH, unsigned char style, Color c) {
        const float cols = std::max(1.0f, std::round(2.0f * f.half / cellW));
        const float rows = std::max(1.0f, std::round(height / cellH));
        const float u0 = uvSeed_ + std::floor((f.n.x * 3.0f + f.n.z + 5.0f) * 23.0f), v0 = std::floor(f.base.y);
        g_.SetColor(Color{ c.r, c.g, c.b, style });
        const Vector3 p[4] = { f.At(-f.half, 0, 0), f.At(f.half, 0, 0), f.At(f.half, height, 0), f.At(-f.half, height, 0) };
        const Vector2 t[4] = { { u0, v0 }, { u0 + cols, v0 }, { u0 + cols, v0 + rows }, { u0, v0 + rows } };
        g_.AddTexturedQuad(p, t, f.n);
    }

    // Part of the cell covered by the glass: the same numbers as in the facade branch of the shader
    static Vector4 OpeningOf(unsigned char style) {
        if (style == kWallShops) return { 0.05f, 0.07f, 0.95f, 0.66f };
        return { 0.24f, 0.26f, 0.76f, 0.82f };
    }

    void PlainRect(const Face& f, float u0, float u1, float v0, float v1, float o) {
        if (u1 - u0 < 0.004f || v1 - v0 < 0.004f) return;
        g_.AddQuad(f.At(u0, v0, o), f.At(u1, v0, o), f.At(u1, v1, o), f.At(u0, v1, o));
    }

    // Wall with real openings: the glass stands back, with its reveals, its frame and its sill
    void DeepWall(const Face& f, float height, float cellW, float cellH, unsigned char style, Color c, Color frame, float depth) {
        if (simple_ || facadeDeepTop <= 0.0f) { WallPanel(f, height, cellW, cellH, style, c); return; }
        const int   cols = std::max(1, static_cast<int>(std::round(2.0f * f.half / cellW))), rows = std::max(1, static_cast<int>(std::round(height / cellH)));
        const float cw = 2.0f * f.half / static_cast<float>(cols), ch = height / static_cast<float>(rows);
        const float u0 = uvSeed_ + std::floor((f.n.x * 3.0f + f.n.z + 5.0f) * 23.0f), v0 = std::floor(f.base.y);
        const Vector4 r = OpeningOf(style);
        const bool shop = style == kWallShops;
        const Color plain{ c.r, c.g, c.b, kWallPlain };
        const float bar = shop ? 0.045f : 0.055f;
        for (int k = 0; k < rows; ++k) {
            const float y = ch * static_cast<float>(k), ya = y + ch * r.y, yb = y + ch * r.w;
            g_.SetColor(plain);
            PlainRect(f, -f.half, f.half, y, ya, 0.0f);
            PlainRect(f, -f.half, f.half, yb, y + ch, 0.0f);
            for (int i = 0; i < cols; ++i) {
                const float x = -f.half + cw * static_cast<float>(i), xa = x + cw * r.x, xb = x + cw * r.z;
                g_.SetColor(plain);
                PlainRect(f, x, xa, ya, yb, 0.0f);
                PlainRect(f, xb, x + cw, ya, yb, 0.0f);
                g_.AddQuad(f.At(xa, ya, 0.0f), f.At(xa, ya, -depth), f.At(xa, yb, -depth), f.At(xa, yb, 0.0f)); // Reveals
                g_.AddQuad(f.At(xb, ya, -depth), f.At(xb, ya, 0.0f), f.At(xb, yb, 0.0f), f.At(xb, yb, -depth));
                g_.AddQuad(f.At(xa, yb, -depth), f.At(xb, yb, -depth), f.At(xb, yb, 0.0f), f.At(xa, yb, 0.0f));
                g_.AddQuad(f.At(xa, ya, 0.0f), f.At(xb, ya, 0.0f), f.At(xb, ya, -depth), f.At(xa, ya, -depth));
                // Glass: same cell as before, so that the rooms, the lights and the broken panes do not change
                g_.SetColor(Color{ 206, 212, 214, style }); // Neutral glass: it no longer takes the colour of the wall
                const float gu = u0 + static_cast<float>(i), gv = v0 + static_cast<float>(k);
                const Vector3 p[4] = { f.At(xa, ya, -depth), f.At(xb, ya, -depth), f.At(xb, yb, -depth), f.At(xa, yb, -depth) };
                const Vector2 t[4] = { { gu + r.x, gv + r.y }, { gu + r.z, gv + r.y }, { gu + r.z, gv + r.w }, { gu + r.x, gv + r.w } };
                g_.AddTexturedQuad(p, t, f.n);
                g_.SetColor(frame);
                const float o = -depth + 0.05f, xm = (xa + xb) * 0.5f, ym = (ya + yb) * 0.5f;
                PlainRect(f, xa, xa + bar, ya, yb, o);
                PlainRect(f, xb - bar, xb, ya, yb, o);
                PlainRect(f, xa + bar, xb - bar, ya, ya + bar, o);
                PlainRect(f, xa + bar, xb - bar, yb - bar, yb, o);
                if (shop) { // Door in the middle of the window, transom above
                    const float dw = std::min(0.55f, (xb - xa) * 0.14f), yt = ya + (yb - ya) * 0.78f;
                    FrontBar(f, (xa + xm - dw) * 0.5f, ym, 0.03f, ym - ya, -depth, o);
                    FrontBar(f, (xb + xm + dw) * 0.5f, ym, 0.03f, ym - ya, -depth, o);
                    for (float s : { -1.0f, 1.0f }) FrontBar(f, xm + s * dw, ym, 0.045f, ym - ya, -depth, o + 0.03f);
                    FrontBar(f, xm, yt, (xb - xa) * 0.5f, 0.035f, -depth, o + 0.01f);
                    g_.SetColor(Color{ 196, 190, 176, 255 });
                    BoxOn(g_, f, xm + dw * 0.72f, ya + 1.05f, 0.018f, 0.32f, -depth + 0.10f, -depth + 0.14f);
                } else {
                    FrontBar(f, xm, ym, 0.028f, ym - ya, -depth, o);
                    FrontBar(f, xm, ya + (yb - ya) * 0.36f, (xb - xa) * 0.5f, 0.022f, -depth, o - 0.01f);
                    g_.SetColor(trim_);
                    const float sa = xa - 0.10f, sb = xb + 0.10f;
                    if (f.base.y + ya < 9.0f) Chamfer(f, (xa + xb) * 0.5f, ya - 0.06f, (xb - xa) * 0.5f + 0.10f, 0.06f, 0.0f, 0.14f);
                    else {
                        g_.AddQuad(f.At(sa, ya, 0.14f), f.At(sb, ya, 0.14f), f.At(sb, ya, 0.0f), f.At(sa, ya, 0.0f));
                        PlainRect(f, sa, sb, ya - 0.12f, ya, 0.14f);
                        g_.AddQuad(f.At(sa, ya - 0.12f, 0.0f), f.At(sb, ya - 0.12f, 0.0f), f.At(sb, ya - 0.12f, 0.14f), f.At(sa, ya - 0.12f, 0.14f));
                    }
                }
            }
        }
    }

    // Bar seen from the front only: face and both sides
    void FrontBar(const Face& f, float u, float v, float hu, float hv, float o0, float o1) {
        PlainRect(f, u - hu, u + hu, v - hv, v + hv, o1);
        g_.AddQuad(f.At(u - hu, v - hv, o0), f.At(u - hu, v - hv, o1), f.At(u - hu, v + hv, o1), f.At(u - hu, v + hv, o0));
        g_.AddQuad(f.At(u + hu, v - hv, o1), f.At(u + hu, v - hv, o0), f.At(u + hu, v + hv, o0), f.At(u + hu, v + hv, o1));
    }

    // Moulding whose front edges are rounded off, with smooth shading
    // ring: the side of a closed ring, cut at the angle of its neighbours (hu is not used)
    void Chamfer(const Face& f, float u, float v, float hu, float hv, float o0, float o1, bool ring = false) {
        auto left  = [&](float o) { return ring ? f.Left(o)  : u - hu; };
        auto right = [&](float o) { return ring ? f.Right(o) : u + hu; };
        const float r = std::min(hv, (o1 - o0) * 0.8f);
        const int   n = 3;
        Vector2 pr[2 * n + 4]; Vector2 nr[2 * n + 4]; int c = 0; // Profile: height, distance, going from the top to the bottom
        pr[c] = { v + hv, o0 }; nr[c++] = { 1.0f, 0.0f };
        for (int k = 0; k <= n; ++k) { const float a = PI * 0.5f * static_cast<float>(k) / n; pr[c] = { v + hv - r + r * std::cos(a), o1 - r + r * std::sin(a) }; nr[c++] = { std::cos(a), std::sin(a) }; }
        for (int k = (r >= hv ? 1 : 0); k <= n; ++k) { const float a = PI * 0.5f * static_cast<float>(k) / n; pr[c] = { v - hv + r - r * std::sin(a), o1 - r + r * std::cos(a) }; nr[c++] = { -std::sin(a), std::cos(a) }; }
        for (int k = 0; k < c; ++k) {
            const Vector2 a = pr[k], b = (k + 1 < c) ? pr[k + 1] : Vector2{ v - hv, o0 }, na = nr[k], nb = (k + 1 < c) ? nr[k + 1] : Vector2{ -1.0f, 0.0f };
            auto nn = [&](Vector2 q) { return Vector3{ f.n.x * q.y, q.x, f.n.z * q.y }; };
            const Vector3 p[4] = { f.At(left(b.y), b.x, b.y), f.At(right(b.y), b.x, b.y), f.At(right(a.y), a.x, a.y), f.At(left(a.y), a.x, a.y) };
            const Vector2 t[4] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
            const Vector3 m[4] = { nn(nb), nn(nb), nn(na), nn(na) };
            g_.AddSmoothQuad(p, t, m);
        }
        if (!ring) for (float s : { -1.0f, 1.0f }) for (int k = 1; k + 1 < c; ++k) // Ends
            g_.AddQuadOut(f.At(u + s * hu, v, o0), f.At(u + s * hu, pr[k].x, pr[k].y), f.At(u + s * hu, pr[k + 1].x, pr[k + 1].y), f.At(u + s * hu, v, o0), f.At(u, v, (o0 + o1) * 0.5f));
    }

    // Rounded corner with its ribbon window, one pane out of two segments
    void CurvedCorner(const std::vector<Face>& faces, size_t first, int segs, float height, float cellH, Color c, Color frame) {
        const int   rows = std::max(1, static_cast<int>(std::round(height / cellH)));
        const float ch = height / static_cast<float>(rows), depth = 0.10f;
        const Vector4 r = OpeningOf(kWallHomes);
        for (int s = 0; s < segs; ++s) {
            const Face& f = faces[first + static_cast<size_t>(s)];
            const float da = PI * 0.25f / static_cast<float>(segs);
            auto turn = [&](float a) { return Vector3{ f.n.x * std::cos(a) + f.t.x * std::sin(a), 0.0f, f.n.z * std::cos(a) + f.t.z * std::sin(a) }; };
            const Vector3 nl = turn(-da), nr = turn(da);
            auto band = [&](float y0, float y1, float o, Vector2 a, Vector2 b) {
                const Vector3 p[4] = { f.At(-f.half, y0, o), f.At(f.half, y0, o), f.At(f.half, y1, o), f.At(-f.half, y1, o) };
                const Vector2 t[4] = { { a.x, a.y }, { b.x, a.y }, { b.x, b.y }, { a.x, b.y } };
                const Vector3 n[4] = { nl, nr, nr, nl };
                g_.AddSmoothQuad(p, t, n);
            };
            for (int k = 0; k < rows; ++k) {
                const float y = ch * static_cast<float>(k), ya = y + ch * r.y, yb = y + ch * r.w;
                g_.SetColor(Color{ c.r, c.g, c.b, kWallPlain });
                band(y, ya, 0.0f, { 0, 0 }, { 1, 1 });
                band(yb, y + ch, 0.0f, { 0, 0 }, { 1, 1 });
                g_.AddQuad(f.At(-f.half, yb, -depth), f.At(f.half, yb, -depth), f.At(f.half, yb, 0.0f), f.At(-f.half, yb, 0.0f));
                g_.AddQuad(f.At(-f.half, ya, 0.0f), f.At(f.half, ya, 0.0f), f.At(f.half, ya, -depth), f.At(-f.half, ya, -depth));
                g_.SetColor(Color{ 206, 212, 214, kWallHomes });
                const float gu = uvSeed_ + 700.0f + static_cast<float>(first) + std::floor(static_cast<float>(s) * 0.5f), gv = std::floor(f.base.y) + static_cast<float>(k), mid = (r.x + r.z) * 0.5f;
                band(ya, yb, -depth, { gu + ((s & 1) ? mid + 0.02f : r.x), gv + r.y }, { gu + ((s & 1) ? r.z : mid - 0.02f), gv + r.w });
                g_.SetColor(frame);
                FrontBar(f, -f.half, (ya + yb) * 0.5f, 0.035f, (yb - ya) * 0.5f, -depth, -depth + 0.06f);
                PlainRect(f, -f.half, f.half, ya, ya + 0.05f, -depth + 0.04f);
                PlainRect(f, -f.half, f.half, yb - 0.05f, yb, -depth + 0.04f);
            }
        }
    }

    void Walls(const Volume& v, float cellW, float cellH, unsigned char style, Color c) {
        for (int f = 0; f < 4; ++f) {
            if (style == kWallHomes && !simple_) LowerWindows(FaceOf(v, f), v.y1 - v.y0, cellW, cellH, c);
            else                                 WallPanel(FaceOf(v, f), v.y1 - v.y0, cellW, cellH, style, c);
        }
        Cap(v, Shade(trim_, 0.8f));
    }

    // Modelled windows on the floors seen from the street, drawn ones above: same cells, so the lights do not move
    void LowerWindows(const Face& f, float height, float cellW, float cellH, Color c) {
        const int   cols = std::max(1, static_cast<int>(std::round(2.0f * f.half / cellW))), rows = std::max(1, static_cast<int>(std::round(height / cellH)));
        const float cw = 2.0f * f.half / static_cast<float>(cols), ch = height / static_cast<float>(rows), depth = 0.20f;
        const int   deep = std::clamp(static_cast<int>(std::ceil((facadeDeepTop - f.base.y) / ch)), 0, rows);
        if (deep == 0) { WallPanel(f, height, cellW, cellH, kWallHomes, c); return; }
        const float u0 = uvSeed_ + std::floor((f.n.x * 3.0f + f.n.z + 5.0f) * 23.0f), v0 = std::floor(f.base.y);
        const Vector4 r = OpeningOf(kWallHomes);
        const Color plain{ c.r, c.g, c.b, kWallPlain }, frame{ 58, 60, 64, 255 }, sill = Shade(c, 1.15f);
        for (int k = 0; k < deep; ++k) {
            const float y = ch * static_cast<float>(k), ya = y + ch * r.y, yb = y + ch * r.w;
            g_.SetColor(plain);
            PlainRect(f, -f.half, f.half, y, ya, 0.0f);
            PlainRect(f, -f.half, f.half, yb, y + ch, 0.0f);
            for (int i = 0; i <= cols; ++i) // Piers between two windows
                PlainRect(f, i == 0 ? -f.half : -f.half + cw * (static_cast<float>(i - 1) + r.z), i == cols ? f.half : -f.half + cw * (static_cast<float>(i) + r.x), ya, yb, 0.0f);
            for (int i = 0; i < cols; ++i) {
                const float x = -f.half + cw * static_cast<float>(i), xa = x + cw * r.x, xb = x + cw * r.z, xm = (xa + xb) * 0.5f, o = -depth + 0.04f;
                g_.AddQuad(f.At(xa, ya, 0.0f), f.At(xa, ya, -depth), f.At(xa, yb, -depth), f.At(xa, yb, 0.0f));
                g_.AddQuad(f.At(xb, ya, -depth), f.At(xb, ya, 0.0f), f.At(xb, yb, 0.0f), f.At(xb, yb, -depth));
                g_.AddQuad(f.At(xa, yb, -depth), f.At(xb, yb, -depth), f.At(xb, yb, 0.0f), f.At(xa, yb, 0.0f));
                g_.SetColor(Color{ 206, 212, 214, kWallHomes });
                const float gu = u0 + static_cast<float>(i), gv = v0 + static_cast<float>(k);
                const Vector3 p[4] = { f.At(xa, ya, -depth), f.At(xb, ya, -depth), f.At(xb, yb, -depth), f.At(xa, yb, -depth) };
                const Vector2 t[4] = { { gu + r.x, gv + r.y }, { gu + r.z, gv + r.y }, { gu + r.z, gv + r.w }, { gu + r.x, gv + r.w } };
                g_.AddTexturedQuad(p, t, f.n);
                g_.SetColor(frame);
                PlainRect(f, xa, xa + 0.05f, ya, yb, o);
                PlainRect(f, xb - 0.05f, xb, ya, yb, o);
                PlainRect(f, xm - 0.03f, xm + 0.03f, ya, yb, o);
                PlainRect(f, xa, xb, yb - 0.05f, yb, o);
                PlainRect(f, xa, xb, ya, ya + 0.06f, o);
                g_.SetColor(sill);
                const float sa = xa - 0.08f, sb = xb + 0.08f;
                g_.AddQuad(f.At(sa, ya, 0.12f), f.At(sb, ya, 0.12f), f.At(sb, ya + 0.02f, -depth), f.At(sa, ya + 0.02f, -depth));
                PlainRect(f, sa, sb, ya - 0.09f, ya, 0.12f);
                g_.AddQuad(f.At(sa, ya - 0.09f, 0.0f), f.At(sb, ya - 0.09f, 0.0f), f.At(sb, ya - 0.09f, 0.12f), f.At(sa, ya - 0.09f, 0.12f));
                g_.SetColor(plain);
            }
        }
        if (deep == rows) return;
        g_.SetColor(Color{ c.r, c.g, c.b, kWallHomes });
        const float y = ch * static_cast<float>(deep), va = v0 + static_cast<float>(deep), vb = v0 + static_cast<float>(rows), ub = u0 + static_cast<float>(cols);
        const Vector3 p[4] = { f.At(-f.half, y, 0), f.At(f.half, y, 0), f.At(f.half, height, 0), f.At(-f.half, height, 0) };
        const Vector2 t[4] = { { u0, va }, { ub, va }, { ub, vb }, { u0, vb } };
        g_.AddTexturedQuad(p, t, f.n);
    }

    // Curtain wall with rounded corners: glass, one edge of slab per floor, thin posts
    void GlassVolume(const Volume& v, float r, float cellW, float cellH, Color glass, Color metal) {
        const float h = v.y1 - v.y0;
        const std::vector<Face> faces = RoundedFaces(v, r, simple_ ? 2 : 5);
        RoundedVolume(v, faces, cellW, cellH, kWallGlass, glass, Shade(trim_, 0.8f));
        if (v.y0 > kStreetFloorH + 1.0f) {
            g_.SetColor(Color{ trim_.r, trim_.g, trim_.b, kWallPlain });
            for (const Face& f : faces) g_.AddTri({ v.cx, v.y0, v.cz }, f.At(f.half, 0.0f, 0.0f), f.At(-f.half, 0.0f, 0.0f));
        }
        g_.SetColor(metal);
        const int rows = std::max(1, static_cast<int>(std::round(h / cellH)));
        if (!simple_) for (int k = 0; k <= rows; ++k) RoundedLedge(g_, faces, h * static_cast<float>(k) / static_cast<float>(rows), 0.14f, 0.0f, 0.09f);
        for (int f = 0; f < 4; ++f) {
            const Face& fc = faces[static_cast<size_t>(f)];
            const int   cells = std::max(1, static_cast<int>(std::round(2.0f * fc.half / cellW)));
            for (int k = 0; k <= cells; k += 2) BoxOn(g_, fc, -fc.half + 2.0f * fc.half * static_cast<float>(k) / static_cast<float>(cells), h * 0.5f, 0.06f, h * 0.5f, 0.0f, 0.22f);
        }
        g_.SetColor(trim_); // Parapet
        RoundedLedge(g_, faces, h + 0.35f, 0.55f, -0.35f, 0.15f);
    }

    // Roof slab, and the underside when the volume overhangs
    void Cap(const Volume& v, Color c) {
        g_.SetColor(Color{ c.r, c.g, c.b, kWallPlain });
        g_.AddQuad({ v.cx - v.hw, v.y1, v.cz + v.hd }, { v.cx + v.hw, v.y1, v.cz + v.hd }, { v.cx + v.hw, v.y1, v.cz - v.hd }, { v.cx - v.hw, v.y1, v.cz - v.hd });
        if (v.y0 > kStreetFloorH + 1.0f) {
            g_.AddQuad({ v.cx - v.hw, v.y0, v.cz - v.hd }, { v.cx + v.hw, v.y0, v.cz - v.hd }, { v.cx + v.hw, v.y0, v.cz + v.hd }, { v.cx - v.hw, v.y0, v.cz + v.hd });
        }
    }

    // Continuous ledge around a volume (cornice, balcony line, parapet or neon tube)
    void Ledge(ArenaMeshBuilder& mb, const Volume& v, float y, float hv, float o0, float o1) const {
        for (int f = 0; f < 4; ++f) {
            Face fc = FaceOf(v, f);
            fc.base.y = 0.0f;
            BoxOn(mb, fc, 0.0f, y, fc.half + (f < 2 ? o1 : 0.0f), hv, o0, o1);
        }
    }

    void Parapet(const Volume& v) {
        g_.SetColor(trim_);
        Ledge(g_, v, v.y1 + 0.35f, 0.55f, -0.35f, 0.15f);
    }

    // Neon writing, one sign after the other along 'step'
    void Glyphs(Vector3 first, Vector3 right, Vector3 step, int count, float size, Color c) {
        if (simple_) { // One dimmer strip instead of the lit cells
            for (int k = 0; k < count; ++k) RngNext(rng_);
            const float   len = 0.5f * static_cast<float>(count - 1);
            const Vector3 mid = Vector3Add(first, Vector3Scale(step, len));
            const bool    up  = std::fabs(step.y) > 0.01f;
            const Vector3 r   = Vector3Scale(right, up ? size * 0.42f : size * 0.42f + len * Vector3Length(step));
            const float   hy  = up ? size * 0.42f + len * std::fabs(step.y) : size * 0.42f;
            n_.SetColor(Shade(c, 0.55f));
            n_.AddQuad({ mid.x - r.x, mid.y - hy, mid.z - r.z }, { mid.x + r.x, mid.y - hy, mid.z + r.z },
                       { mid.x + r.x, mid.y + hy, mid.z + r.z }, { mid.x - r.x, mid.y + hy, mid.z - r.z });
            return;
        }
        // Bent glass tubes: a word in capitals or signs from the East, coloured gas around a white-hot core
        const bool    up    = std::fabs(step.y) > 0.01f;
        const bool    east  = arena_.GetCity() == DmCity::HongKong ? true : (arena_.GetCity() == DmCity::Miami ? false : (rng_ >> 9 & 1u) != 0u);
        const char*   word  = NeonWord(count, rng_ >> 12);
        const Vector3 out   = Vector3Normalize(Vector3CrossProduct(right, { 0, 1, 0 }));
        const float   r     = 0.047f * size;
        const Color   core{ static_cast<unsigned char>(c.r + (255 - c.r) * 3 / 5), static_cast<unsigned char>(c.g + (255 - c.g) * 3 / 5), static_cast<unsigned char>(c.b + (255 - c.b) * 3 / 5), 255 };
        for (int k = 0; k < count; ++k) {
            const Vector3 o  = Vector3Add(Vector3Add(first, Vector3Scale(step, static_cast<float>(k))), Vector3Scale(out, r * 0.7f));
            const uint32_t h = RngNext(rng_);
            const char*   st = east ? NeonSign(h) : NeonLetter(word ? word[up ? count - 1 - k : k] : static_cast<char>('A' + h % 26u));
            auto at = [&](char gx, char gy, float push) { // Grid of 9 x 9, bottom left to top right
                const float x = (static_cast<float>(gx - '0') / 8.0f - 0.5f) * size * 0.80f, y = (static_cast<float>(gy - '0') / 8.0f - 0.5f) * size * 0.86f;
                return Vector3{ o.x + right.x * x + out.x * push, o.y + y, o.z + right.z * x + out.z * push };
            };
            for (const char* q = st; q[0] && q[1]; ) {
                if (*q == ' ') { ++q; continue; }
                if (q[2] == ' ' || q[2] == 0 || q[3] == 0) { q += 2; continue; }
                const Vector3 a = at(q[0], q[1], 0.0f), b = at(q[2], q[3], 0.0f), d = Vector3Normalize(Vector3Subtract(b, a)), sd = Vector3Scale(Vector3CrossProduct(d, out), r * 0.45f);
                n_.SetColor(Shade(c, 0.92f));
                n_.AddPole(Vector3Subtract(a, Vector3Scale(d, r * 0.5f)), Vector3Add(b, Vector3Scale(d, r * 0.5f)), r, r, 5, false);
                const Vector3 a1 = at(q[0], q[1], r * 1.03f), b1 = at(q[2], q[3], r * 1.03f);
                n_.SetColor(core);
                n_.AddQuadOut(Vector3Subtract(a1, sd), Vector3Add(a1, sd), Vector3Add(b1, sd), Vector3Subtract(b1, sd), Vector3Subtract(a1, out));
                q += 2;
            }
        }
    }

    void Screen(const Face& f, float u, float v, float hu, float hv, float o) {
        g_.SetColor(Color{ 26, 28, 38, 255 });
        BoxOn(g_, f, u, v, hu + 0.35f, hv + 0.35f, o - 0.5f, o);
        screens_.push_back({ index_, f.At(u, v, o + 0.08f), f.t, hu, hv, static_cast<float>(RngNext(rng_) % 97u), b_.neonColor });
    }

    // ------------------------------------------------------------ Street level
    void Podium() {
        const Volume v{ 0.0f, 0.0f, b_.halfW, b_.halfD, 0.0f, kStreetFloorH };
        static const Color kAwnings[5] = {
            Color{ 170, 44, 48, 255 }, Color{ 34, 104, 112, 255 }, Color{ 186, 128, 40, 255 }, Color{ 70, 52, 116, 255 }, Color{ 52, 60, 76, 255 }
        };
        for (int f = 0; f < 4; ++f) {
            const Face fc = FaceOf(v, f);
            const bool shops = Rng01(rng_) < 0.78f;
            const int  bays  = std::max(3, static_cast<int>(std::round(2.0f * fc.half / 5.6f)));
            const float bw   = 2.0f * fc.half / static_cast<float>(bays);
            const bool miami = b_.style == CityStyle::Deco || b_.style == CityStyle::Condo;
            if (shops && !simple_) DeepWall(fc, kStreetFloorH, bw, kStreetFloorH, kWallShops, miami ? Shade(wall_, 0.92f) : Shade(wall_, 0.8f), miami ? Color{ 84, 74, 62, 255 } : Color{ 48, 50, 56, 255 }, 0.55f);
            else WallPanel(fc, kStreetFloorH, bw, kStreetFloorH, shops ? kWallShops : kWallPlain, shops ? Shade(wall_, 0.8f) : trim_);
            for (int k = 0; k <= bays; ++k) {
                g_.SetColor(trim_);
                const float pu = -fc.half + bw * static_cast<float>(k);
                if (simple_) { BoxOn(g_, fc, pu, kStreetFloorH * 0.5f, 0.28f, kStreetFloorH * 0.5f, 0.0f, 0.28f); continue; }
                g_.AddPole(fc.At(pu, 0.42f, 0.10f), fc.At(pu, 4.62f, 0.10f), 0.27f, 0.24f, 14, false); // Round column, base and capital
                BoxOn(g_, fc, pu, 0.20f, 0.36f, 0.20f, 0.0f, 0.44f);
                Chamfer(fc, pu, 0.45f, 0.33f, 0.06f, 0.0f, 0.42f);
                Chamfer(fc, pu, 4.62f, 0.32f, 0.07f, 0.0f, 0.42f);
                BoxOn(g_, fc, pu, 4.82f, 0.37f, 0.14f, 0.0f, 0.45f);
            }
            for (int k = 0; k < bays; ++k) {
                const float u = -fc.half + bw * (static_cast<float>(k) + 0.5f);
                const float roll = Rng01(rng_);
                if (!shops) {
                    // Service side: roller shutter, vents or a cable duct
                    g_.SetColor(roll < 0.4f ? Color{ 92, 96, 108, 255 } : Shade(trim_, 0.7f));
                    if (roll < 0.4f)      for (int s = 0; s < 7; ++s) BoxOn(g_, fc, u, 0.35f + 0.45f * static_cast<float>(s), bw * 0.36f, 0.17f, 0.0f, 0.10f);
                    else if (roll < 0.7f) BoxOn(g_, fc, u, 3.2f, 0.9f, 0.6f, 0.0f, 0.55f);
                    if (roll > 0.85f)     Pane(fc, u, 3.9f, 0.9f, 0.10f, 0.12f, Color{ 255, 226, 170, 255 });
                    continue;
                }
                if (roll < 0.45f) {
                    // Slanted canvas awning over the window
                    g_.SetColor(kAwnings[RngNext(rng_) % 5u]);
                    if (!simple_) { // Stretched canvas: sagging between its arms, with a scalloped edge
                        const int   nu = 14, nv = 5;
                        const float hw = bw * 0.42f;
                        auto at = [&](int i, int j) {
                            const float x = -1.0f + 2.0f * static_cast<float>(i) / nu, t = static_cast<float>(j) / nv;
                            return fc.At(u + hw * x, 3.80f - 0.72f * t - 0.10f * std::sin(PI * t) + 0.03f * std::cos(x * PI * 3.0f) * t, 0.03f + 1.45f * t);
                        };
                        for (int i = 0; i < nu; ++i) {
                            for (int j = 0; j < nv; ++j) { g_.AddQuad(at(i, j + 1), at(i + 1, j + 1), at(i + 1, j), at(i, j)); g_.AddQuad(at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)); }
                            const Vector3 p = at(i, nv), q = at(i + 1, nv);
                            for (int e = 0; e < 4; ++e) {
                                const float e0 = static_cast<float>(e) * 0.25f, e1 = e0 + 0.25f;
                                const Vector3 a0 = Vector3Lerp(p, q, e0), a1 = Vector3Lerp(p, q, e1);
                                const Vector3 b0{ a0.x, a0.y - 0.14f - 0.10f * std::sin(PI * e0), a0.z }, b1{ a1.x, a1.y - 0.14f - 0.10f * std::sin(PI * e1), a1.z };
                                g_.AddQuad(b0, b1, a1, a0); g_.AddQuad(a0, a1, b1, b0);
                            }
                        }
                        g_.SetColor(Color{ 70, 72, 76, 255 });
                        for (float s : { -0.98f, 0.98f }) g_.AddPole(fc.At(u + hw * s, 2.95f, 0.0f), fc.At(u + hw * s, 3.05f, 1.45f), 0.018f, 0.018f, 6);
                    } else {
                    const Vector3 a = fc.At(u - bw * 0.42f, 3.75f, 0.05f), b = fc.At(u + bw * 0.42f, 3.75f, 0.05f);
                    const Vector3 c = fc.At(u + bw * 0.42f, 3.10f, 1.45f), d = fc.At(u - bw * 0.42f, 3.10f, 1.45f);
                    g_.AddQuad(d, c, b, a);
                    g_.AddQuad(a, b, c, d);
                    BoxOn(g_, fc, u, 3.0f, bw * 0.42f, 0.12f, 1.40f, 1.46f);
                    }
                }
                if (Rng01(rng_) < 0.55f) {
                    const Color sc = (Rng01(rng_) < 0.6f) ? b_.neonColor : neonB_;
                    g_.SetColor(Color{ 22, 24, 34, 255 });
                    BoxOn(g_, fc, u, 4.35f, bw * 0.40f, 0.42f, 0.0f, 0.22f);
                    const int cnt = 4;
                    Glyphs(fc.At(u - 0.80f * 1.5f, 4.35f, 0.27f), fc.t, Vector3Scale(fc.t, 0.80f), cnt, 0.62f, sc);
                }
            }
        }
        Cap(v, Shade(trim_, 0.9f));
        g_.SetColor(Shade(wall_, 1.15f));
        if (simple_) Ledge(g_, v, kStreetFloorH + 0.18f, 0.22f, -0.3f, 0.45f);
        else for (int f = 0; f < 4; ++f) { Face fc = FaceOf(v, f); Chamfer(fc, 0.0f, kStreetFloorH + 0.20f, fc.half + 0.45f, 0.20f, -0.3f, 0.48f); Chamfer(fc, 0.0f, kStreetFloorH - 0.10f, fc.half + 0.24f, 0.09f, -0.1f, 0.27f); }
        n_.SetColor(b_.neonColor);
        Ledge(n_, v, kStreetFloorH - 0.10f, 0.05f, 0.40f, 0.48f);
    }

    // Everything old cities hang on their walls: corner stones, string courses, fire escapes, pipes, air conditioning.
    // Own random numbers: the simplified mesh stays in step
    void Dress(const Volume& v, float cellW, float cellH, bool escapes) {
        uint32_t r = b_.seed * 7919u + static_cast<uint32_t>(v.y0 * 10.0f) + 77u;
        const bool  hk = b_.style == CityStyle::Tenement || b_.style == CityStyle::HarbourTower;
        const float h = v.y1 - v.y0;
        const int   rows = std::max(1, static_cast<int>(std::round(h / cellH)));
        const float fh = h / static_cast<float>(rows);
        const float reach = facadeDeepTop <= 0.0f ? 0.0f : (facadeDeepTop < 10.0f ? 14.0f : (facadeDeepTop < 15.0f ? 28.0f : 55.0f)); // Small parts stop where nobody sees them any more
        const bool  plain = simple_ || reach <= 0.0f;
        const Color stone = Shade(wall_, 1.20f), iron{ 44, 46, 50, 255 }, steel{ 150, 152, 154, 255 };
        for (int f = 0; f < 4; ++f) {
            const Face fc = FaceOf(v, f);
            const int  cols = std::max(1, static_cast<int>(std::round(2.0f * fc.half / cellW)));
            const float cw = 2.0f * fc.half / static_cast<float>(cols);
            g_.SetColor(stone);
            if (!hk) { // String courses every four floors, cornice carried by its brackets
                for (int k = 4; k < rows - 1; k += 4) { if (plain) BoxOn(g_, fc, 0.0f, fh * static_cast<float>(k), fc.half + 0.2f, 0.16f, 0.0f, 0.22f); else Chamfer(fc, 0.0f, fh * static_cast<float>(k), fc.half + 0.22f, 0.16f, 0.0f, 0.24f); }
                if (!plain) {
                    Chamfer(fc, 0.0f, h - 0.95f, fc.half + 0.18f, 0.12f, 0.0f, 0.20f);
                    Chamfer(fc, 0.0f, h + 0.05f, fc.half + 0.80f, 0.17f, 0.0f, 0.82f);
                    for (int k = 0; k <= cols * 2; ++k) BoxOn(g_, fc, -fc.half + cw * 0.5f * static_cast<float>(k), h - 0.42f, 0.10f, 0.32f, 0.0f, 0.58f);
                    const float top = std::min(h, std::min(reach, 30.0f));
                    for (float s : { -1.0f, 1.0f }) for (float y = 0.4f; y < top; y += 0.84f) { // Corner stones, long and short in turn
                        const bool lng = (static_cast<int>(y / 0.84f) & 1) != 0;
                        BoxOn(g_, fc, s * (fc.half - (lng ? 0.42f : 0.24f)), y, (lng ? 0.42f : 0.24f) + 0.05f, 0.36f, 0.0f, 0.10f);
                    }
                }
            } else if (!plain) {
                g_.SetColor(Shade(trim_, 1.1f));
                for (int k = 3; k < rows; k += 3) Chamfer(fc, 0.0f, fh * static_cast<float>(k), fc.half + 0.12f, 0.10f, 0.0f, 0.14f);
                Chamfer(fc, 0.0f, h - 0.2f, fc.half + 0.40f, 0.22f, 0.0f, 0.42f);
            }
            if (plain) continue;
            // Pipes running down between the windows, with their collars
            for (int k = 0, n = hk ? 3 : 1; k < n; ++k) {
                const int   c = 1 + static_cast<int>(RngNext(r) % static_cast<uint32_t>(std::max(1, cols - 1)));
                const float u = -fc.half + cw * static_cast<float>(c) + RngRange(r, -0.12f, 0.12f), rad = RngRange(r, 0.05f, 0.09f);
                g_.SetColor(hk && (k & 1) ? Color{ 126, 96, 78, 255 } : Shade(trim_, 1.25f));
                g_.AddPole(fc.At(u, 0.0f, rad + 0.05f), fc.At(u, h - 0.6f, rad + 0.05f), rad, rad, 7, false);
                for (float y = 1.5f; y < std::min(h, reach); y += 3.0f) BoxOn(g_, fc, u, y, rad + 0.05f, 0.05f, 0.0f, rad * 2.0f + 0.08f);
            }
            // Air conditioning boxes under the windows: casing, grille, bracket
            for (int k = 0, n = hk ? rows * cols / 5 : rows * cols / 16; k < n; ++k) {
                const int   c = static_cast<int>(RngNext(r) % static_cast<uint32_t>(cols)), w = static_cast<int>(RngNext(r) % static_cast<uint32_t>(rows));
                const float u = -fc.half + cw * (static_cast<float>(c) + 0.5f) + RngRange(r, -0.3f, 0.3f), y = fh * static_cast<float>(w) + 0.36f;
                if (y > reach) continue;
                g_.SetColor(Shade(steel, RngRange(r, 0.72f, 1.18f)));
                BoxOn(g_, fc, u, y, 0.40f, 0.26f, 0.05f, 0.50f);
                g_.SetColor(iron);
                PlainRect(fc, u - 0.32f, u + 0.10f, y - 0.19f, y + 0.19f, 0.506f);
                BoxOn(g_, fc, u, y - 0.29f, 0.42f, 0.025f, 0.0f, 0.55f);
            }
            if (!escapes || f != static_cast<int>(b_.seed % 4u) || cols < 4) continue;
            // Iron fire escape: a landing per floor, railings, crossed stairs
            const float eu = -fc.half + cw * static_cast<float>(1 + static_cast<int>((b_.seed >> 4) % static_cast<uint32_t>(cols - 2))), hw = std::min(cw * 0.95f, 2.6f), dp = 1.30f;
            g_.SetColor(iron);
            for (int k = 1; k < rows && fh * static_cast<float>(k) < reach; ++k) {
                const float y = fh * static_cast<float>(k) + 0.12f;
                BoxOn(g_, fc, eu, y, hw, 0.05f, 0.0f, dp);
                for (float ry : { 0.52f, 0.98f }) { BoxOn(g_, fc, eu, y + ry, hw, 0.022f, dp - 0.04f, dp); for (float s : { -1.0f, 1.0f }) BoxOn(g_, fc, eu + s * hw, y + ry, 0.02f, 0.022f, 0.0f, dp); }
                for (int p = 0; p <= 8; ++p) FrontBar(fc, eu - hw + hw * 0.25f * static_cast<float>(p), y + 0.5f, 0.018f, 0.5f, dp - 0.03f, dp);
                for (float s : { -0.96f, 0.96f }) BoxOn(g_, fc, eu + s * hw, y - 0.35f, 0.03f, 0.32f, 0.0f, 0.50f);
                if (k + 1 < rows) { // Stairs up to the next landing: two strings and their treads
                    const float s = (k & 1) ? 1.0f : -1.0f, x0 = eu - s * hw * 0.75f, x1 = eu + s * hw * 0.55f;
                    for (float o : { 0.45f, 1.05f }) { const Vector3 a = fc.At(x0, y + 0.05f, o), b = fc.At(x1, y + fh, o); g_.AddPole(a, b, 0.045f, 0.045f, 5, false); g_.AddPole({ a.x, a.y + 0.85f, a.z }, { b.x, b.y + 0.85f, b.z }, 0.02f, 0.02f, 4, false); }
                    for (int t = 1; t < 9; ++t) { const float q = static_cast<float>(t) / 9.0f; BoxOn(g_, fc, x0 + (x1 - x0) * q, y + 0.05f + fh * q, 0.13f, 0.018f, 0.45f, 1.05f); }
                }
            }
        }
    }

    // ------------------------------------------------------------ Rooftops
    void Rooftop(const Volume& v, bool tall, bool edge = true) {
        if (edge) Parapet(v);
        const float y = v.y1;
        const float sx = v.hw * 0.45f, sz = v.hd * 0.45f;
        g_.SetColor(Shade(wall_, 0.85f));
        g_.AddBox({ v.cx - sx, y + 1.5f, v.cz - sz }, std::min(5.0f, v.hw * 0.7f), 3.0f, std::min(4.2f, v.hd * 0.7f)); // Stair hut
        g_.SetColor(Color{ 118, 124, 134, 255 });
        for (int k = 0; k < 4; ++k) {                                                                                   // Air conditioning
            const float x = v.cx + RngRange(rng_, 0.0f, v.hw * 0.75f), z = v.cz + RngRange(rng_, -v.hd * 0.75f, v.hd * 0.1f);
            g_.AddBox({ x, y + 0.7f, z }, 1.9f, 1.4f, 1.3f);
            g_.AddCylinder({ x, y + 1.4f, z }, 0.42f, 0.18f, 8);
        }
        if (!tall && Rng01(rng_) < 0.6f) {
            // Wooden water tower on its legs
            const Vector3 c{ v.cx + sx, y, v.cz + sz };
            g_.SetColor(Color{ 70, 66, 64, 255 });
            for (int k = 0; k < 4; ++k) g_.AddBox({ c.x + ((k & 1) ? 1.1f : -1.1f), y + 1.5f, c.z + ((k & 2) ? 1.1f : -1.1f) }, 0.2f, 3.0f, 0.2f);
            g_.SetColor(Color{ 116, 82, 58, 255 });
            g_.AddCylinder({ c.x, y + 3.0f, c.z }, 1.8f, 3.0f, 10);
            g_.AddPyramid({ c.x, y + 6.0f, c.z }, 1.5f, 1.5f, 1.3f);
        } else {
            // Antenna mast and its aircraft warning light
            const float mh = tall ? RngRange(rng_, 9.0f, 17.0f) : RngRange(rng_, 4.0f, 7.0f);
            g_.SetColor(Color{ 104, 110, 122, 255 });
            g_.AddBox({ v.cx + sx, y + mh * 0.5f, v.cz + sz }, 0.28f, mh, 0.28f);
            g_.AddBox({ v.cx + sx, y + mh * 0.62f, v.cz + sz }, 1.7f, 0.12f, 0.12f);
            g_.AddBox({ v.cx + sx, y + mh * 0.78f, v.cz + sz }, 0.12f, 0.12f, 1.2f);
            n_.SetColor(Color{ 255, 40, 36, 255 });
            n_.AddOctahedron({ v.cx + sx, y + mh + 0.3f, v.cz + sz }, 0.35f, 0.45f);
        }
        if (Rng01(rng_) < (tall ? 0.30f : 0.42f) && std::max(v.hw, v.hd) > 6.0f) {
            // Rooftop billboard on a steel frame, turned towards the closest avenue
            const int f = (std::fabs(b_.center.x) > 1.0f && v.hd > v.hw) ? (Rng01(rng_) < 0.5f ? 2 : 3) : (Rng01(rng_) < 0.5f ? 0 : 1);
            Face fc = FaceOf(v, f);
            fc.base.y = y;
            const float hu = std::min(fc.half * 0.78f, 9.0f), hv = 2.7f;
            g_.SetColor(Color{ 62, 66, 78, 255 });
            for (float u : { -hu * 0.7f, 0.0f, hu * 0.7f }) {
                BoxOn(g_, fc, u, 1.1f, 0.14f, 1.2f, -1.6f, -1.3f);
                BoxOn(g_, fc, u, 1.8f, 0.10f, 1.8f, -3.1f, -2.9f);
            }
            Screen(fc, 0.0f, 2.2f + hv, hu, hv, -1.0f);
        }
    }

    // ------------------------------------------------------------ Styles
    void Homes() {
        const Volume v{ 0.0f, 0.0f, b_.halfW - 0.4f, b_.halfD - 0.4f, kStreetFloorH, b_.height };
        const float h = v.y1 - v.y0;
        Walls(v, 3.1f, 3.15f, kWallHomes, wall_);
        const int rows = std::max(1, static_cast<int>(std::round(h / 3.15f)));
        const float fh = h / static_cast<float>(rows);
        for (int f = 0; f < 4; ++f) {
            const Face fc = FaceOf(v, f);
            const int cols = std::max(1, static_cast<int>(std::round(2.0f * fc.half / 3.1f)));
            const float cw = 2.0f * fc.half / static_cast<float>(cols);
            const uint32_t balconyCols = RngNext(rng_) & RngNext(rng_); // About one column out of four
            for (int c = 0; c < cols; ++c) {
                const float u = -fc.half + cw * (static_cast<float>(c) + 0.5f);
                for (int r = 0; r < rows; ++r) {
                    const float y = fh * static_cast<float>(r);
                    if ((balconyCols >> (c % 24)) & 1u) {
                        g_.SetColor(Shade(wall_, 1.12f));
                        BoxOn(g_, fc, u, y + 0.10f, cw * 0.46f, 0.09f, 0.0f, 1.25f);
                        g_.SetColor(trim_);
                        BoxOn(g_, fc, u, y + 0.62f, cw * 0.46f, 0.42f, 1.18f, 1.25f);
                    } else if (Rng01(rng_) < 0.10f) {
                        g_.SetColor(Color{ 142, 146, 152, 255 });
                        BoxOn(g_, fc, u, y + 0.42f, 0.55f, 0.34f, 0.0f, 0.62f);
                    }
                }
            }
            // Downpipe and floor bands
            g_.SetColor(trim_);
            BoxOn(g_, fc, fc.half - 0.35f, h * 0.5f, 0.10f, h * 0.5f, 0.0f, 0.22f);
        }
        g_.SetColor(Shade(wall_, 1.18f));
        Ledge(g_, v, v.y0 + fh * std::max(1.0f, static_cast<float>(rows - 1)), 0.12f, 0.0f, 0.22f);
        Ledge(g_, v, v.y1 - 0.15f, 0.30f, 0.0f, 0.55f);
        Dress(v, 3.1f, 3.15f, b_.style == CityStyle::Neon);
        Rooftop(v, false);
    }

    void OfficeTower() {
        const Color glass{ 40, 52, 70, 255 };
        const float split = b_.height > 40.0f ? kStreetFloorH + (b_.height - kStreetFloorH) * RngRange(rng_, 0.55f, 0.72f) : b_.height;
        const Volume lo{ 0.0f, 0.0f, b_.halfW - 0.7f, b_.halfD - 0.7f, kStreetFloorH, split };
        const Volume hi{ 0.0f, 0.0f, b_.halfW * 0.74f, b_.halfD * 0.74f, split, b_.height };
        const Volume* top = &lo;
        for (const Volume* v : { &lo, &hi }) {
            if (v->y1 - v->y0 < 3.0f) continue;
            top = v;
            const float round = std::min(v->hw, v->hd) * (0.12f + 0.40f * static_cast<float>((b_.seed >> 5) & 7u) / 7.0f);
            GlassVolume(*v, round, 2.3f, 3.6f, glass, Color{ 104, 110, 120, 255 });
            n_.SetColor(b_.neonColor);
            RoundedLedge(n_, RoundedFaces(*v, round, simple_ ? 2 : 5), v->y1 - v->y0 - 0.2f, 0.10f, 0.24f, 0.32f);
        }
        if (Rng01(rng_) < 0.65f) {
            const int f = static_cast<int>(RngNext(rng_) % 4u);
            const Face fc = FaceOf(lo, f);
            const float hu = std::min(fc.half * 0.62f, 8.0f), hv = std::min((lo.y1 - lo.y0) * 0.22f, 8.5f);
            Screen(fc, 0.0f, (lo.y1 - lo.y0) * 0.52f, hu, hv, 0.9f);
        }
        Rooftop(*top, true, false);
    }

    void DecoTower() {
        const float k[3] = { 1.0f, 0.76f, 0.50f };
        const float yk[4] = { 0.0f, 0.46f, 0.78f, 1.0f };
        const float h = b_.height - kStreetFloorH;
        Volume v{};
        for (int i = 0; i < 3; ++i) {
            v = { 0.0f, 0.0f, (b_.halfW - 0.5f) * k[i], (b_.halfD - 0.5f) * k[i], kStreetFloorH + h * yk[i], kStreetFloorH + h * yk[i + 1] };
            Walls(v, 2.7f, 3.4f, kWallHomes, Shade(wall_, 1.0f + 0.10f * static_cast<float>(i)));
            for (int f = 0; f < 4; ++f) {
                const Face fc = FaceOf(v, f);
                g_.SetColor(Shade(wall_, 1.25f));
                for (float u : { -0.92f, -0.31f, 0.31f, 0.92f }) {
                    BoxOn(g_, fc, u * fc.half, (v.y1 - v.y0) * 0.5f + 0.7f, 0.42f, (v.y1 - v.y0) * 0.5f + 0.7f, 0.0f, 0.48f);
                }
            }
            Dress(v, 2.7f, 3.4f, false);
            n_.SetColor(b_.neonColor);
            Ledge(n_, v, v.y1 + 0.95f, 0.07f, 0.10f, 0.20f);
            Parapet(v);
        }
        g_.SetColor(Shade(wall_, 1.1f));
        g_.AddPyramid({ 0.0f, v.y1, 0.0f }, v.hw * 0.8f, v.hd * 0.8f, 7.0f);
        g_.AddBox({ 0.0f, v.y1 + 10.0f, 0.0f }, 0.3f, 8.0f, 0.3f);
        n_.SetColor(Color{ 255, 40, 36, 255 });
        n_.AddOctahedron({ 0.0f, v.y1 + 14.3f, 0.0f }, 0.4f, 0.5f);
    }

    void RoundTower() {
        const Volume pod{ 0.0f, 0.0f, b_.halfW - 0.5f, b_.halfD - 0.5f, kStreetFloorH, kStreetFloorH + 7.2f };
        Walls(pod, 2.8f, 3.6f, kWallHomes, wall_);
        Parapet(pod);
        const float rx = (b_.halfW - 0.8f), rz = (b_.halfD - 0.8f), r = std::min(rx, rz);
        const float y0 = pod.y1, h = b_.height - y0;
        const int kSides = simple_ ? 12 : 28;
        const float ap = r * std::cos(PI / kSides), hs = r * std::sin(PI / kSides);
        g_.SetColor(trim_);
        const int bands = std::max(2, static_cast<int>(h / 10.8f));
        for (int s = 0; s < kSides; ++s) {
            const float a = 2.0f * PI * (static_cast<float>(s) + 0.5f) / kSides;
            const Vector3 n{ std::sin(a), 0.0f, std::cos(a) };
            const Face fc{ { n.x * ap, y0, n.z * ap }, { n.z, 0.0f, -n.x }, n, hs };
            WallPanel(fc, h, 2.4f, 3.6f, kWallGlass, Color{ 44, 50, 74, 255 });
            for (int b = 1; b <= bands; ++b) {
                const float y = h * static_cast<float>(b) / static_cast<float>(bands);
                g_.SetColor(Color{ 128, 134, 148, 255 });
                BoxOn(g_, fc, 0.0f, y - 0.45f, hs + 0.12f, 0.45f, 0.0f, 0.45f);
                if (b == bands || (b & 1)) Pane(fc, 0.0f, y - 0.45f, hs + 0.1f, 0.12f, 0.49f, b_.neonColor);
            }
            // Roof wedge
            g_.SetColor(Shade(trim_, 0.8f));
            const Vector3 p0 = fc.At(-hs, h, 0.0f), p1 = fc.At(hs, h, 0.0f);
            g_.AddTri({ 0.0f, y0 + h, 0.0f }, p0, p1);
        }
        g_.SetColor(Color{ 112, 118, 132, 255 });
        g_.AddCylinder({ 0.0f, y0 + h, 0.0f }, r * 0.45f, 2.6f, 12); // Landing pad on its drum
        g_.AddCylinder({ 0.0f, y0 + h + 2.6f, 0.0f }, r * 0.72f, 0.4f, 16);
        n_.SetColor(neonB_);
        for (int s = 0; s < 12; ++s) {
            const float a = 2.0f * PI * static_cast<float>(s) / 12.0f;
            n_.AddBox({ std::cos(a) * r * 0.64f, y0 + h + 3.06f, std::sin(a) * r * 0.64f }, 0.5f, 0.1f, 0.5f);
        }
    }

    void TwinTowers() {
        const bool alongX = b_.halfW >= b_.halfD;
        const float a = alongX ? b_.halfW : b_.halfD, c = (alongX ? b_.halfD : b_.halfW) - 0.6f;
        const float half = a * 0.36f, off = a - half - 0.4f;
        const float h2 = kStreetFloorH + (b_.height - kStreetFloorH) * RngRange(rng_, 0.72f, 0.90f);
        for (int s = -1; s <= 1; s += 2) {
            const float o = off * static_cast<float>(s);
            const Volume v = alongX ? Volume{ o, 0.0f, half, c, kStreetFloorH, s < 0 ? b_.height : h2 }
                                    : Volume{ 0.0f, o, c, half, kStreetFloorH, s < 0 ? b_.height : h2 };
            if (s < 0) GlassVolume(v, 0.9f, 2.5f, 3.6f, Color{ 42, 54, 72, 255 }, Color{ 118, 122, 128, 255 });
            else       { Walls(v, 2.5f, 3.6f, kWallHomes, wall_); Dress(v, 2.5f, 3.6f, true); }
            g_.SetColor(Shade(wall_, 1.2f));
            for (int f = 0; f < 4; ++f) {
                const Face fc = FaceOf(v, f);
                for (float u : { -1.0f, 1.0f }) BoxOn(g_, fc, u * (fc.half - 0.3f), (v.y1 - v.y0) * 0.5f, 0.3f, (v.y1 - v.y0) * 0.5f, 0.0f, 0.35f);
            }
            n_.SetColor(b_.neonColor);
            Ledge(n_, v, v.y1 - 0.4f, 0.10f, 0.36f, 0.45f);
            Rooftop(v, true);
        }
        // Lit footbridges between the two towers
        for (float k : { 0.42f, 0.70f }) {
            const float y = kStreetFloorH + (h2 - kStreetFloorH) * k;
            const Volume v = alongX ? Volume{ 0.0f, 0.0f, off - half + 0.2f, c * 0.35f, y, y + 3.6f } : Volume{ 0.0f, 0.0f, c * 0.35f, off - half + 0.2f, y, y + 3.6f };
            Walls(v, 2.0f, 3.6f, kWallShops, Color{ 70, 78, 94, 255 });
            n_.SetColor(neonB_);
            Ledge(n_, v, v.y0 - 0.1f, 0.08f, 0.0f, 0.1f);
        }
    }

    void StackedBlocks() {
        const int tiers = b_.height > 45.0f ? 4 : 3;
        const float h = (b_.height - kStreetFloorH) / static_cast<float>(tiers);
        Volume v{};
        for (int i = 0; i < tiers; ++i) {
            const float k = (i == 0) ? 0.95f : RngRange(rng_, 0.70f, 0.86f);
            const float hw = b_.halfW * k, hd = b_.halfD * k;
            v = { RngRange(rng_, -1.0f, 1.0f) * (b_.halfW - hw), RngRange(rng_, -1.0f, 1.0f) * (b_.halfD - hd), hw, hd,
                  kStreetFloorH + h * static_cast<float>(i), kStreetFloorH + h * static_cast<float>(i + 1) };
            const bool glass = ((i + static_cast<int>(b_.seed)) & 1) != 0;
            if (glass) GlassVolume(v, std::min(v.hw, v.hd) * 0.22f, 2.3f, 3.4f, Color{ 46, 58, 76, 255 }, Color{ 112, 116, 122, 255 });
            else       { Walls(v, 3.2f, 3.4f, kWallHomes, Shade(wall_, 1.08f)); Dress(v, 3.2f, 3.4f, i == 0); }
            g_.SetColor(Color{ 136, 140, 150, 255 });
            const std::vector<Face> edge = RoundedFaces(v, glass ? std::min(v.hw, v.hd) * 0.22f : 0.6f, simple_ ? 2 : 5);
            RoundedLedge(g_, edge, v.y1 - v.y0 - 0.2f, 0.28f, -0.1f, 0.40f);
            n_.SetColor(i & 1 ? neonB_ : b_.neonColor);
            RoundedLedge(n_, edge, 0.25f, 0.06f, 0.14f, 0.20f);
            // Hanging gardens on the terraces
            g_.SetColor(Color{ 44, 92, 58, 255 });
            for (int f = 0; f < 4; ++f) {
                Face fc = FaceOf(v, f);
                for (int q = 0; q < 3; ++q) {
                    const float u = RngRange(rng_, -0.8f, 0.8f) * fc.half;
                    BoxOn(g_, fc, u, v.y1 - v.y0 + 0.35f, RngRange(rng_, 0.8f, 1.8f), 0.45f, -0.9f, 0.30f);
                }
            }
        }
        Rooftop(v, b_.height > 45.0f);
    }

    void Workshop() {
        const Volume v{ 0.0f, 0.0f, b_.halfW - 0.4f, b_.halfD - 0.4f, kStreetFloorH, b_.height * 0.80f };
        const Color metal = Shade(Color{ 96, 98, 104, 255 }, 0.9f);
        Walls(v, 5.0f, 6.0f, kWallHomes, metal);
        for (int f = 0; f < 4; ++f) {
            const Face fc = FaceOf(v, f);
            const float h = v.y1 - v.y0;
            // Bundles of pipes running up the walls, with their brackets
            for (int k = 0; k < 2; ++k) {
                const float u = RngRange(rng_, -0.8f, 0.8f) * fc.half;
                for (int q = 0; q < 3; ++q) {
                    g_.SetColor(q == 1 ? Color{ 166, 88, 44, 255 } : Color{ 124, 128, 138, 255 });
                    BoxOn(g_, fc, u + 0.55f * static_cast<float>(q), h * 0.5f, 0.17f, h * 0.5f, 0.15f, 0.50f);
                }
                g_.SetColor(trim_);
                for (float y = 2.0f; y < h; y += 5.0f) BoxOn(g_, fc, u + 0.55f, y, 0.95f, 0.12f, 0.0f, 0.58f);
            }
        }
        Parapet(v);
        // Chimneys and storage tanks
        for (int k = 0; k < 2; ++k) {
            const float x = v.hw * (k == 0 ? -0.5f : 0.05f), z = v.hd * 0.45f, r = 1.3f;
            g_.SetColor(Color{ 122, 74, 62, 255 });
            g_.AddCylinder({ x, v.y1, z }, r, b_.height * 0.30f, 10);
            n_.SetColor(Color{ 255, 96, 32, 255 });
            for (int s = 0; s < 8; ++s) {
                const float a = 2.0f * PI * static_cast<float>(s) / 8.0f;
                n_.AddBox({ x + std::cos(a) * r, v.y1 + b_.height * 0.27f, z + std::sin(a) * r }, 0.5f, 0.35f, 0.5f);
            }
        }
        g_.SetColor(Color{ 138, 144, 152, 255 });
        g_.AddCylinder({ v.hw * 0.5f, v.y1, -v.hd * 0.4f }, std::min(v.hw, v.hd) * 0.32f, 4.5f, 14);
        g_.AddCylinder({ -v.hw * 0.4f, v.y1, -v.hd * 0.4f }, std::min(v.hw, v.hd) * 0.26f, 3.2f, 14);
    }

    // ------------------------------------------------------------ Miami and Hong Kong
    // Sides of a volume whose corners are rounded. The ends of each side lie on the arc, so the wall is closed all around
    static std::vector<Face> RoundedFaces(const Volume& v, float r, int segs) {
        std::vector<Face> out;
        for (int f = 0; f < 4; ++f) {
            Face fc = FaceOf(v, f);
            fc.half -= r;
            fc.miterL = fc.miterR = std::tan(PI * 0.125f / static_cast<float>(segs));
            out.push_back(fc);
        }
        const float turn = PI * 0.25f / static_cast<float>(segs), ap = r * std::cos(turn), hs = r * std::sin(turn); // Half a segment
        const float inner = std::tan(turn), outer = std::tan(turn * 0.5f); // Against another segment, against a flat side
        for (int c = 0; c < 4; ++c) {
            const float x = v.cx + ((c == 0 || c == 1) ? 1.0f : -1.0f) * (v.hw - r), z = v.cz + ((c == 0 || c == 3) ? 1.0f : -1.0f) * (v.hd - r);
            for (int s = 0; s < segs; ++s) {
                const float a = PI * 0.5f * (static_cast<float>(c) + (static_cast<float>(s) + 0.5f) / static_cast<float>(segs));
                const Vector3 n{ std::sin(a), 0.0f, std::cos(a) };
                out.push_back({ { x + n.x * ap, v.y0, z + n.z * ap }, { n.z, 0.0f, -n.x }, n, hs, s == 0 ? outer : inner, s == segs - 1 ? outer : inner });
            }
        }
        return out;
    }

    void RoundedVolume(const Volume& v, const std::vector<Face>& faces, float cellW, float cellH, unsigned char style, Color wall, Color roof) {
        const float h = v.y1 - v.y0;
        for (const Face& f : faces) WallPanel(f, h, cellW, cellH, style, wall);
        g_.SetColor(Color{ roof.r, roof.g, roof.b, kWallPlain });
        for (const Face& f : faces) g_.AddTri({ v.cx, v.y1, v.cz }, f.At(-f.half, h, 0.0f), f.At(f.half, h, 0.0f));
        for (int k = 0; k < 4; ++k) { // Fills the notches between the fan and the corners
            const Face &a = faces[static_cast<size_t>(k)];
            g_.AddTri({ v.cx, v.y1, v.cz }, a.At(-a.half, h, 0.0f), a.At(a.half, h, 0.0f));
        }
    }

    void RoundedLedge(ArenaMeshBuilder& mb, const std::vector<Face>& faces, float y, float hv, float o0, float o1) const {
        const bool lit = &mb == &n_;
        if (simple_ && !lit && hv < 0.30f && std::max(hv * 2.0f, o1 - o0) < 0.9f) return; // Same limits as BoxOn
        const bool top = !simple_ || (o1 - o0 > 0.45f && !lit);
        for (const Face& f : faces) { // A closed ring: no ends, and no back when it lies on the wall
            const float   l0 = f.Left(o0), r0 = f.Right(o0), l1 = f.Left(o1), r1 = f.Right(o1);
            const Vector3 c = f.At(0.0f, y, (o0 + o1) * 0.5f);
            mb.AddQuadOut(f.At(l1, y - hv, o1), f.At(r1, y - hv, o1), f.At(r1, y + hv, o1), f.At(l1, y + hv, o1), c);
            if (top) mb.AddQuadOut(f.At(l0, y + hv, o0), f.At(r0, y + hv, o0), f.At(r1, y + hv, o1), f.At(l1, y + hv, o1), c);
            if (simple_) continue;
            mb.AddQuadOut(f.At(l0, y - hv, o0), f.At(r0, y - hv, o0), f.At(r1, y - hv, o1), f.At(l1, y - hv, o1), c);
            if (o0 != 0.0f) mb.AddQuadOut(f.At(l0, y - hv, o0), f.At(r0, y - hv, o0), f.At(r0, y + hv, o0), f.At(l0, y + hv, o0), c);
        }
    }

    // Stone base of the buildings standing on a slope. It follows the ground, one metre under it: always above the tunnels
    void Foundation() {
        g_.SetColor(Color{ 84, 82, 78, 255 });
        for (int f = 0; f < 4; ++f) {
            const Face fc = FaceOf({ 0.0f, 0.0f, b_.halfW, b_.halfD, 0.0f, 1.0f }, f);
            const int  n  = std::max(1, static_cast<int>(std::ceil(fc.half * 2.0f / (simple_ ? 8.0f : 3.0f))));
            auto bottom = [&](float u) {
                const Vector3 l = fc.At(u, 0.0f, 0.0f), w = b_.PointToWorld(l.x, 0.0f, l.z);
                return std::min(0.0f, arena_.TerrainY(w.x, w.z) - 0.9f - b_.center.y);
            };
            for (int k = 0; k < n; ++k) {
                const float a = fc.half * (2.0f * static_cast<float>(k) / static_cast<float>(n) - 1.0f), b = a + 2.0f * fc.half / static_cast<float>(n);
                g_.AddQuad(fc.At(a, bottom(a), 0.0f), fc.At(b, bottom(b), 0.0f), fc.At(b, 0.0f, 0.0f), fc.At(a, 0.0f, 0.0f));
            }
        }
    }

    // Would a part sticking out of a face hang over the ring road, at the height of the cars?
    bool OverRing(const Face& f, float u, float o0, float o1, float y0, float y1) const {
        for (int k = 0; k <= 6; ++k) {
            const Vector3 l = f.At(u, 0.0f, o0 + (o1 - o0) * static_cast<float>(k) / 6.0f), w = b_.PointToWorld(l.x, 0.0f, l.z);
            const Vector2 q = arena_.ToPlan(w.x, w.z);
            const float   up = b_.center.y - arena_.TerrainY(w.x, w.z);
            if (OnRingDeck(q.x, q.y, 0.5f) && y1 + up > kDM.ringRoadY - 1.5f && y0 + up < kDM.ringRoadY + 10.0f) return true;
        }
        return false;
    }

    void DecoHotel() {
        static const Color kPastel[7] = {
            Color{ 224, 116, 116, 255 }, Color{  88, 180, 154, 255 }, Color{ 228, 176,  72, 255 }, Color{  88, 156, 202, 255 },
            Color{ 232, 138,  84, 255 }, Color{ 222, 208, 178, 255 }, Color{ 164, 126, 200, 255 }
        };
        static const Color kAccent[4] = { Color{ 226, 98, 112, 255 }, Color{ 46, 150, 160, 255 }, Color{ 236, 158, 62, 255 }, Color{ 92, 120, 186, 255 } };
        wall_ = ColorLerp(kPastel[RngNext(rng_) % 7u], Color{ 238, 230, 216, 255 }, 0.36f); // Paint faded by the sun and the salt
        trim_ = Color{ 236, 230, 218, 255 };
        const Color accent = kAccent[RngNext(rng_) % 4u];
        Podium();
        const Volume v{ 0.0f, 0.0f, b_.halfW - 0.5f, b_.halfD - 0.5f, kStreetFloorH, b_.height };
        const float r = std::min({ 4.5f, v.hw * 0.4f, v.hd * 0.4f }), h = v.y1 - v.y0;
        const std::vector<Face> faces = RoundedFaces(v, r, simple_ ? 4 : 8);
        const int   rows = std::max(1, static_cast<int>(std::round(h / 3.3f)));
        const float fh   = h / static_cast<float>(rows);
        if (simple_) RoundedVolume(v, faces, 2.7f, fh, kWallHomes, wall_, Color{ 196, 188, 176, 255 });
        else {
            const Color frame{ 232, 230, 222, 255 };
            for (int f = 0; f < 4; ++f) DeepWall(faces[static_cast<size_t>(f)], h, 2.7f, fh, kWallHomes, wall_, frame, 0.24f);
            for (size_t k = 0; k < 4; ++k) CurvedCorner(faces, 4 + k * 8, 8, h, fh, wall_, frame);
            g_.SetColor(Color{ 196, 188, 176, kWallPlain });
            for (const Face& f : faces) g_.AddTri({ v.cx, v.y1, v.cz }, f.At(-f.half, h, 0.0f), f.At(f.half, h, 0.0f));
        }
        for (int k = 0; k < rows; ++k) { // Eyebrows shading every floor
            g_.SetColor(trim_);
            if (simple_) RoundedLedge(g_, faces, fh * (static_cast<float>(k) + 0.90f), 0.10f, 0.0f, 0.75f);
            else for (const Face& f : faces) Chamfer(f, 0.0f, fh * (static_cast<float>(k) + 0.90f), f.half, 0.09f, 0.0f, 0.75f, true);
            g_.SetColor(accent);
            RoundedLedge(g_, faces, fh * static_cast<float>(k) + 0.25f, 0.10f, 0.0f, 0.06f);
        }
        g_.SetColor(trim_);
        RoundedLedge(g_, faces, h + 0.45f, 0.65f, -0.35f, 0.18f);
        n_.SetColor(b_.neonColor);
        RoundedLedge(n_, faces, h + 0.75f, 0.06f, 0.20f, 0.28f);
        // Stepped fins in the middle of the two main fronts, topped by the name of the hotel
        const int main = (v.hw >= v.hd) ? 0 : 2;
        for (int f = main; f < main + 2; ++f) {
            const Face fc = FaceOf(v, f);
            const float top = h + RngRange(rng_, 2.5f, 5.0f);
            for (int k = 0; k < 3; ++k) {
                const float hv = (top - 1.3f * static_cast<float>(k)) * 0.5f;
                g_.SetColor(k == 0 ? accent : trim_);
                for (float s : { -1.0f, 1.0f }) BoxOn(g_, fc, s * 0.55f * static_cast<float>(k), hv, 0.26f, hv, -0.3f, 1.35f - 0.30f * static_cast<float>(k));
            }
            const int   count = std::clamp(rows, 3, 6);
            const float size  = std::min(1.5f, h / static_cast<float>(count) * 0.8f);
            g_.SetColor(trim_);
            BoxOn(g_, fc, 0.0f, h * 0.55f, 0.16f, size * 0.62f * static_cast<float>(count), 1.3f, 1.5f + size * 1.15f);
            const float y0 = h * 0.55f - size * 1.18f * 0.5f * static_cast<float>(count - 1);
            Glyphs(fc.At(0.20f, y0, 1.45f + size * 0.575f), Vector3Negate(fc.n), { 0, size * 1.18f, 0 }, count, size, b_.neonColor);
            Glyphs(fc.At(-0.20f, y0, 1.45f + size * 0.575f), fc.n, { 0, size * 1.18f, 0 }, count, size, b_.neonColor);
        }
        // Rooftop pool, umbrellas and stair hut
        g_.SetColor(Color{ 226, 220, 208, 255 });
        g_.AddBox({ v.hw * 0.35f, v.y1 + 0.25f, 0.0f }, v.hw * 0.75f, 0.5f, v.hd * 0.85f);
        g_.SetColor(Color{ 60, 178, 206, 255 });
        g_.AddBox({ v.hw * 0.35f, v.y1 + 0.48f, 0.0f }, v.hw * 0.60f, 0.1f, v.hd * 0.65f);
        g_.SetColor(wall_);
        g_.AddBox({ -v.hw * 0.45f, v.y1 + 1.5f, v.hd * 0.3f }, 4.0f, 3.0f, 3.4f);
        for (int k = 0; k < 3; ++k) {
            const float z = v.hd * (-0.55f + 0.4f * static_cast<float>(k));
            g_.SetColor(trim_);
            g_.AddBox({ -v.hw * 0.12f, v.y1 + 1.1f, z }, 0.08f, 2.2f, 0.08f);
            g_.SetColor(accent);
            g_.AddPyramid({ -v.hw * 0.12f, v.y1 + 2.1f, z }, 1.2f, 1.2f, 0.6f);
        }
    }

    void Condo() {
        static const Color kStripe[4] = { Color{ 236, 232, 224, 255 }, Color{ 222, 206, 184, 255 }, Color{ 204, 218, 224, 255 }, Color{ 236, 206, 192, 255 } };
        wall_ = kStripe[RngNext(rng_) % 4u];
        trim_ = Color{ 226, 222, 212, 255 };
        Podium();
        const Volume deck{ 0.0f, 0.0f, b_.halfW - 0.4f, b_.halfD - 0.4f, kStreetFloorH, kStreetFloorH + 4.2f }; // Car park under the pool deck
        Walls(deck, 3.0f, 2.1f, kWallPlain, Shade(wall_, 0.92f));
        Parapet(deck);
        const Volume v{ 0.0f, 0.0f, b_.halfW * 0.78f, b_.halfD * 0.78f, deck.y1, b_.height };
        const float r = std::min(v.hw, v.hd) * RngRange(rng_, 0.35f, 0.85f), h = v.y1 - v.y0;
        const std::vector<Face> faces = RoundedFaces(v, r, simple_ ? 3 : 7);
        const int   rows = std::max(2, static_cast<int>(std::round(h / 3.4f)));
        const float fh   = h / static_cast<float>(rows);
        RoundedVolume(v, faces, 2.4f, fh, kWallGlass, Color{ 78, 124, 142, 255 }, Color{ 190, 186, 178, 255 });
        for (int k = 0; k <= rows; ++k) {
            const float out = 1.35f + 0.45f * std::sin(static_cast<float>(k) * 0.55f + uvSeed_); // Waves of balconies
            g_.SetColor(wall_);
            RoundedLedge(g_, faces, fh * static_cast<float>(k), 0.16f, 0.0f, out);
            if (k == rows) continue;
            const float fy = fh * static_cast<float>(k);
            g_.SetColor(Color{ 170, 204, 210, 255 });
            RoundedLedge(g_, faces, fy + 0.62f, 0.44f, out - 0.12f, out - 0.05f);
            if (simple_ || facadeDeepTop < 12.0f || fy + deck.y1 > (facadeDeepTop < 18.0f ? 22.0f : 45.0f)) continue;
            g_.SetColor(Color{ 96, 100, 104, 255 }); // Handrail above the glass
            RoundedLedge(g_, faces, fy + 1.09f, 0.035f, out - 0.14f, out - 0.03f);
            for (int f = 0; f < 4; ++f) {            // Walls between two flats, and what people leave on their balcony
                const Face& fc = faces[static_cast<size_t>(f)];
                const int   bays = std::max(1, static_cast<int>(fc.half * 2.0f / 7.2f));
                const float bw   = fc.half * 2.0f / static_cast<float>(bays);
                g_.SetColor(Shade(wall_, 0.96f));
                for (int i = 0; i <= bays; ++i) BoxOn(g_, fc, -fc.half + bw * static_cast<float>(i), fy + fh * 0.5f, 0.09f, fh * 0.5f - 0.16f, 0.0f, out - 0.20f);
                for (int i = 0; i < bays; ++i) {
                    const uint32_t q = static_cast<uint32_t>(k * 73 + i * 151 + f * 37 + b_.id * 19) * 2654435761u >> 24;
                    const float    u = -fc.half + bw * (static_cast<float>(i) + 0.25f + 0.5f * static_cast<float>(q & 15u) / 15.0f);
                    if (q % 5u == 0u)      { g_.SetColor(Color{ 74, 108, 60, 255 });   BoxOn(g_, fc, u, fy + 0.72f, 0.26f, 0.50f, 0.35f, 0.85f); }
                    else if (q % 5u == 1u) { g_.SetColor(Color{ 214, 208, 196, 255 }); BoxOn(g_, fc, u, fy + 0.40f, 0.75f, 0.20f, 0.30f, 0.90f); }
                }
            }
        }
        g_.SetColor(wall_);
        for (int f = 0; f < 4; ++f) {
            const Face fc = FaceOf(v, f);
            if (fc.half - r > 1.5f) BoxOn(g_, fc, 0.0f, h * 0.5f + 1.2f, 0.5f, h * 0.5f + 1.2f, 0.0f, 1.9f);
        }
        const Volume pent{ 0.0f, 0.0f, v.hw * 0.55f, v.hd * 0.55f, v.y1, v.y1 + 3.6f };
        Walls(pent, 2.4f, 3.6f, kWallGlass, Color{ 78, 124, 142, 255 });
        g_.SetColor(wall_);
        g_.AddBox({ 0.0f, pent.y1 + 0.2f, 0.0f }, pent.hw * 2.0f + 2.4f, 0.4f, pent.hd * 2.0f + 2.4f);
        n_.SetColor(b_.neonColor);
        RoundedLedge(n_, faces, h + 0.25f, 0.08f, 1.7f, 1.9f);
        g_.SetColor(Color{ 60, 178, 206, 255 });
        g_.AddBox({ 0.0f, deck.y1 + 0.12f, b_.halfD * 0.89f }, b_.halfW * 1.1f, 0.12f, b_.halfD * 0.14f);
    }

    // Huge signs of Hong Kong, hanging right over the street
    // Stay rods, transformer box and the cable that feeds the tubes
    void SignRigging(const Face& fc, float u, float y0, float y1, float o0, float o1) {
        g_.SetColor(Color{ 58, 58, 62, 255 });
        for (float s : { -0.5f, 0.5f }) g_.AddPole(fc.At(u + s * 0.3f, y1, o1 - 0.2f), fc.At(u + s * 2.6f, y1 + 1.3f, -0.45f), 0.022f, 0.022f, 5, false);
        g_.AddPole(fc.At(u, y1, o0 + 0.5f * (o1 - o0)), fc.At(u, y1 + 1.6f, -0.45f), 0.022f, 0.022f, 5, false);
        g_.SetColor(Color{ 96, 98, 102, 255 });
        BoxOn(g_, fc, u + 0.42f, y0 + 0.75f, 0.16f, 0.24f, -0.45f, 0.10f);
        g_.SetColor(Color{ 20, 20, 24, 255 });
        Vector3 prev = fc.At(u + 0.42f, y0 + 0.52f, -0.05f);
        for (int k = 1; k <= 6; ++k) { // Sagging lead
            const float t = static_cast<float>(k) / 6.0f;
            const Vector3 q = fc.At(u + 0.42f * (1.0f - t) + 0.10f * t, y0 + 0.52f - 0.55f * std::sin(t * PI) - 0.45f * t, -0.05f + (o0 + 0.25f) * t);
            g_.AddPole(prev, q, 0.018f, 0.018f, 5, false);
            prev = q;
        }
    }

    void HangingSigns(int f, int count) {
        const Volume v{ 0.0f, 0.0f, b_.halfW, b_.halfD, 0.0f, b_.height };
        static const Color kSigns[6] = { Color{ 255, 52, 48, 255 }, Color{ 255, 196, 60, 255 }, Color{ 70, 255, 150, 255 }, Color{ 60, 200, 255, 255 }, Color{ 255, 90, 190, 255 }, Color{ 246, 240, 226, 255 } };
        for (int k = 0; k < count; ++k) {
            const Color sc = kSigns[RngNext(rng_) % 6u];
            const float side = RngRange(rng_, -0.9f, 0.9f), y0 = RngRange(rng_, 6.4f, std::min(17.0f, b_.height * 0.55f));
            const bool  tall = Rng01(rng_) < 0.55f;
            const float size = RngRange(rng_, 1.2f, 1.9f), step = size * 1.15f;
            int         n    = 2 + static_cast<int>(RngNext(rng_) % 4u);
            float       out  = tall ? size * 1.25f : step * static_cast<float>(n) + 0.5f;
            const float high = tall ? step * static_cast<float>(n) + 0.5f : size * 1.3f;
            const float o0   = RngRange(rng_, 0.8f, tall ? 3.2f : 1.4f);
            if (y0 + high > b_.height) continue;
            // Never over the ring road: shortened, or else moved to another side of the building
            Face  fc = FaceOf(v, f);
            float u  = side * fc.half;
            if (!tall) while (n > 2 && OverRing(fc, u, o0, o0 + out, y0, y0 + high)) { --n; out = step * static_cast<float>(n) + 0.5f; }
            for (int k2 = 1; k2 < 4 && OverRing(fc, u, o0, o0 + out, y0, y0 + high); ++k2) { fc = FaceOf(v, (f + k2) % 4); u = side * fc.half; }
            if (OverRing(fc, u, o0, o0 + out, y0, y0 + high)) continue;
            g_.SetColor(Color{ 24, 22, 28, 255 });
            BoxOn(g_, fc, u, y0 + high * 0.5f, 0.17f, high * 0.5f, o0, o0 + out);
            g_.SetColor(Color{ 70, 70, 74, 255 });
            BoxOn(g_, fc, u, y0 + high - 0.2f, 0.06f, 0.06f, -0.5f, o0);
            BoxOn(g_, fc, u, y0 + 0.2f, 0.06f, 0.06f, -0.5f, o0);
            if (!simple_) SignRigging(fc, u, y0, y0 + high, o0, o0 + out);
            for (float s : { 1.0f, -1.0f }) {
                const Vector3 right = Vector3Scale(fc.n, -s), dir = tall ? Vector3{ 0, step, 0 } : Vector3Scale(right, step);
                const float along = tall ? o0 + out * 0.5f : o0 + out * 0.5f + s * step * 0.5f * static_cast<float>(n - 1);
                Glyphs(fc.At(u + s * 0.21f, tall ? y0 + 0.25f + step * 0.5f : y0 + high * 0.5f, along), right, dir, n, size, sc);
            }
            n_.SetColor(Shade(sc, 0.85f)); // Tube all around
            BoxOn(n_, fc, u, y0 + high + 0.04f, 0.19f, 0.05f, o0, o0 + out);
            BoxOn(n_, fc, u, y0 - 0.04f, 0.19f, 0.05f, o0, o0 + out);
            BoxOn(n_, fc, u, y0 + high * 0.5f, 0.19f, high * 0.5f, o0 + out, o0 + out + 0.09f);
        }
    }

    void Tenement() {
        static const Color kOld[6] = { Color{ 138, 126, 106, 255 }, Color{ 104, 128, 122, 255 }, Color{ 148, 108, 90, 255 }, Color{ 124, 122, 120, 255 }, Color{ 150, 136, 90, 255 }, Color{ 112, 106, 130, 255 } };
        wall_ = kOld[RngNext(rng_) % 6u];
        trim_ = Shade(wall_, 0.60f);
        Foundation();
        Podium();
        Homes();
        const Volume v{ 0.0f, 0.0f, b_.halfW - 0.4f, b_.halfD - 0.4f, kStreetFloorH, b_.height };
        static const Color kCloth[5] = { Color{ 220, 220, 214, 255 }, Color{ 188, 62, 60, 255 }, Color{ 66, 104, 160, 255 }, Color{ 220, 180, 80, 255 }, Color{ 92, 150, 112, 255 } };
        for (int f = 0; f < 4; ++f) {
            const Face fc = FaceOf(v, f);
            for (int k = 0; k < 7; ++k) { // Laundry on its poles, and window cages
                const float u = RngRange(rng_, -0.85f, 0.85f) * fc.half, y = 1.6f + 3.15f * static_cast<float>(RngNext(rng_) % static_cast<uint32_t>(std::max(1.0f, (v.y1 - v.y0) / 3.15f - 1.0f)));
                if (k < 4) {
                    g_.SetColor(Color{ 130, 130, 132, 255 });
                    BoxOn(g_, fc, u, y + 0.9f, 0.03f, 0.03f, 0.0f, 2.1f);
                    for (int c = 0; c < 3; ++c) { g_.SetColor(kCloth[RngNext(rng_) % 5u]); BoxOn(g_, fc, u, y + 0.45f, 0.03f, 0.42f, 0.35f + 0.6f * static_cast<float>(c), 0.80f + 0.6f * static_cast<float>(c)); }
                } else {
                    g_.SetColor(Color{ 96, 98, 100, 255 });
                    for (int c = 0; c < 5; ++c) BoxOn(g_, fc, u, y - 0.6f + 0.38f * static_cast<float>(c), 1.05f, 0.035f, 0.0f, 0.70f);
                }
            }
            HangingSigns(f, 2 + static_cast<int>(RngNext(rng_) % 2u));
        }
    }

    void HarbourTower() {
        static const Color kTall[5] = { Color{ 134, 122, 116, 255 }, Color{ 114, 124, 136, 255 }, Color{ 146, 128, 104, 255 }, Color{ 108, 128, 122, 255 }, Color{ 142, 110, 112, 255 } };
        wall_ = kTall[RngNext(rng_) % 5u];
        trim_ = Shade(wall_, 0.62f);
        Foundation();
        Podium();
        for (int f = 0; f < 4; ++f) if (Rng01(rng_) < 0.75f) HangingSigns(f, 1 + static_cast<int>(RngNext(rng_) % 2u));
        if (Rng01(rng_) < 0.42f) {
            // Glass tower wrapped in lines of light
            const Volume v{ 0.0f, 0.0f, b_.halfW - 0.9f, b_.halfD - 0.9f, kStreetFloorH, b_.height };
            const float h = v.y1 - v.y0;
            GlassVolume(v, 0.5f, 2.2f, 3.4f, Color{ 40, 56, 72, 255 }, Color{ 96, 104, 114, 255 });
            for (int f = 0; f < 4; ++f) {
                const Face fc = FaceOf(v, f);
                n_.SetColor(b_.neonColor);
                for (float s : { -1.0f, 1.0f }) BoxOn(n_, fc, s * fc.half, h * 0.5f, 0.10f, h * 0.5f, 0.0f, 0.14f);
                const int   bays = std::max(2, static_cast<int>(h / (fc.half * 2.4f)));
                const float bh   = h / static_cast<float>(bays);
                for (int k = 0; k < bays; ++k) { // Diagonal bracing
                    const float s = ((k + f) & 1) ? 1.0f : -1.0f, y = bh * static_cast<float>(k);
                    const Vector3 a = fc.At(-s * fc.half, y, 0.16f), b = fc.At(s * fc.half, y + bh, 0.16f);
                    n_.SetColor(neonB_);
                    n_.AddQuad({ a.x, a.y - 0.16f, a.z }, { b.x, b.y - 0.16f, b.z }, { b.x, b.y + 0.16f, b.z }, { a.x, a.y + 0.16f, a.z });
                    n_.AddQuad({ a.x, a.y + 0.16f, a.z }, { b.x, b.y + 0.16f, b.z }, { b.x, b.y - 0.16f, b.z }, { a.x, a.y - 0.16f, a.z });
                }
            }
            Rooftop(v, true);
            return;
        }
        // Residential tower in the shape of a cross
        const float h = b_.height - kStreetFloorH;
        const Volume a{ 0.0f, 0.0f, b_.halfW - 0.6f, b_.halfD * 0.56f, kStreetFloorH, b_.height }, c{ 0.0f, 0.0f, b_.halfW * 0.56f, b_.halfD - 0.6f, kStreetFloorH, b_.height + 1.5f };
        for (const Volume* v : { &a, &c }) {
            Walls(*v, 2.3f, 2.9f, kWallHomes, wall_);
            for (int f = 0; f < 4; ++f) {
                const Face fc = FaceOf(*v, f);
                g_.SetColor(Shade(wall_, 1.22f));
                for (float s : { -0.93f, 0.0f, 0.93f }) BoxOn(g_, fc, s * fc.half, h * 0.5f, 0.24f, h * 0.5f, 0.0f, 0.42f);
                g_.SetColor(Color{ 132, 136, 140, 255 });
                for (float y = 2.0f; y < h - 2.0f; y += 2.9f) if (Rng01(rng_) < 0.55f) BoxOn(g_, fc, RngRange(rng_, -0.8f, 0.8f) * fc.half, y, 0.45f, 0.28f, 0.0f, 0.5f);
            }
            g_.SetColor(trim_);
            for (float y = 11.6f; y < h; y += 11.6f) Ledge(g_, *v, kStreetFloorH + y, 0.22f, 0.0f, 0.30f);
            Dress(*v, 2.3f, 2.9f, false);
            n_.SetColor(b_.neonColor);
            Ledge(n_, *v, v->y1 - 0.4f, 0.14f, 0.46f, 0.56f);
        }
        Rooftop(c, true);
    }

    // Metal shed: ribbed walls on a concrete base, loading doors, saw-tooth or low-pitched roof
    void Warehouse() {
        static const Color kSheet[6] = { Color{ 116, 124, 130, 255 }, Color{ 78, 100, 118, 255 }, Color{ 128, 78, 58, 255 }, Color{ 92, 110, 92, 255 }, Color{ 150, 138, 112, 255 }, Color{ 104, 62, 56, 255 } };
        wall_ = kSheet[RngNext(rng_) % 6u];
        trim_ = Shade(wall_, 0.60f);
        if (arena_.HasHills()) Foundation();
        const float top = b_.height * 0.80f, rise = b_.height - top;
        const Volume v{ 0.0f, 0.0f, b_.halfW - 0.3f, b_.halfD - 0.3f, 0.0f, top };
        const Color concrete{ 122, 120, 114, 255 }, pane{ 150, 178, 190, 255 };
        const int doorSide = static_cast<int>(RngNext(rng_) % 2u);
        for (int f = 0; f < 4; ++f) {
            const Face fc = FaceOf(v, f);
            WallPanel(fc, top, 8.0f, 8.0f, kWallPlain, wall_);
            g_.SetColor(concrete);
            BoxOn(g_, fc, 0.0f, 0.55f, fc.half, 0.55f, 0.0f, 0.18f);
            g_.SetColor(Shade(wall_, 1.14f));
            if (!simple_) for (float u = -fc.half + 0.45f; u < fc.half; u += 0.9f) BoxOn(g_, fc, u, 0.5f * (top + 1.1f), 0.16f, 0.5f * (top - 1.1f), 0.0f, 0.09f); // Ribs of the sheet
            g_.SetColor(trim_);
            for (float s : { -1.0f, 1.0f }) BoxOn(g_, fc, s * (fc.half - 0.2f), top * 0.5f, 0.2f, top * 0.5f, 0.0f, 0.16f);
            BoxOn(g_, fc, 0.0f, top - 0.18f, fc.half, 0.2f, 0.0f, 0.22f);
            if ((f < 2) == (doorSide == 0)) { // Roller doors with their yellow and black frame, a canopy and a lamp
                const int   n  = std::max(1, static_cast<int>(fc.half * 2.0f / 9.0f));
                const float bw = fc.half * 2.0f / static_cast<float>(n), dh = std::min(2.1f, top * 0.30f);
                for (int k = 0; k < n; ++k) {
                    const float u = -fc.half + bw * (static_cast<float>(k) + 0.5f);
                    const bool  open = Rng01(rng_) < 0.25f;
                    g_.SetColor(open ? Color{ 26, 27, 30, 255 } : Color{ 150, 152, 150, 255 });
                    BoxOn(g_, fc, u, dh, 1.9f, dh, 0.0f, 0.12f);
                    if (!open && !simple_) { g_.SetColor(Color{ 112, 114, 112, 255 }); for (float y = 0.4f; y < dh * 2.0f; y += 0.4f) BoxOn(g_, fc, u, y, 1.9f, 0.04f, 0.0f, 0.15f); }
                    for (float s : { -1.0f, 1.0f }) for (int q = 0; q < 6; ++q) {
                        g_.SetColor((q & 1) ? Color{ 28, 28, 30, 255 } : Color{ 224, 172, 36, 255 });
                        BoxOn(g_, fc, u + s * 2.05f, dh * (static_cast<float>(q) + 0.5f) / 3.0f, 0.15f, dh / 6.0f, 0.0f, 0.24f);
                    }
                    g_.SetColor(trim_);
                    BoxOn(g_, fc, u, dh * 2.0f + 0.35f, 2.5f, 0.10f, 0.0f, 1.2f);
                    Pane(fc, u, dh * 2.0f + 0.75f, 0.35f, 0.12f, 0.20f, Color{ 255, 214, 150, 255 });
                }
            } else { // A band of dusty windows under the roof
                g_.SetColor(Color{ pane.r, pane.g, pane.b, kWallPlain });
                BoxOn(g_, fc, 0.0f, top - 1.5f, fc.half - 1.0f, 0.55f, 0.0f, 0.11f);
                g_.SetColor(trim_);
                if (!simple_) for (float u = -fc.half + 1.0f; u <= fc.half - 0.9f; u += 1.5f) BoxOn(g_, fc, u, top - 1.5f, 0.06f, 0.55f, 0.0f, 0.15f);
            }
        }
        Cap(v, Shade(wall_, 0.72f));
        // Roof along the long side
        const bool  alongX = v.hw >= v.hd;
        const float L = alongX ? v.hw : v.hd, W = alongX ? v.hd : v.hw;
        auto at = [&](float l, float y, float w) { return alongX ? Vector3{ l, y, w } : Vector3{ w, y, l }; };
        const Vector3 in{ 0.0f, top - 1.0f, 0.0f };
        if (RngNext(rng_) % 2u) { // Saw teeth, glazed on their steep side
            const int   n = std::max(2, static_cast<int>(L * 2.0f / 7.0f));
            const float s = L * 2.0f / static_cast<float>(n);
            for (int k = 0; k < n; ++k) {
                const float a = -L + s * static_cast<float>(k), m = a + s * 0.22f, b = a + s;
                g_.SetColor(pane);
                g_.AddQuadOut(at(a, top, -W), at(a, top, W), at(m, top + rise, W), at(m, top + rise, -W), at(m + 1.0f, top - 1.0f, 0.0f));
                g_.SetColor(Shade(wall_, 0.86f));
                g_.AddQuadOut(at(m, top + rise, -W), at(m, top + rise, W), at(b, top, W), at(b, top, -W), at(m, top - 1.0f, 0.0f));
                g_.SetColor(wall_);
                for (float e : { -1.0f, 1.0f }) g_.AddQuadOut(at(a, top, e * W), at(b, top, e * W), at(m, top + rise, e * W), at(m, top + rise, e * W), at(m, top, 0.0f));
            }
        } else {
            for (float e : { -1.0f, 1.0f }) {
                g_.SetColor(Shade(wall_, 0.86f));
                g_.AddQuadOut(at(-L - 0.2f, top, e * (W + 0.2f)), at(L + 0.2f, top, e * (W + 0.2f)), at(L + 0.2f, top + rise * 0.8f, 0.0f), at(-L - 0.2f, top + rise * 0.8f, 0.0f), in);
                g_.SetColor(wall_);
                g_.AddQuadOut(at(e * L, top, -W), at(e * L, top, W), at(e * L, top + rise * 0.8f, 0.0f), at(e * L, top + rise * 0.8f, 0.0f), in);
            }
            g_.SetColor(Color{ 138, 142, 146, 255 });
            for (float l = -L * 0.7f; l <= L * 0.71f; l += L * 0.35f) g_.AddCylinder(at(l, top + rise * 0.8f - 0.2f, 0.0f), 0.55f, 0.9f, 10); // Air extractors
        }
        if (Rng01(rng_) < 0.45f) { // Chimney
            const Vector3 c = at(L * 0.6f, top - 0.5f, W * 0.55f);
            g_.SetColor(Color{ 126, 82, 66, 255 });
            g_.AddCylinder(c, 0.9f, rise + 6.5f, 14);
            n_.SetColor(Color{ 255, 60, 40, 255 });
            n_.AddOctahedron({ c.x, c.y + rise + 6.9f, c.z }, 0.28f, 0.36f);
        }
    }

    // Building under construction: slabs and columns, walls going up behind the nets, bare iron at the top.
    // Every bay is closed by something: a car or a shot is stopped where the wall shows it
    void Skeleton() {
        const Color concrete{ 148, 144, 136, 255 }, block{ 128, 122, 114, 255 }, ply{ 176, 132, 78, 255 }, dark{ 44, 43, 42, 255 }, iron{ 128, 76, 48, 255 };
        static const Color kNets[3] = { Color{ 46, 104, 74, 255 }, Color{ 42, 82, 128, 255 }, Color{ 196, 96, 34, 255 } };
        const Color veil = kNets[RngNext(rng_) % 3u];
        wall_ = block; trim_ = Shade(block, 0.62f);
        if (arena_.HasHills()) Foundation();
        const float hw = b_.halfW - 0.3f, hd = b_.halfD - 0.3f;
        const int   floors = std::max(3, static_cast<int>(std::round(b_.height / 3.6f)));
        const float fh = b_.height / static_cast<float>(floors);
        const Volume core{ 0.0f, 0.0f, hw - 1.3f, hd - 1.3f, 0.0f, b_.height - fh }; // Darkness behind the bays
        for (int f = 0; f < 4; ++f) WallPanel(FaceOf(core, f), core.y1, 8.0f, 8.0f, kWallPlain, dark);
        const Volume v{ 0.0f, 0.0f, hw, hd, 0.0f, b_.height };
        g_.SetColor(concrete);
        for (int k = 1; k < floors; ++k) g_.AddBox({ 0.0f, fh * static_cast<float>(k), 0.0f }, hw * 2.0f, 0.36f, hd * 2.0f);
        for (int f = 0; f < 4; ++f) {
            const Face  fc = FaceOf(v, f);
            const int   bays = std::max(2, static_cast<int>(std::round(fc.half * 2.0f / 5.0f)));
            const float bw = fc.half * 2.0f / static_cast<float>(bays);
            const bool  veiled = Rng01(rng_) < 0.5f;
            for (int k = 0; k <= bays; ++k) {
                const float u = std::clamp(-fc.half + bw * static_cast<float>(k), -fc.half + 0.28f, fc.half - 0.28f), h = b_.height - fh * (((k * 7 + f * 3) % 4 == 0) ? 0.0f : 0.55f);
                g_.SetColor(concrete);
                BoxOn(g_, fc, u, h * 0.5f, 0.28f, h * 0.5f, -0.56f, 0.0f);
                g_.SetColor(iron);
                if (!simple_) for (float a : { -0.16f, 0.0f, 0.16f }) for (float o : { -0.44f, -0.14f }) g_.AddPole(fc.At(u + a, h, o), fc.At(u + a * 1.3f, h + 1.0f, o), 0.022f, 0.022f, 4, false);
            }
            for (int r = 0; r < floors - 1; ++r) for (int k = 0; k < bays; ++k) {
                const float u = -fc.half + bw * (static_cast<float>(k) + 0.5f), y = fh * static_cast<float>(r), roll = Rng01(rng_), hu = bw * 0.5f - 0.22f;
                if (r == 0) { // Hoarding all around the ground floor
                    g_.SetColor(Shade(ply, 0.82f + 0.30f * roll));
                    BoxOn(g_, fc, u, 1.35f, bw * 0.5f, 1.35f, -0.12f, 0.04f);
                    g_.SetColor((k & 1) ? Color{ 214, 60, 44, 255 } : Color{ 234, 232, 226, 255 });
                    BoxOn(g_, fc, u, 2.55f, bw * 0.5f, 0.16f, 0.0f, 0.09f);
                    continue;
                }
                if (veiled) { // Net hanging from floor to floor, a little loose
                    g_.SetColor(Shade(veil, 0.86f + 0.26f * roll));
                    BoxOn(g_, fc, u, y + fh * 0.5f, bw * 0.5f - 0.04f, fh * 0.5f - 0.06f, 0.02f, 0.08f + 0.10f * roll);
                    continue;
                }
                const float done = roll < 0.45f ? 1.0f : (roll < 0.75f ? 0.45f : 0.0f); // Walls finished, half way, or not begun
                if (done > 0.0f) {
                    g_.SetColor(Shade(block, 0.90f + 0.25f * roll));
                    BoxOn(g_, fc, u, y + 0.18f + (fh - 0.36f) * done * 0.5f, hu, (fh - 0.36f) * done * 0.5f, -0.45f, -0.22f);
                }
                if (done < 0.9f) { // Safety rails, a prop under the slab
                    g_.SetColor(Color{ 226, 168, 40, 255 });
                    for (float q : { 0.65f, 1.15f }) BoxOn(g_, fc, u, y + q, hu, 0.05f, -0.10f, -0.03f);
                    if (!simple_) { g_.SetColor(Color{ 150, 60, 44, 255 }); g_.AddPole(fc.At(u + hu * 0.4f, y + 0.18f, -0.6f), fc.At(u + hu * 0.4f, y + fh - 0.18f, -0.6f), 0.05f, 0.05f, 6, false); }
                }
            }
        }
        // Material left on the last slab, warning light
        const float y = b_.height - fh + 0.18f;
        g_.SetColor(block);
        for (int k = 0; k < 4; ++k) { const float x = RngRange(rng_, -0.6f, 0.6f) * hw, z = RngRange(rng_, -0.6f, 0.6f) * hd; g_.AddBox({ x, y + 0.6f, z }, 1.6f, 1.2f, 1.2f); }
        n_.SetColor(Color{ 255, 150, 40, 255 });
        for (float s : { -1.0f, 1.0f }) n_.AddOctahedron({ s * (hw - 0.4f), b_.height + 0.5f, s * (hd - 0.4f) }, 0.24f, 0.32f);
    }

    // Stacks of the port: two rows of two containers per layer
    void Containers() {
        static const Color kBox[7] = { Color{ 168, 50, 42, 255 }, Color{ 34, 88, 146, 255 }, Color{ 36, 118, 88, 255 }, Color{ 204, 134, 38, 255 }, Color{ 148, 152, 158, 255 }, Color{ 108, 60, 118, 255 }, Color{ 64, 74, 84, 255 } };
        const int   layers = std::max(1, static_cast<int>(std::round(b_.height / 2.6f)));
        const float hw = b_.halfW * 0.5f - 0.10f, hd = b_.halfD / 3.0f - 0.05f;
        for (int y = 0; y < layers; ++y) {
            for (int i = 0; i < 2; ++i) {
                for (int k = 0; k < 3; ++k) {
                    const Color c = kBox[RngNext(rng_) % 7u];
                    const Volume v{ (i ? 0.5f : -0.5f) * b_.halfW, (static_cast<float>(k) - 1.0f) * b_.halfD * 2.0f / 3.0f, hw, hd, 2.6f * static_cast<float>(y) + 0.06f, 2.6f * static_cast<float>(y) + 2.55f };
                    g_.SetColor(Shade(c, 0.86f));
                    g_.AddBox({ v.cx, 0.5f * (v.y0 + v.y1), v.cz }, hw * 2.0f, v.y1 - v.y0, hd * 2.0f);
                    for (int f = 0; f < 4; ++f) {
                        if ((f == 0 && k != 2) || (f == 1 && k != 0) || (f == 2 && i != 1) || (f == 3 && i != 0)) continue;
                        const Face fc = FaceOf(v, f);
                        g_.SetColor(c);
                        const int ribs = f < 2 ? 15 : 4;
                        for (int q = 0; q < ribs; ++q) BoxOn(g_, fc, fc.half * (-0.94f + 1.88f * static_cast<float>(q) / static_cast<float>(ribs - 1)), 1.24f, f < 2 ? 0.16f : 0.12f, 1.12f, 0.0f, 0.07f);
                        g_.SetColor(Shade(c, 0.6f));
                        for (float yy : { 0.07f, 2.42f }) BoxOn(g_, fc, 0.0f, yy, fc.half, 0.08f, 0.0f, 0.09f);
                    }
                }
            }
        }
    }

    // Tall signs sticking out over the pavement, readable from both directions of the avenue
    void BladeSigns() {
        const Volume v{ 0.0f, 0.0f, b_.halfW, b_.halfD, 0.0f, b_.height };
        const float topY = std::min(b_.height * 0.82f, 30.0f);
        for (int f = 0; f < 4; ++f) {
            if (Rng01(rng_) > 0.55f) continue;
            const Face fc = FaceOf(v, f);
            const float size = RngRange(rng_, 1.3f, 1.9f), step = size * 1.18f;
            const int count = std::clamp(static_cast<int>((topY - 8.0f) / step), 2, 7);
            const float u  = ((RngNext(rng_) & 1u) ? 1.0f : -1.0f) * fc.half * RngRange(rng_, 0.45f, 0.85f);
            const float y0 = 7.2f, hv = step * static_cast<float>(count) * 0.5f + 0.25f;
            const Color sc = (Rng01(rng_) < 0.65f) ? b_.neonColor : neonB_;
            g_.SetColor(Color{ 20, 22, 32, 255 });
            BoxOn(g_, fc, u, y0 + hv, 0.16f, hv, 0.5f, 0.7f + size * 1.15f);
            g_.SetColor(trim_);
            BoxOn(g_, fc, u, y0 + 0.4f, 0.07f, 0.07f, -0.6f, 0.6f);
            BoxOn(g_, fc, u, y0 + hv * 2.0f - 0.4f, 0.07f, 0.07f, -0.6f, 0.6f);
            if (!simple_) SignRigging(fc, u, y0, y0 + hv * 2.0f, 0.5f, 0.7f + size * 1.15f);
            const float mid = 0.6f + size * 0.575f;
            const float gy  = y0 + 0.25f + step * 0.5f;
            Glyphs(fc.At(u + 0.20f, gy, mid), Vector3Negate(fc.n), { 0, step, 0 }, count, size, sc); // Seen from +t
            Glyphs(fc.At(u - 0.20f, gy, mid), fc.n,                { 0, step, 0 }, count, size, sc); // Seen from -t
            n_.SetColor(sc);
            BoxOn(n_, fc, u, y0 + hv * 2.0f + 0.06f, 0.18f, 0.06f, 0.5f, 0.72f + size * 1.15f);
        }
    }
};

} // namespace

void BuildCityBuildingMesh(const CityArena& arena, const CityBuilding& b, int index, ArenaMeshBuilder& body, ArenaMeshBuilder& neon,
                           std::vector<CityScreen>& screens, bool simple) {
    BuildingWriter(arena, b, index, body, neon, screens, simple).Build();
    // Steep streets: the buried side of a building stays above the ceiling of the tunnel that runs under it
    for (ArenaMeshBuilder* m : { &body, &neon }) {
        for (size_t i = 0; i + 2 < m->verts.size(); i += 3) {
            if (m->verts[i + 1] > (arena.HasHills() ? 4.0f : 0.62f)) continue;
            const Vector3 w = b.PointToWorld(m->verts[i], m->verts[i + 1], m->verts[i + 2]);
            const Vector2 q = arena.ToPlan(w.x, w.z);
            if (InTunnelFlat(q.x, q.y, 6.0f)) m->verts[i + 1] = std::max(m->verts[i + 1], arena.TerrainY(w.x, w.z) - 1.0f - b.center.y);
        }
    }
}

void BuildStreetPropMesh(CityLightPropKind kind, ArenaMeshBuilder& g) {
    // Leaf card seen from both sides: the shader cuts the leaves out of it (u from 10 = twigs, from 20 = palm frond)
    auto card = [&](const Vector3 (&p)[4], float u0, float v0, float v1, Vector3 n) {
        const Vector2 t[4] = { { u0, v0 }, { u0 + 0.999f, v0 }, { u0 + 0.999f, v1 }, { u0, v1 } };
        g.AddTexturedQuad(p, t, n);
        const Vector3 r[4] = { p[3], p[2], p[1], p[0] };
        const Vector2 q[4] = { t[3], t[2], t[1], t[0] };
        g.AddTexturedQuad(r, q, n);
    };
    auto limb = [&](Vector3 a, Vector3 b, float ra, float rb, int segs) {
        segs = g.Sides(segs);
        const Vector3 d = Vector3Normalize(Vector3Subtract(b, a)), x = Vector3Normalize(Vector3CrossProduct(d, std::fabs(d.y) > 0.9f ? Vector3{ 1, 0, 0 } : Vector3{ 0, 1, 0 })), z = Vector3CrossProduct(d, x);
        auto on = [&](Vector3 c, float r, float an) { return Vector3Add(c, Vector3Add(Vector3Scale(x, std::cos(an) * r), Vector3Scale(z, std::sin(an) * r))); };
        const Vector3 mid = Vector3Scale(Vector3Add(a, b), 0.5f);
        for (int i = 0; i < segs; ++i) {
            const float a0 = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segs), a1 = 2.0f * PI * static_cast<float>(i + 1) / static_cast<float>(segs);
            g.AddQuadOut(on(a, ra, a0), on(a, ra, a1), on(b, rb, a1), on(b, rb, a0), mid);
        }
    };
    auto foliage = [&](Color c) {
        uint32_t rng = 0x5EED1234u + c.r * 77u;
        g.SetColor(Color{ 74, 78, 88, 255 });
        g.AddBox({ 0.0f, 0.24f, 0.0f }, 1.5f, 0.48f, 1.5f);
        g.SetColor(Color{ 58, 42, 32, 255 });
        g.AddBox({ 0.0f, 0.50f, 0.0f }, 1.3f, 0.06f, 1.3f);
        g.SetColor(Color{ 92, 72, 58, 255 });
        limb({ 0, 0.4f, 0 }, { 0.06f, 1.6f, 0.03f }, 0.17f, 0.12f, 9);
        limb({ 0.06f, 1.6f, 0.03f }, { 0.0f, 3.4f, 0.0f }, 0.12f, 0.06f, 8);
        const float o[8][4] = { { 0.0f, 4.1f, 0.0f, 1.45f }, { 1.05f, 3.4f, 0.35f, 1.05f }, { -0.95f, 3.5f, -0.45f, 1.10f }, { 0.25f, 3.3f, -1.10f, 1.0f },
                                { -0.35f, 3.2f, 1.10f, 1.0f }, { 0.25f, 5.0f, 0.15f, 0.95f }, { -0.65f, 4.4f, 0.55f, 0.95f }, { 0.75f, 4.35f, -0.55f, 0.95f } };
        for (int i = 1; i < 5; ++i) limb({ 0.04f, 2.0f + 0.25f * static_cast<float>(i), 0.0f }, { o[i][0] * 0.8f, o[i][1], o[i][2] * 0.8f }, 0.06f, 0.025f, 5);
        for (int i = 0; i < 8; ++i) {
            const int n = static_cast<int>(46.0f * o[i][3] * o[i][3]);
            for (int k = 0; k < n; ++k) {
                const float y = RngRange(rng, -1.0f, 1.0f), a = RngRange(rng, 0.0f, 2.0f * PI), r = std::sqrt(1.0f - y * y);
                const Vector3 d{ std::cos(a) * r, y, std::sin(a) * r };
                const float rad = o[i][3] * std::pow(RngRange(rng, 0.25f, 1.0f), 0.4f), s = RngRange(rng, 0.36f, 0.56f);
                const Vector3 q{ o[i][0] + d.x * rad, o[i][1] + d.y * rad * 0.88f, o[i][2] + d.z * rad };
                Vector3 t = Vector3Normalize(Vector3CrossProduct(d, { RngRange(rng, -1, 1), RngRange(rng, -1, 1), RngRange(rng, -1, 1) }));
                Vector3 b = Vector3Normalize(Vector3Add(Vector3CrossProduct(d, t), Vector3Scale(d, RngRange(rng, -0.7f, 0.7f))));
                t = Vector3Scale(t, s); b = Vector3Scale(b, s);
                // Darker inside the crown and at the bottom: light is already partly stopped there
                const float shade = (0.52f + 0.48f * rad / o[i][3]) * (0.72f + 0.28f * std::clamp((q.y - 2.4f) / 2.4f, 0.0f, 1.0f)) * RngRange(rng, 0.80f, 1.12f);
                // Far away: one card out of three, larger, at the same places. The crown keeps its outline
                const float leafKind = 10.0f + std::floor(RngRange(rng, 0.0f, 8.0f));
                if (g.coarse) { if (k % 3 != 0) continue; t = Vector3Scale(t, 1.55f); b = Vector3Scale(b, 1.55f); }
                g.SetColor(Shade(c, shade));
                const Vector3 p[4] = { Vector3Subtract(Vector3Subtract(q, t), b), Vector3Subtract(Vector3Add(q, t), b), Vector3Add(Vector3Add(q, t), b), Vector3Add(Vector3Subtract(q, t), b) };
                card(p, leafKind, 0.0f, 0.999f, Vector3Normalize(Vector3Add(d, { 0.0f, 0.35f, 0.0f })));
            }
        }
    };
    switch (kind) {
        case CityLightPropKind::Tree:    foliage(Color{ 62, 104, 46, 255 });  break;
        case CityLightPropKind::Blossom: foliage(Color{ 226, 122, 168, 255 }); break;
        case CityLightPropKind::Bench:
            g.SetColor(Color{ 122, 86, 58, 255 });
            for (float z : { -0.22f, 0.0f, 0.22f }) g.AddBox({ 0.0f, 0.55f, z }, 2.0f, 0.07f, 0.17f);
            for (float y : { 0.80f, 1.02f })        g.AddBox({ 0.0f, y, -0.34f }, 2.0f, 0.16f, 0.06f);
            g.SetColor(Color{ 58, 62, 74, 255 });
            for (float x : { -0.8f, 0.8f }) { g.AddBox({ x, 0.27f, 0.0f }, 0.09f, 0.54f, 0.52f); g.AddBox({ x, 0.80f, -0.38f }, 0.09f, 0.60f, 0.07f); }
            break;
        case CityLightPropKind::Vending:
            g.SetColor(Color{ 46, 54, 78, 255 });
            g.AddBox({ 0.0f, 1.05f, 0.0f }, 1.15f, 2.1f, 0.85f);
            g.SetColor(Color{ 210, 240, 255, 255 });
            g.AddBox({ -0.12f, 1.35f, 0.44f }, 0.72f, 1.15f, 0.04f);
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 4; ++c) {
                    g.SetColor((r + c) % 3 == 0 ? Color{ 235, 60, 70, 255 } : ((r + c) % 3 == 1 ? Color{ 50, 170, 235, 255 } : Color{ 250, 190, 50, 255 }));
                    g.AddBox({ -0.38f + 0.17f * static_cast<float>(c), 0.98f + 0.36f * static_cast<float>(r), 0.48f }, 0.11f, 0.22f, 0.04f);
                }
            }
            break;
        case CityLightPropKind::Stall:
            g.SetColor(Color{ 92, 66, 50, 255 });
            g.AddBox({ 0.0f, 0.55f, 0.55f }, 3.4f, 1.1f, 0.5f);
            g.SetColor(Color{ 66, 58, 62, 255 });
            g.AddBox({ 0.0f, 1.35f, -0.95f }, 3.4f, 2.7f, 0.12f);
            for (float x : { -1.62f, 1.62f }) g.AddBox({ x, 1.35f, 0.85f }, 0.12f, 2.7f, 0.12f);
            for (int k = 0; k < 6; ++k) {
                g.SetColor((k & 1) ? Color{ 236, 230, 218, 255 } : Color{ 204, 48, 52, 255 });
                g.AddSlabRamp({ -1.55f + 0.62f * static_cast<float>(k), 2.95f, -1.05f }, { -1.55f + 0.62f * static_cast<float>(k), 2.45f, 1.35f }, 0.31f, 0.08f);
            }
            for (int k = 0; k < 3; ++k) {
                g.SetColor(Color{ 255, 176, 84, 255 });
                g.AddOctahedron({ -1.0f + static_cast<float>(k), 2.05f, 1.1f }, 0.2f, 0.28f);
            }
            break;
        case CityLightPropKind::Bin:
            g.SetColor(Color{ 54, 84, 78, 255 });
            g.AddPole({ 0.0f, 0.06f, 0.0f }, { 0.0f, 1.02f, 0.0f }, 0.33f, 0.38f, 20);
            g.AddPole({ 0.0f, 1.12f, 0.0f }, { 0.0f, 1.30f, 0.0f }, 0.42f, 0.16f, 20);
            g.SetColor(Color{ 38, 44, 52, 255 });
            g.AddPole({ 0.0f, 1.00f, 0.0f }, { 0.0f, 1.12f, 0.0f }, 0.42f, 0.42f, 20);
            break;
        case CityLightPropKind::Palm: {
            Vector3 p{ 0.0f, 0.0f, 0.0f };
            const int joint = g.coarse ? 4 : 1;
            Vector3 low = p;
            for (int k = 0; k < 26; ++k) { // Curved trunk, ringed by the scars of the old fronds
                const float t = static_cast<float>(k) / 26.0f, r = 0.25f - 0.10f * t + (k == 0 ? 0.08f : 0.0f);
                const Vector3 q{ 1.0f * std::pow(static_cast<float>(k + 1) / 26.0f, 2.0f), p.y + 0.30f, 0.0f };
                g.SetColor(Shade(Color{ 150, 128, 104, 255 }, (k & 1) ? 0.88f : 1.0f));
                if ((k + 1) % joint == 0 || k == 25) { limb(low, q, r * (g.coarse ? 1.05f : 1.0f), r * 0.90f, 10); low = q; }
                p = q;
            }
            uint32_t rng = 0xA17E5EEDu;
            for (int k = 0; k < 22; ++k) { // Fronds: a folded ribbon along an arc
                const float a = 2.0f * PI * (static_cast<float>(k) * 0.382f), lift = 1.15f - 1.75f * static_cast<float>(k) / 22.0f, len = RngRange(rng, 3.0f, 3.7f);
                const float c = std::cos(a), s = std::sin(a);
                const Color leafC = Shade(k > 18 ? Color{ 150, 128, 70, 255 } : Color{ 76, 112, 56, 255 }, RngRange(rng, 0.80f, 1.08f));
                Vector3 prev = p;
                const int n = g.coarse ? 3 : 7;
                for (int q = 1; q <= n; ++q) {
                    const float t = static_cast<float>(q) / n, el = lift - 1.9f * t * t * (0.55f + 0.2f * lift);
                    const Vector3 dir{ c * std::cos(el), std::sin(el), s * std::cos(el) };
                    const Vector3 cur = Vector3Add(prev, Vector3Scale(dir, len / n));
                    auto wid = [&](float x) { return 0.62f * std::sin(PI * std::min(1.0f, 0.10f + 0.86f * x)) + 0.05f; };
                    const float w0 = wid(t - 1.0f / n), w1 = wid(t);
                    const Vector3 sd{ -s, 0.0f, c }, up = Vector3CrossProduct(sd, dir);
                    g.SetColor(leafC);
                    for (float side : { 1.0f, -1.0f }) {
                        auto edge = [&](Vector3 o, float w) { return Vector3Add(o, Vector3Add(Vector3Scale(sd, side * w), Vector3{ 0.0f, -0.42f * w, 0.0f })); };
                        const Vector3 v[4] = { prev, cur, edge(cur, w1), edge(prev, w0) };
                        const float u0 = 20.0f + (t - 1.0f / n), u1 = 20.0f + t - 0.001f;
                        const Vector2 tx[4] = { { u0, 0.0f }, { u1, 0.0f }, { u1, 0.999f }, { u0, 0.999f } };
                        const Vector3 nn = Vector3Normalize(Vector3Add(Vector3Scale(up, up.y < 0.0f ? -1.0f : 1.0f), Vector3Scale(sd, side * 0.45f)));
                        g.AddTexturedQuad(v, tx, nn);
                        const Vector3 r[4] = { v[3], v[2], v[1], v[0] };
                        const Vector2 ry[4] = { tx[3], tx[2], tx[1], tx[0] };
                        g.AddTexturedQuad(r, ry, nn);
                    }
                    prev = cur;
                }
            }
            g.SetColor(Color{ 118, 80, 44, 255 });
            for (int k = 0; k < 4; ++k) g.AddOctahedron({ p.x + 0.26f * std::cos(static_cast<float>(k) * 1.57f), p.y - 0.18f, p.z + 0.26f * std::sin(static_cast<float>(k) * 1.57f) }, 0.15f, 0.18f);
            break;
        }
        case CityLightPropKind::Cafe:    BuildCafeMesh(g);         break;
        case CityLightPropKind::Scooter: BuildScooterMesh(g);      break;
        case CityLightPropKind::Posters: BuildPosterColumnMesh(g); break;
        case CityLightPropKind::Hydrant: BuildHydrantMesh(g);      break;
        case CityLightPropKind::Parasol:
            g.SetColor(Color{ 238, 234, 226, 255 });
            g.AddBox({ 0.0f, 1.2f, 0.0f }, 0.07f, 2.4f, 0.07f);
            for (int k = 0; k < 10; ++k) {
                const float a0 = 2.0f * PI * static_cast<float>(k) / 10.0f, a1 = a0 + 2.0f * PI / 10.0f;
                g.SetColor((k & 1) ? Color{ 240, 236, 228, 255 } : Color{ 232, 82, 78, 255 });
                const Vector3 p0{ std::cos(a0) * 1.55f, 2.0f, std::sin(a0) * 1.55f }, p1{ std::cos(a1) * 1.55f, 2.0f, std::sin(a1) * 1.55f }, t{ 0.0f, 2.6f, 0.0f };
                g.AddTri(t, p1, p0);
                g.AddTri(t, p0, p1);
            }
            g.SetColor(Color{ 74, 168, 196, 255 });
            g.AddBox({ 1.1f, 0.10f, 0.6f }, 0.8f, 0.06f, 1.9f);
            g.SetColor(Color{ 246, 210, 96, 255 });
            g.AddBox({ -1.0f, 0.10f, 0.5f }, 0.8f, 0.06f, 1.9f);
            break;
        default: break;
    }
}

void BuildSkyCarMesh(ArenaMeshBuilder& g) {
    g.SetColor(Color{ 58, 66, 86, 255 });
    g.AddBox({ 0.0f, 0.0f, 0.0f }, 2.1f, 0.55f, 5.0f);
    g.AddBox({ 0.0f, 0.02f, 2.75f }, 1.6f, 0.38f, 0.7f);
    g.SetColor(Color{ 24, 32, 48, 255 });
    g.AddSlabRamp({ 0.0f, 0.75f, 0.6f }, { 0.0f, 0.30f, 1.9f }, 0.78f, 0.12f);
    g.AddBox({ 0.0f, 0.52f, -0.5f }, 1.6f, 0.52f, 2.2f);
    g.SetColor(Color{ 96, 104, 122, 255 });
    for (float x : { -1.25f, 1.25f }) for (float z : { -1.6f, 1.6f }) g.AddBox({ x, -0.12f, z }, 0.55f, 0.42f, 1.3f);
    g.AddBox({ 0.0f, 0.75f, -2.35f }, 2.3f, 0.08f, 0.45f);
}

} // namespace game
