#include "prop_models.h"

#include "city_mesh.h"
#include "config.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace game {

namespace {

struct Rnd {
    uint32_t s;
    float operator()(float lo, float hi) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return lo + (hi - lo) * static_cast<float>(s & 0xFFFFFFu) / 16777215.0f; }
};

Color Tone(Color c, float k) {
    auto f = [&](unsigned char v) { return static_cast<unsigned char>(std::clamp(static_cast<float>(v) * k, 0.0f, 255.0f)); };
    return Color{ f(c.r), f(c.g), f(c.b), c.a };
}

Matrix Mul(const Matrix& a, const Matrix& b) { return MatrixMultiply(a, b); }
Matrix At(float x, float y, float z) { return MatrixTranslate(x, y, z); }

// One face with its own normal, always turned away from "inside"
void Face(ArenaMeshBuilder& g, const Matrix& m, Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 inside) {
    g.AddQuadOut(Vector3Transform(a, m), Vector3Transform(b, m), Vector3Transform(c, m), Vector3Transform(d, m), Vector3Transform(inside, m));
}

// Box with small chamfers: the edges catch the light like a real object
void Box(ArenaMeshBuilder& g, const Matrix& m, Vector3 s, float bevel = 0.0f) {
    const Vector3 h{ s.x * 0.5f, s.y * 0.5f, s.z * 0.5f };
    const float   b = std::min(bevel, 0.45f * std::min(s.x, std::min(s.y, s.z)));
    const Vector3 o{ 0, 0, 0 };
    for (int ax = 0; ax < 3; ++ax) for (float sd : { -1.0f, 1.0f }) {
        auto P = [&](float n, float u, float v) {
            Vector3 p{};
            float* f = &p.x;
            const float* q = &h.x;
            f[ax] = sd * (q[ax] - n); f[(ax + 1) % 3] = u; f[(ax + 2) % 3] = v;
            return p;
        };
        const float* q = &h.x;
        const float hu = q[(ax + 1) % 3], hv = q[(ax + 2) % 3];
        Face(g, m, P(0, -hu + b, -hv + b), P(0, hu - b, -hv + b), P(0, hu - b, hv - b), P(0, -hu + b, hv - b), o);
        if (b <= 0.0f) continue;
        for (float e : { -1.0f, 1.0f }) { // Half of every chamfer belongs to each axis: only the first axis pair draws it
            Face(g, m, P(0, e * (hu - b), -hv + b), P(0, e * (hu - b), hv - b), P(b, e * hu, hv - b), P(b, e * hu, -hv + b), o);
            for (float w : { -1.0f, 1.0f }) if (ax == 0) {
                const Vector3 c0 = P(0, e * (hu - b), w * (hv - b)), c1 = P(b, e * hu, w * (hv - b)), c2 = P(b, e * (hu - b), w * hv);
                Face(g, m, c0, c1, c2, c2, o);
            }
        }
    }
}

// Turned shape around the local Y axis: profile of (radius, height), smooth around, smooth along when asked
void Lathe(ArenaMeshBuilder& g, const Matrix& m, const std::vector<Vector2>& pr, int segs, bool smooth = false, float dent = 0.0f, uint32_t seed = 1u) {
    std::vector<Vector2> nr(pr.size());
    auto segN = [&](size_t i) { const Vector2 d{ pr[i + 1].x - pr[i].x, pr[i + 1].y - pr[i].y }; const float l = std::max(1e-5f, std::hypot(d.x, d.y)); return Vector2{ d.y / l, -d.x / l }; };
    for (size_t i = 0; i < pr.size(); ++i) {
        const Vector2 a = segN(i == 0 ? 0 : i - 1), b = segN(std::min(i, pr.size() - 2));
        nr[i] = Vector2Normalize({ a.x + b.x, a.y + b.y });
    }
    const Matrix rot{ m.m0, m.m4, m.m8, 0, m.m1, m.m5, m.m9, 0, m.m2, m.m6, m.m10, 0, 0, 0, 0, 1 };
    const float da = static_cast<float>(seed % 97u) * 0.21f, dy = pr.front().y + (pr.back().y - pr.front().y) * (0.35f + 0.3f * static_cast<float>(seed % 7u) / 7.0f);
    auto pt = [&](size_t i, int k) {
        const float a = 2.0f * PI * static_cast<float>(k % segs) / static_cast<float>(segs);
        float r = pr[i].x;
        if (dent > 0.0f) { const float ca = std::cos(a - da), h = (pr[i].y - dy) / 0.28f; if (ca > 0.0f) r -= dent * std::pow(ca, 6.0f) * std::exp(-h * h); }
        return Vector3Transform({ std::cos(a) * r, pr[i].y, std::sin(a) * r }, m);
    };
    auto nm = [&](Vector2 n, int k) {
        const float a = 2.0f * PI * static_cast<float>(k % segs) / static_cast<float>(segs);
        return Vector3Normalize(Vector3Transform({ std::cos(a) * n.x, n.y, std::sin(a) * n.x }, rot));
    };
    for (size_t i = 0; i + 1 < pr.size(); ++i) {
        const Vector2 f = segN(i), n0 = smooth ? nr[i] : f, n1 = smooth ? nr[i + 1] : f;
        for (int k = 0; k < segs; ++k) {
            const Vector3 p[4] = { pt(i, k), pt(i + 1, k), pt(i + 1, k + 1), pt(i, k + 1) };
            const Vector3 n[4] = { nm(n0, k), nm(n1, k), nm(n1, k + 1), nm(n0, k + 1) };
            const Vector2 t[4] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
            g.AddSmoothQuad(p, t, n);
        }
    }
}

void Disc(ArenaMeshBuilder& g, const Matrix& m, float r, float y, int segs, bool up) {
    for (int k = 0; k < segs; ++k) {
        const float a = 2.0f * PI * static_cast<float>(k) / static_cast<float>(segs), b = 2.0f * PI * static_cast<float>(k + 1) / static_cast<float>(segs);
        const Vector3 c = Vector3Transform({ 0, y, 0 }, m), p = Vector3Transform({ std::cos(a) * r, y, std::sin(a) * r }, m), q = Vector3Transform({ std::cos(b) * r, y, std::sin(b) * r }, m);
        if (up) g.AddTri(c, q, p); else g.AddTri(c, p, q);
    }
}

// Flat polygon (fan), both sides visible
void Fan(ArenaMeshBuilder& g, const Matrix& m, std::initializer_list<Vector2> pts, float z) {
    const Vector2* p = pts.begin();
    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        const Vector3 a = Vector3Transform({ p[0].x, p[0].y, z }, m), b = Vector3Transform({ p[i].x, p[i].y, z }, m), c = Vector3Transform({ p[i + 1].x, p[i + 1].y, z }, m);
        const Vector3 n = Vector3Subtract(Vector3Transform({ 0, 0, 1 }, m), Vector3Transform({ 0, 0, 0 }, m));
        if (Vector3DotProduct(Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a)), n) > 0.0f) g.AddTri(a, b, c); else g.AddTri(a, c, b);
    }
}

// Orange diamond with a flame, facing local +Z
void FlameSign(ArenaMeshBuilder& g, const Matrix& m, float s) {
    g.SetColor(Color{ 24, 22, 22, 255 });    Fan(g, m, { { 0, -s }, { s, 0 }, { 0, s }, { -s, 0 } }, 0.0f);
    g.SetColor(Color{ 226, 60, 30, 255 });   Fan(g, m, { { 0, -s * 0.90f }, { s * 0.90f, 0 }, { 0, s * 0.90f }, { -s * 0.90f, 0 } }, 0.006f);
    g.SetColor(Color{ 18, 16, 16, 255 });
    Fan(g, m, { { 0, -s * 0.30f }, { s * 0.26f, -s * 0.18f }, { s * 0.30f, s * 0.08f }, { s * 0.16f, s * 0.30f }, { s * 0.02f, s * 0.60f }, { -s * 0.10f, s * 0.26f }, { -s * 0.28f, s * 0.14f }, { -s * 0.26f, -s * 0.18f } }, 0.012f);
    Fan(g, m, { { -s * 0.32f, -s * 0.46f }, { s * 0.32f, -s * 0.46f }, { s * 0.32f, -s * 0.38f }, { -s * 0.32f, -s * 0.38f } }, 0.012f);
    g.SetColor(Color{ 226, 60, 30, 255 });
    Fan(g, m, { { 0, -s * 0.24f }, { s * 0.11f, -s * 0.12f }, { s * 0.05f, s * 0.14f }, { -s * 0.09f, -s * 0.02f } }, 0.018f);
}

// Yellow triangle with a lightning bolt, facing local +Z
void BoltSign(ArenaMeshBuilder& g, const Matrix& m, float s) {
    g.SetColor(Color{ 20, 20, 20, 255 });   Fan(g, m, { { -s, -s * 0.72f }, { s, -s * 0.72f }, { 0, s } }, 0.0f);
    g.SetColor(Color{ 250, 200, 24, 255 }); Fan(g, m, { { -s * 0.80f, -s * 0.60f }, { s * 0.80f, -s * 0.60f }, { 0, s * 0.76f } }, 0.006f);
    g.SetColor(Color{ 20, 20, 20, 255 });
    Fan(g, m, { { s * 0.12f, s * 0.42f }, { -s * 0.20f, -s * 0.10f }, { -s * 0.02f, -s * 0.08f } }, 0.012f);
    Fan(g, m, { { -s * 0.04f, -s * 0.02f }, { s * 0.20f, -s * 0.02f }, { -s * 0.08f, -s * 0.52f } }, 0.012f);
}

void Rod(ArenaMeshBuilder& g, const Matrix& m, Vector3 a, Vector3 b, float r, int segs = 8) {
    g.AddPole(Vector3Transform(a, m), Vector3Transform(b, m), r, r, segs);
}

const Matrix kId = MatrixIdentity();

} // namespace

void BuildFuelTankMesh(ArenaMeshBuilder& g) {
    // Concrete base and steel cradle
    g.SetColor(Color{ 128, 126, 122, 255 });
    Box(g, At(0, 0.12f, 0), { 2.3f, 0.24f, 4.6f }, 0.05f);
    g.SetColor(Color{ 62, 64, 70, 255 });
    for (float z : { -1.45f, 1.45f }) {
        for (float x : { -0.72f, 0.72f }) {
            Box(g, Mul(MatrixRotateZ(x > 0 ? 0.16f : -0.16f), At(x, 0.56f, z)), { 0.16f, 0.80f, 0.20f }, 0.02f);
            Box(g, At(x * 1.12f, 0.27f, z), { 0.42f, 0.05f, 0.40f }, 0.01f);
        }
        Box(g, At(0, 0.62f, z), { 1.40f, 0.12f, 0.14f }, 0.02f);
    }
    // Shell: lying cylinder with domed ends
    const float R = 0.98f, L = 1.85f, cy = 1.52f;
    const Matrix lie = Mul(MatrixRotateX(PI * 0.5f), At(0, cy, 0));
    std::vector<Vector2> shell;
    for (int i = 0; i <= 7; ++i) { const float a = PI * 0.5f * static_cast<float>(i) / 7.0f; shell.push_back({ R * std::sin(a), -L - 0.45f * std::cos(a) }); }
    const std::vector<Vector2> dome = shell;
    g.SetColor(Color{ 206, 208, 206, 255 });
    Lathe(g, lie, dome, 40, true);
    std::vector<Vector2> dome2;
    for (int i = 7; i >= 0; --i) dome2.push_back({ dome[static_cast<size_t>(i)].x, -dome[static_cast<size_t>(i)].y });
    Lathe(g, lie, dome2, 40, true);
    const Color bands[5] = { Color{ 204, 206, 204, 255 }, Color{ 196, 44, 30, 255 }, Color{ 204, 206, 204, 255 }, Color{ 196, 44, 30, 255 }, Color{ 204, 206, 204, 255 } };
    const float at[6] = { -L, -1.25f, -0.95f, 0.95f, 1.25f, L };
    for (int i = 0; i < 5; ++i) { g.SetColor(bands[i]); Lathe(g, lie, { { R, at[i] }, { R, at[i + 1] } }, 40); }
    // Welded hoops and straps on the cradle
    g.SetColor(Color{ 148, 150, 150, 255 });
    for (float z : { -L, -0.62f, 0.62f, L }) Lathe(g, lie, { { R, z - 0.03f }, { R + 0.022f, z - 0.02f }, { R + 0.022f, z + 0.02f }, { R, z + 0.03f } }, 40, true);
    g.SetColor(Color{ 70, 72, 78, 255 });
    for (float z : { -1.45f, 1.45f }) Lathe(g, lie, { { R, z - 0.07f }, { R + 0.03f, z - 0.07f }, { R + 0.03f, z + 0.07f }, { R, z + 0.07f } }, 40);
    // Manhole, valve wheel, vent pipe, walkway
    g.SetColor(Color{ 120, 122, 126, 255 });
    Lathe(g, At(0, cy + R - 0.05f, 0), { { 0.36f, 0.0f }, { 0.36f, 0.16f }, { 0.42f, 0.16f }, { 0.42f, 0.24f }, { 0.0f, 0.27f } }, 24);
    for (int k = 0; k < 8; ++k) { const float a = PI * 0.25f * static_cast<float>(k); Lathe(g, At(std::cos(a) * 0.37f, cy + R + 0.17f, std::sin(a) * 0.37f), { { 0.03f, 0 }, { 0.03f, 0.05f }, { 0, 0.05f } }, 6); }
    g.SetColor(Color{ 196, 44, 30, 255 });
    for (int k = 0; k < 16; ++k) { // Wheel
        const float a = PI * 0.125f * static_cast<float>(k), b = a + PI * 0.125f;
        Rod(g, At(0, cy + R + 0.42f, 0.9f), { std::cos(a) * 0.19f, 0, std::sin(a) * 0.19f }, { std::cos(b) * 0.19f, 0, std::sin(b) * 0.19f }, 0.022f, 6);
        if (k % 4 == 0) Rod(g, At(0, cy + R + 0.42f, 0.9f), { 0, 0, 0 }, { std::cos(a) * 0.19f, 0, std::sin(a) * 0.19f }, 0.014f, 5);
    }
    g.SetColor(Color{ 110, 112, 116, 255 });
    Rod(g, kId, { 0, cy + R - 0.05f, 0.9f }, { 0, cy + R + 0.42f, 0.9f }, 0.045f, 10);
    Rod(g, kId, { 0.25f, cy + R - 0.1f, -1.0f }, { 0.25f, cy + R + 0.55f, -1.0f }, 0.04f, 10);
    Rod(g, kId, { 0.25f, cy + R + 0.55f, -1.0f }, { 0.45f, cy + R + 0.45f, -1.0f }, 0.04f, 10);
    // Ladder
    g.SetColor(Color{ 214, 172, 40, 255 });
    for (float z : { 0.32f, 0.74f }) { Rod(g, kId, { 1.16f, 0.24f, z }, { 1.10f, 2.55f, z }, 0.028f, 7); Rod(g, kId, { 1.10f, 2.55f, z }, { 0.60f, 2.62f, z }, 0.028f, 7); }
    for (int k = 0; k < 8; ++k) Rod(g, kId, { 1.155f - 0.0075f * static_cast<float>(k), 0.45f + 0.28f * static_cast<float>(k), 0.32f }, { 1.155f - 0.0075f * static_cast<float>(k), 0.45f + 0.28f * static_cast<float>(k), 0.74f }, 0.018f, 6);
    // Outlet pipe with a flange and a gauge
    g.SetColor(Color{ 92, 96, 102, 255 });
    Rod(g, kId, { 0, 0.62f, 2.12f }, { 0, 0.62f, 2.42f }, 0.10f, 14);
    Rod(g, kId, { 0, 1.0f, 2.18f }, { 0, 0.62f, 2.18f }, 0.09f, 14);
    Lathe(g, Mul(MatrixRotateX(PI * 0.5f), At(0, 0.62f, 2.42f)), { { 0.10f, -0.03f }, { 0.17f, -0.03f }, { 0.17f, 0.03f }, { 0.0f, 0.03f } }, 16);
    // Signs on both sides and on the ends
    for (float s : { -1.0f, 1.0f }) {
        const Matrix side = Mul(MatrixRotateY(s * PI * 0.5f), At(s * (R + 0.03f), cy, -0.05f));
        FlameSign(g, side, 0.46f);
        FlameSign(g, Mul(MatrixRotateY(s > 0 ? 0.0f : PI), At(0, cy + 0.10f, s * (L + 0.47f))), 0.40f);
        g.SetColor(Color{ 30, 30, 34, 255 });
        for (float z : { -1.7f, -1.58f }) Fan(g, Mul(MatrixRotateY(s * PI * 0.5f), At(s * (R + 0.012f), cy, z)), { { -0.03f, -0.22f }, { 0.03f, -0.22f }, { 0.03f, 0.22f }, { -0.03f, 0.22f } }, 0.0f);
    }
    // Amber beacon
    g.SetColor(Color{ 40, 40, 44, 255 });
    Lathe(g, At(0, cy + R - 0.02f, -0.62f), { { 0.12f, 0 }, { 0.12f, 0.08f }, { 0.0f, 0.08f } }, 14);
    g.SetColor(Color{ 255, 132, 24, 255 });
    Lathe(g, At(0, cy + R + 0.06f, -0.62f), { { 0.09f, 0 }, { 0.09f, 0.12f }, { 0.05f, 0.18f }, { 0.0f, 0.19f } }, 14, true);
}

static void Drum(ArenaMeshBuilder& g, const Matrix& m, Color c, uint32_t seed, bool sign) {
    const float r = 0.36f, h = 1.06f;
    g.SetColor(c);
    std::vector<Vector2> pr{ { r - 0.03f, 0.0f }, { r + 0.012f, 0.012f }, { r + 0.012f, 0.045f }, { r, 0.06f } };
    for (int i = 1; i < 6; ++i) pr.push_back({ r, 0.06f + 0.048f * static_cast<float>(i) });
    for (float y : { 0.35f, 0.70f }) { // Rolled ribs
        pr.push_back({ r, y - 0.035f }); pr.push_back({ r + 0.020f, y - 0.012f }); pr.push_back({ r + 0.020f, y + 0.012f }); pr.push_back({ r, y + 0.035f });
        for (int i = 1; i < 6; ++i) pr.push_back({ r, y + 0.035f + (y < 0.5f ? 0.047f : 0.043f) * static_cast<float>(i) });
    }
    pr.push_back({ r, h - 0.06f }); pr.push_back({ r + 0.012f, h - 0.045f }); pr.push_back({ r + 0.012f, h - 0.012f }); pr.push_back({ r - 0.01f, h }); pr.push_back({ r - 0.03f, h - 0.03f });
    Lathe(g, m, pr, 26, true, 0.05f + 0.05f * static_cast<float>(seed % 5u) / 5.0f, seed);
    g.SetColor(Tone(c, 0.82f));
    Disc(g, m, r - 0.028f, h - 0.03f, 26, true);
    Disc(g, m, r - 0.02f, 0.0f, 26, false);
    g.SetColor(Color{ 150, 150, 148, 255 }); // Bungs
    Lathe(g, Mul(At(0.20f, h - 0.03f, 0.0f), m), { { 0.05f, 0 }, { 0.05f, 0.025f }, { 0, 0.025f } }, 10);
    Lathe(g, Mul(At(-0.21f, h - 0.03f, 0.06f), m), { { 0.03f, 0 }, { 0.03f, 0.02f }, { 0, 0.02f } }, 8);
    if (sign) for (int k = 0; k < 3; ++k) FlameSign(g, Mul(At(0, h * 0.5f, r + 0.024f), Mul(MatrixRotateY(2.0f * PI * static_cast<float>(k) / 3.0f), m)), 0.19f);
}

static void Pallet(ArenaMeshBuilder& g, float y, float yaw) {
    const Matrix m = Mul(MatrixRotateY(yaw), At(0, y, 0));
    for (int k = 0; k < 7; ++k) { g.SetColor(Tone(Color{ 150, 116, 78, 255 }, 0.85f + 0.06f * static_cast<float>((k * 5) % 4))); Box(g, Mul(At(0, 0.135f, -0.75f + 0.25f * static_cast<float>(k)), m), { 1.70f, 0.03f, 0.19f }); }
    g.SetColor(Color{ 118, 90, 60, 255 });
    for (float x : { -0.76f, 0.0f, 0.76f }) Box(g, Mul(At(x, 0.06f, 0), m), { 0.13f, 0.12f, 1.66f });
}

void BuildFuelDrumsMesh(ArenaMeshBuilder& g) {
    Pallet(g, 0.0f, 0.0f);
    const Color cols[7] = { Color{ 188, 40, 28, 255 }, Color{ 198, 48, 30, 255 }, Color{ 32, 74, 128, 255 }, Color{ 184, 38, 28, 255 }, Color{ 214, 128, 26, 255 }, Color{ 190, 42, 28, 255 }, Color{ 34, 78, 132, 255 } };
    int n = 0;
    for (float x : { -0.40f, 0.40f }) for (float z : { -0.40f, 0.40f }) { Drum(g, Mul(MatrixRotateY(0.7f * static_cast<float>(n) + 0.2f), At(x, 0.15f, z)), cols[n], 11u + static_cast<uint32_t>(n) * 7u, true); ++n; }
    Pallet(g, 1.21f, 0.10f);
    for (int k = 0; k < 3; ++k) { const float a = 2.0f * PI * static_cast<float>(k) / 3.0f + 0.4f; Drum(g, Mul(MatrixRotateY(1.3f * static_cast<float>(k)), At(std::cos(a) * 0.44f, 1.36f, std::sin(a) * 0.44f)), cols[4 + k], 31u + static_cast<uint32_t>(k) * 5u, true); }
    // One rolled on the ground, half crushed, and its puddle of fuel
    Drum(g, Mul(Mul(MatrixRotateX(PI * 0.5f), MatrixRotateY(0.35f)), At(1.32f, 0.36f, -0.45f)), Color{ 206, 120, 24, 255 }, 54u, false);
    // Ratchet straps
    g.SetColor(Color{ 226, 176, 30, 255 });
    for (float y : { 0.55f, 1.86f }) { const float e = y < 1.0f ? 0.79f : 0.84f; const int N = 28; for (int k = 0; k < N; ++k) {
        auto p = [&](int i) { const float a = 2.0f * PI * static_cast<float>(i % N) / static_cast<float>(N), c = std::cos(a), s = std::sin(a), q = y < 1.0f ? 1.0f / std::pow(std::pow(std::fabs(c), 5.0f) + std::pow(std::fabs(s), 5.0f), 0.2f) : 1.0f; return Vector3{ c * q * e, y, s * q * e }; };
        const Vector3 a = p(k), b = p(k + 1);
        g.AddQuadOut({ a.x, a.y - 0.03f, a.z }, { b.x, b.y - 0.03f, b.z }, { b.x, b.y + 0.03f, b.z }, { a.x, a.y + 0.03f, a.z }, { 0, y, 0 });
    } }
}

void BuildTransformerMesh(ArenaMeshBuilder& g) {
    g.SetColor(Color{ 132, 130, 126, 255 });
    Box(g, At(0, 0.12f, 0), { 2.1f, 0.24f, 1.9f }, 0.05f);
    const Color body{ 92, 108, 100, 255 };
    g.SetColor(body);
    Box(g, At(0, 0.95f, 0), { 1.15f, 1.40f, 0.80f }, 0.05f);
    g.SetColor(Tone(body, 0.85f));
    Box(g, At(0, 1.68f, 0), { 1.27f, 0.08f, 0.92f }, 0.02f);
    Box(g, At(0, 0.30f, 0), { 1.27f, 0.10f, 0.92f }, 0.02f);
    // Cooling fins
    g.SetColor(Tone(body, 0.95f));
    for (float s : { -1.0f, 1.0f }) {
        for (int k = 0; k < 9; ++k) Box(g, At(s * 0.76f, 0.95f, -0.40f + 0.10f * static_cast<float>(k)), { 0.36f, 1.05f, 0.028f });
        for (float y : { 0.45f, 1.45f }) Rod(g, kId, { s * 0.72f, y, -0.44f }, { s * 0.72f, y, 0.44f }, 0.05f, 10);
        for (int k = 0; k < 6; ++k) Box(g, At(-0.40f + 0.16f * static_cast<float>(k), 0.95f, s * 0.50f), { 0.03f, 1.0f, 0.20f });
    }
    // Oil reservoir on top, with its level gauge
    g.SetColor(Tone(body, 1.08f));
    Lathe(g, Mul(MatrixRotateZ(PI * 0.5f), At(0.0f, 2.02f, -0.34f)), { { 0.0f, -0.52f }, { 0.12f, -0.50f }, { 0.17f, -0.44f }, { 0.17f, 0.44f }, { 0.12f, 0.50f }, { 0.0f, 0.52f } }, 22, true);
    for (float x : { -0.34f, 0.34f }) Rod(g, kId, { x, 1.70f, -0.34f }, { x, 1.90f, -0.34f }, 0.04f, 8);
    // Brown porcelain insulators, copper heads and drooping cables
    for (int k = 0; k < 3; ++k) {
        const float x = -0.40f + 0.40f * static_cast<float>(k);
        std::vector<Vector2> pr{ { 0.10f, 0.0f } };
        for (int i = 0; i < 7; ++i) { const float y = 0.06f + 0.095f * static_cast<float>(i); pr.push_back({ 0.055f, y }); pr.push_back({ 0.135f - 0.006f * static_cast<float>(i), y + 0.025f }); pr.push_back({ 0.125f - 0.006f * static_cast<float>(i), y + 0.045f }); pr.push_back({ 0.055f, y + 0.055f }); }
        g.SetColor(Color{ 112, 54, 32, 255 });
        Lathe(g, At(x, 1.72f, 0.16f), pr, 18, true);
        g.SetColor(Color{ 196, 122, 66, 255 });
        Lathe(g, At(x, 2.40f, 0.16f), { { 0.05f, 0.0f }, { 0.05f, 0.10f }, { 0.0f, 0.12f } }, 10);
        g.SetColor(Color{ 26, 26, 30, 255 });
        Vector3 prev{ x, 2.48f, 0.16f };
        for (int i = 1; i <= 9; ++i) {
            const float t = static_cast<float>(i) / 9.0f;
            const Vector3 q{ x + (x * 0.25f) * t, 2.48f + 0.10f * std::sin(t * PI) - 2.24f * t * t * t, 0.16f + 0.72f * std::min(1.0f, t * 1.4f) };
            Rod(g, kId, prev, q, 0.030f, 7);
            prev = q;
        }
    }
    // Control cabinet with its door, padlock and lamp
    g.SetColor(Color{ 150, 152, 150, 255 });
    Box(g, At(0.0f, 0.86f, -0.72f), { 0.62f, 0.86f, 0.22f }, 0.02f);
    g.SetColor(Color{ 122, 124, 124, 255 });
    Box(g, At(0.0f, 0.86f, -0.84f), { 0.52f, 0.74f, 0.02f }, 0.005f);
    g.SetColor(Color{ 40, 40, 44, 255 });
    Box(g, At(0.20f, 0.86f, -0.86f), { 0.04f, 0.12f, 0.03f }, 0.005f);
    BoltSign(g, Mul(MatrixRotateY(PI), At(-0.02f, 0.98f, -0.855f)), 0.20f);
    BoltSign(g, At(0.0f, 1.02f, 0.62f), 0.30f);
    for (float s : { -1.0f, 1.0f }) BoltSign(g, Mul(MatrixRotateY(s * PI * 0.5f), At(s * 0.955f, 1.05f, 0.0f)), 0.30f);
    // Safety stripes at the foot
    for (int side = 0; side < 4; ++side) {
        const bool x = side < 2;
        const float sg = (side & 1) ? 1.0f : -1.0f, len = x ? 2.1f : 1.9f;
        const Matrix m = Mul(MatrixRotateY(x ? (sg > 0 ? 0.0f : PI) : sg * PI * 0.5f), x ? At(0, 0.12f, sg * 0.956f) : At(sg * 1.056f, 0.12f, 0));
        const int n = 10;
        for (int k = 0; k < n; ++k) {
            const float a = -0.5f * len + 0.06f + (len - 0.12f) * static_cast<float>(k) / static_cast<float>(n), b = a + (len - 0.12f) / static_cast<float>(n);
            g.SetColor((k & 1) ? Color{ 28, 28, 30, 255 } : Color{ 232, 178, 26, 255 });
            Fan(g, m, { { a, -0.06f }, { b, -0.06f }, { b + (k + 1 < n ? 0.05f : 0.0f), 0.06f }, { a + (k > 0 ? 0.05f : 0.0f), 0.06f } }, 0.0f);
        }
    }
}

// ---------------------------------------------------------------------------- Street life
void BuildCafeMesh(ArenaMeshBuilder& g) {
    Rnd r{ 0xCAFE01u };
    for (float tx : { -1.05f, 1.05f }) {
        g.SetColor(Color{ 52, 54, 58, 255 });
        Lathe(g, At(tx, 0, 0), { { 0.0f, 0.0f }, { 0.24f, 0.0f }, { 0.22f, 0.03f }, { 0.03f, 0.06f }, { 0.03f, 0.70f } }, 16);
        g.SetColor(Color{ 196, 190, 178, 255 });
        Lathe(g, At(tx, 0.70f, 0), { { 0.0f, 0.0f }, { 0.36f, 0.0f }, { 0.38f, 0.015f }, { 0.36f, 0.03f }, { 0.0f, 0.03f } }, 24);
        for (int k = 0; k < 2; ++k) { // Cups
            g.SetColor(Color{ 236, 232, 224, 255 });
            const float a = r(0.0f, 6.28f);
            Lathe(g, At(tx + std::cos(a) * 0.18f, 0.73f, std::sin(a) * 0.18f), { { 0.07f, 0.0f }, { 0.075f, 0.01f }, { 0.03f, 0.012f }, { 0.04f, 0.07f }, { 0.034f, 0.07f }, { 0.0f, 0.05f } }, 12);
        }
        for (int k = 0; k < 3; ++k) { // Bentwood chairs
            const float a = 2.0f * PI * static_cast<float>(k) / 3.0f + r(-0.4f, 0.4f) + tx;
            const Matrix m = Mul(MatrixRotateY(a), At(tx + std::sin(a) * 0.68f, 0, std::cos(a) * 0.68f));
            g.SetColor(Color{ 98, 60, 36, 255 });
            for (float x : { -0.17f, 0.17f }) { Rod(g, m, { x, 0, -0.16f }, { x * 0.9f, 0.45f, -0.15f }, 0.014f, 6); Rod(g, m, { x, 0, 0.20f }, { x * 0.9f, 0.90f, 0.19f }, 0.014f, 6); }
            for (float y : { 0.62f, 0.76f, 0.88f }) Rod(g, m, { -0.155f, y, 0.19f }, { 0.155f, y, 0.19f }, 0.012f, 6);
            g.SetColor(k == 1 ? Color{ 178, 58, 44, 255 } : Color{ 186, 150, 104, 255 });
            Lathe(g, Mul(At(0, 0.44f, 0), m), { { 0.0f, 0.0f }, { 0.19f, 0.0f }, { 0.20f, 0.02f }, { 0.18f, 0.035f }, { 0.0f, 0.035f } }, 16);
        }
    }
    // Shared parasol with its folds
    g.SetColor(Color{ 210, 206, 196, 255 });
    Lathe(g, At(0, 0, 0), { { 0.28f, 0.0f }, { 0.28f, 0.10f }, { 0.03f, 0.12f }, { 0.025f, 2.62f }, { 0.0f, 2.72f } }, 14);
    const int N = 8;
    for (int k = 0; k < N; ++k) {
        const float a0 = 2.0f * PI * static_cast<float>(k) / N, a1 = a0 + 2.0f * PI / N, am = 0.5f * (a0 + a1), R = 1.75f;
        g.SetColor((k & 1) ? Color{ 238, 232, 220, 255 } : Color{ 164, 40, 36, 255 });
        const Vector3 top{ 0, 2.66f, 0 }, p0{ std::cos(a0) * R, 2.18f, std::sin(a0) * R }, p1{ std::cos(a1) * R, 2.18f, std::sin(a1) * R }, pm{ std::cos(am) * R * 0.93f, 2.15f, std::sin(am) * R * 0.93f };
        const Vector3 h0 = Vector3Add(Vector3Lerp(top, p0, 0.5f), { 0, 0.05f, 0 }), h1 = Vector3Add(Vector3Lerp(top, p1, 0.5f), { 0, 0.05f, 0 }), hm = Vector3Lerp(top, pm, 0.5f);
        auto two = [&](Vector3 a, Vector3 b, Vector3 c) { g.AddTri(a, b, c); g.AddTri(a, c, b); };
        two(top, hm, h0); two(top, h1, hm); two(h0, hm, pm); two(h0, pm, p0); two(hm, h1, p1); two(hm, p1, pm);
        two(p0, pm, { pm.x, pm.y - 0.16f, pm.z }); two(p0, { pm.x, pm.y - 0.16f, pm.z }, { p0.x, p0.y - 0.16f, p0.z });
        two(pm, p1, { p1.x, p1.y - 0.16f, p1.z }); two(pm, { p1.x, p1.y - 0.16f, p1.z }, { pm.x, pm.y - 0.16f, pm.z });
    }
}

void BuildScooterMesh(ArenaMeshBuilder& g) {
    const Color paint{ 38, 120, 112, 255 };
    auto wheel = [&](float z) {
        const Matrix m = Mul(MatrixRotateZ(PI * 0.5f), At(0, 0.23f, z));
        g.SetColor(Color{ 24, 24, 26, 255 });
        std::vector<Vector2> t;
        for (int i = 0; i <= 10; ++i) { const float a = PI * static_cast<float>(i) / 10.0f - PI * 0.5f; t.push_back({ 0.175f + 0.055f * std::cos(a), 0.052f * std::sin(a) }); }
        Lathe(g, m, t, 22, true);
        g.SetColor(Color{ 176, 178, 182, 255 });
        Lathe(g, m, { { 0.0f, -0.045f }, { 0.05f, -0.045f }, { 0.13f, -0.02f }, { 0.175f, -0.04f }, { 0.175f, 0.04f }, { 0.13f, 0.02f }, { 0.05f, 0.045f }, { 0.0f, 0.045f } }, 22);
    };
    const Matrix lean = Mul(MatrixRotateZ(0.13f), kId);
    wheel(0.62f); wheel(-0.62f);
    g.SetColor(paint);
    Lathe(g, Mul(Mul(MatrixScale(0.62f, 1.0f, 1.0f), MatrixRotateX(PI * 0.5f)), Mul(At(0, 0.50f, -0.48f), lean)), { { 0.0f, -0.46f }, { 0.13f, -0.42f }, { 0.22f, -0.25f }, { 0.24f, 0.0f }, { 0.20f, 0.22f }, { 0.10f, 0.33f }, { 0.0f, 0.36f } }, 20, true); // Rear body
    Box(g, Mul(At(0, 0.26f, 0.12f), lean), { 0.30f, 0.06f, 0.56f }, 0.02f);
    Box(g, Mul(Mul(MatrixRotateX(-0.30f), At(0, 0.62f, 0.42f)), lean), { 0.40f, 0.62f, 0.05f }, 0.02f);
    Lathe(g, Mul(Mul(MatrixScale(0.45f, 1.0f, 1.0f), Mul(MatrixRotateX(PI * 0.5f), At(0, 0.36f, 0.64f))), lean), { { 0.0f, -0.24f }, { 0.12f, -0.18f }, { 0.17f, 0.0f }, { 0.12f, 0.18f }, { 0.0f, 0.24f } }, 14, true); // Mudguard
    g.SetColor(Color{ 32, 26, 24, 255 });
    Box(g, Mul(At(0, 0.79f, -0.42f), lean), { 0.27f, 0.09f, 0.62f }, 0.04f);
    g.SetColor(Color{ 150, 152, 156, 255 });
    Rod(g, lean, { 0, 0.30f, 0.60f }, { 0, 1.00f, 0.38f }, 0.028f, 10);
    Rod(g, lean, { -0.30f, 1.02f, 0.32f }, { 0.30f, 1.02f, 0.32f }, 0.018f, 8);
    for (float x : { -0.28f, 0.28f }) { Rod(g, lean, { x, 1.02f, 0.32f }, { x * 1.15f, 1.22f, 0.36f }, 0.008f, 5); Lathe(g, Mul(Mul(MatrixRotateX(PI * 0.5f), At(x * 1.15f, 1.25f, 0.36f)), lean), { { 0.0f, -0.012f }, { 0.055f, -0.01f }, { 0.055f, 0.01f }, { 0.0f, 0.012f } }, 12); }
    g.SetColor(Color{ 236, 232, 210, 255 });
    Lathe(g, Mul(Mul(MatrixRotateX(PI * 0.5f), At(0, 0.93f, 0.45f)), lean), { { 0.0f, -0.05f }, { 0.07f, -0.03f }, { 0.08f, 0.02f }, { 0.0f, 0.05f } }, 14, true);
    g.SetColor(Color{ 190, 30, 26, 255 });
    Box(g, Mul(At(0, 0.60f, -0.86f), lean), { 0.12f, 0.06f, 0.04f }, 0.01f);
    g.SetColor(Color{ 60, 62, 66, 255 });
    Rod(g, kId, { 0.10f, 0.30f, -0.1f }, { 0.24f, 0.0f, -0.05f }, 0.012f, 6);
}

void BuildPosterColumnMesh(ArenaMeshBuilder& g) {
    const float R = 0.62f;
    const Color iron{ 30, 62, 50, 255 };
    g.SetColor(iron);
    Lathe(g, kId, { { R + 0.12f, 0.0f }, { R + 0.12f, 0.18f }, { R + 0.04f, 0.30f }, { R, 0.36f } }, 32);
    Lathe(g, kId, { { R, 2.78f }, { R + 0.10f, 2.84f }, { R + 0.16f, 2.98f }, { R + 0.16f, 3.04f }, { R * 0.92f, 3.22f }, { R * 0.62f, 3.48f }, { 0.22f, 3.66f }, { 0.10f, 3.74f }, { 0.05f, 3.90f }, { 0.0f, 3.96f } }, 32, true);
    g.SetColor(Color{ 176, 170, 158, 255 });
    Lathe(g, kId, { { R, 0.36f }, { R, 2.78f } }, 32);
    // Posters pasted around: bold shapes, one theme each
    const Color bg[6] = { Color{ 214, 64, 44, 255 }, Color{ 24, 60, 98, 255 }, Color{ 236, 206, 130, 255 }, Color{ 22, 24, 30, 255 }, Color{ 60, 132, 120, 255 }, Color{ 236, 230, 218, 255 } };
    const Color fg[6] = { Color{ 246, 230, 196, 255 }, Color{ 246, 178, 60, 255 }, Color{ 160, 40, 40, 255 }, Color{ 240, 70, 130, 255 }, Color{ 246, 240, 222, 255 }, Color{ 30, 30, 34, 255 } };
    auto patch = [&](float a0, float a1, float y0, float y1, float out, Color c) {
        g.SetColor(c);
        const int n = std::max(2, static_cast<int>((a1 - a0) / 0.10f));
        for (int k = 0; k < n; ++k) {
            const float a = a0 + (a1 - a0) * static_cast<float>(k) / static_cast<float>(n), b = a0 + (a1 - a0) * static_cast<float>(k + 1) / static_cast<float>(n), r = R + out;
            g.AddQuadOut({ std::cos(a) * r, y0, std::sin(a) * r }, { std::cos(b) * r, y0, std::sin(b) * r }, { std::cos(b) * r, y1, std::sin(b) * r }, { std::cos(a) * r, y1, std::sin(a) * r }, { 0, 0.5f * (y0 + y1), 0 });
        }
    };
    Rnd r{ 0x90571E5u };
    int  id = 0;
    for (int row = 0; row < 2; ++row) for (int k = 0; k < 5; ++k, ++id) {
        const float w = 2.0f * PI / 5.0f, a0 = w * static_cast<float>(k) + 0.05f + 0.4f * static_cast<float>(row), a1 = a0 + w - 0.10f, y0 = 0.46f + 1.16f * static_cast<float>(row) + r(-0.02f, 0.02f), y1 = y0 + 1.06f;
        const int t = (id * 5 + row) % 6;
        const float am = 0.5f * (a0 + a1), h = y1 - y0;
        patch(a0, a1, y0, y1, 0.012f, bg[t]);
        if (id % 3 == 0) { patch(a0 + 0.12f, a1 - 0.12f, y0 + h * 0.62f, y0 + h * 0.86f, 0.018f, fg[t]); for (int l = 0; l < 3; ++l) patch(a0 + 0.18f, a1 - 0.18f - 0.12f * static_cast<float>(l), y0 + h * (0.12f + 0.12f * static_cast<float>(l)), y0 + h * (0.17f + 0.12f * static_cast<float>(l)), 0.018f, fg[t]); }
        else if (id % 3 == 1) { for (int l = 0; l < 9; ++l) { const float q = -0.9f + 0.225f * static_cast<float>(l), hw = 0.38f * std::sqrt(std::max(0.0f, 1.0f - q * q)); patch(am - hw, am + hw, y0 + h * (0.60f + 0.26f * q), y0 + h * (0.60f + 0.26f * (q + 0.225f)), 0.018f, fg[t]); } patch(a0 + 0.10f, a1 - 0.10f, y0 + h * 0.10f, y0 + h * 0.22f, 0.018f, fg[t]); }
        else { for (int l = 0; l < 5; ++l) patch(a0 + 0.06f + 0.20f * static_cast<float>(l), a0 + 0.16f + 0.20f * static_cast<float>(l), y0 + h * 0.30f, y0 + h * (0.45f + 0.10f * static_cast<float>((l * 3) % 5)), 0.018f, fg[t]); patch(a0 + 0.10f, a1 - 0.10f, y0 + h * 0.08f, y0 + h * 0.20f, 0.018f, fg[t]); }
    }
}

void BuildHydrantMesh(ArenaMeshBuilder& g) {
    g.SetColor(Color{ 186, 34, 26, 255 });
    Lathe(g, kId, { { 0.17f, 0.0f }, { 0.17f, 0.05f }, { 0.11f, 0.07f }, { 0.105f, 0.52f }, { 0.14f, 0.54f }, { 0.14f, 0.58f }, { 0.12f, 0.64f }, { 0.07f, 0.71f }, { 0.035f, 0.74f }, { 0.035f, 0.80f }, { 0.0f, 0.80f } }, 20);
    for (float a : { 0.0f, PI * 0.5f, PI * 1.5f }) {
        g.SetColor(Color{ 186, 34, 26, 255 });
        const Matrix m = Mul(MatrixRotateX(PI * 0.5f), Mul(At(0, 0.40f, 0.09f), MatrixRotateY(a)));
        Lathe(g, m, { { 0.06f, 0.0f }, { 0.06f, 0.07f } }, 14);
        g.SetColor(Color{ 170, 172, 174, 255 });
        Lathe(g, m, { { 0.075f, 0.07f }, { 0.075f, 0.12f }, { 0.03f, 0.13f }, { 0.03f, 0.16f }, { 0.0f, 0.16f } }, 8);
    }
}

// ---------------------------------------------------------------------------- Pieces of car
void BuildCarBitMesh(int kind, ArenaMeshBuilder& g) {
    Rnd r{ 0xB175u + static_cast<uint32_t>(kind) * 7919u };
    const Color white{ 255, 255, 255, 255 }, bare{ 96, 98, 104, 255 }; // White takes the paint of the car
    // Bent sheet with a thickness: painted outside, bare metal inside
    auto sheet = [&](float w, float l, int nx, int nz, float curve, float crumple, float tear) {
        std::vector<Vector3> p(static_cast<size_t>((nx + 1) * (nz + 1)));
        for (int j = 0; j <= nz; ++j) for (int i = 0; i <= nx; ++i) {
            float u = 2.0f * static_cast<float>(i) / static_cast<float>(nx) - 1.0f, v = 2.0f * static_cast<float>(j) / static_cast<float>(nz) - 1.0f;
            const bool edge = i == 0 || j == 0 || i == nx || j == nz;
            const float jx = edge ? r(-tear, tear) : 0.0f, jz = edge ? r(-tear, tear) : 0.0f;
            p[static_cast<size_t>(j * (nx + 1) + i)] = { u * w * 0.5f + jx, curve * (1.0f - u * u) + crumple * std::sin(u * 3.1f + v * 2.3f) + r(-crumple, crumple) * 0.35f, v * l * 0.5f + jz };
        }
        for (int side = 0; side < 2; ++side) {
            const float off = side ? -0.012f : 0.012f;
            for (int j = 0; j < nz; ++j) for (int i = 0; i < nx; ++i) {
                auto q = [&](int a, int b) { Vector3 t = p[static_cast<size_t>(b * (nx + 1) + a)]; t.y += off; return t; };
                g.SetColor(side ? bare : (r(0.0f, 1.0f) < 0.12f ? Color{ 120, 112, 104, 255 } : white));
                if (side) g.AddQuad(q(i, j), q(i + 1, j), q(i + 1, j + 1), q(i, j + 1));
                else      g.AddQuad(q(i, j + 1), q(i + 1, j + 1), q(i + 1, j), q(i, j));
            }
        }
    };
    switch (kind) {
        case 0: sheet(1.45f, 1.25f, 8, 7, 0.09f, 0.05f, 0.03f); break;
        case 1: { // Door with its window frame
            sheet(0.78f, 1.10f, 6, 7, 0.06f, 0.03f, 0.015f);
            g.SetColor(Color{ 30, 30, 34, 255 });
            Rod(g, kId, { 0.39f, 0.0f, -0.50f }, { 0.80f, -0.04f, -0.22f }, 0.022f, 6); Rod(g, kId, { 0.80f, -0.04f, -0.22f }, { 0.80f, -0.05f, 0.42f }, 0.022f, 6); Rod(g, kId, { 0.80f, -0.05f, 0.42f }, { 0.39f, 0.0f, 0.52f }, 0.022f, 6);
            Box(g, At(0.20f, 0.08f, 0.32f), { 0.05f, 0.03f, 0.16f }, 0.01f);
            break; }
        case 2: sheet(1.30f, 0.80f, 7, 5, 0.06f, 0.04f, 0.02f); break;
        case 3: { // Bumper, bent
            g.SetColor(white);
            Vector3 prev{ -0.85f, 0.0f, 0.16f };
            for (int k = 1; k <= 10; ++k) { const float u = -1.0f + 0.2f * static_cast<float>(k); const Vector3 q{ u * 0.85f, 0.05f * std::sin(u * 4.0f), 0.16f * u * u - 0.05f * std::sin(u * 2.0f) }; const Vector3 md = Vector3Lerp(prev, q, 0.5f); Box(g, Mul(MatrixRotateY(-std::atan2(q.z - prev.z, q.x - prev.x)), At(md.x, md.y, md.z)), { 0.20f, 0.22f, 0.09f }, 0.03f); prev = q; }
            break; }
        case 4: { // Engine block, still smoking
            g.SetColor(Color{ 72, 74, 80, 255 });
            Box(g, At(0, 0, 0), { 0.46f, 0.40f, 0.62f }, 0.04f);
            for (float s : { -1.0f, 1.0f }) {
                const Matrix m = Mul(MatrixRotateZ(-s * 0.7f), At(s * 0.24f, 0.24f, 0));
                g.SetColor(Color{ 90, 92, 98, 255 });   Box(g, m, { 0.22f, 0.26f, 0.58f }, 0.03f);
                g.SetColor(Color{ 164, 34, 28, 255 });  Box(g, Mul(At(0, 0.16f, 0), m), { 0.20f, 0.08f, 0.60f }, 0.03f);
                g.SetColor(Color{ 120, 84, 60, 255 });
                for (int k = 0; k < 4; ++k) Rod(g, m, { s * 0.10f, 0.02f, -0.22f + 0.145f * static_cast<float>(k) }, { s * 0.26f, -0.16f, -0.20f + 0.10f * static_cast<float>(k) }, 0.032f, 8);
            }
            g.SetColor(Color{ 150, 152, 156, 255 });
            Lathe(g, At(0, 0.30f, 0.0f), { { 0.16f, 0.0f }, { 0.20f, 0.02f }, { 0.20f, 0.10f }, { 0.0f, 0.12f } }, 18);
            Lathe(g, Mul(MatrixRotateX(PI * 0.5f), At(0, -0.02f, 0.31f)), { { 0.14f, 0.0f }, { 0.14f, 0.05f }, { 0.05f, 0.05f }, { 0.05f, 0.08f }, { 0.0f, 0.08f } }, 18);
            break; }
        case 5: sheet(0.60f, 0.42f, 4, 3, 0.05f, 0.09f, 0.10f); break;
        case 6: sheet(0.34f, 0.62f, 3, 4, 0.08f, 0.07f, 0.09f); break;
        default: sheet(0.36f, 0.30f, 3, 3, 0.10f, 0.05f, 0.07f); break;
    }
}

// ---------------------------------------------------------------------------- Pieces of building
// Heap: unit half width and height, uneven
static constexpr int kHeapAround = 26, kHeapRings = 9;
static float HeapHeight(float u, float v) {
    const float d = std::pow(std::pow(std::fabs(u), 2.6f) + std::pow(std::fabs(v), 2.6f), 1.0f / 2.6f);
    const float n = std::sin(u * 7.1f + 1.3f) * std::sin(v * 6.3f + 0.4f) * 0.16f + std::sin(u * 15.0f + v * 9.0f) * 0.07f + std::sin(v * 21.0f - u * 13.0f) * 0.05f;
    return std::max(-0.05f, (1.0f - std::pow(d / 1.12f, 1.5f)) * (0.72f + n * 1.6f));
}
static Vector2 HeapPoint(int around, int ring) {
    const float an = 2.0f * PI * static_cast<float>(around % kHeapAround) / static_cast<float>(kHeapAround), c = std::cos(an), s = std::sin(an);
    const float d = 1.12f * static_cast<float>(ring) / static_cast<float>(kHeapRings) / std::pow(std::pow(std::fabs(c), 5.0f) + std::pow(std::fabs(s), 5.0f), 0.2f);
    return { c * d, s * d };
}

// Heap of one building: every point is laid on the ground below it, the rim goes down into the ground
void BuildRuinHeapMesh(float halfW, float halfD, float height, const std::function<float(float, float)>& groundAt, ArenaMeshBuilder& g) {
    Rnd r{ 0x5EB1Eu + 5u * 104729u };
    auto P = [&](int a, int b) {
        const Vector2 p = HeapPoint(a, std::min(b, kHeapRings));
        const float x = p.x * halfW, z = p.y * halfD, up = b > kHeapRings ? -kDM.rubbleSkirt : (b == kHeapRings ? -0.06f : HeapHeight(p.x, p.y)) * height;
        return Vector3{ x, groundAt(x, z) + up, z };
    };
    for (int j = 0; j <= kHeapRings; ++j) for (int k = 0; k < kHeapAround; ++k) {
        g.SetColor(Tone(Color{ 132, 124, 114, 255 }, 0.8f + 0.3f * r(0.0f, 1.0f)));
        const Vector3 a = P(k, j);
        g.AddQuadOut(a, P(k + 1, j), P(k + 1, j + 1), P(k, j + 1), { 0, a.y - 60.0f, 0 });
    }
}

void BuildRuinMesh(int kind, ArenaMeshBuilder& g) {
    Rnd r{ 0x5EB1Eu + static_cast<uint32_t>(kind) * 104729u };
    const Color concrete{ 150, 146, 138, 255 }, broken{ 122, 116, 108, 255 }, steel{ 98, 62, 42, 255 };
    // Slab with a torn outline and bent reinforcement
    auto slab = [&](float hw, float hd, float th) {
        const int n = 18;
        std::vector<Vector2> o;
        for (int k = 0; k < n; ++k) {
            const float a = 2.0f * PI * static_cast<float>(k) / static_cast<float>(n), c = std::cos(a), s = std::sin(a), q = 1.0f / std::max(std::fabs(c), std::fabs(s)), t = r(0.72f, 1.0f);
            o.push_back({ c * q * hw * t, s * q * hd * t });
        }
        for (int k = 0; k < n; ++k) {
            const Vector2 a = o[static_cast<size_t>(k)], b = o[static_cast<size_t>((k + 1) % n)];
            g.SetColor(Tone(concrete, r(0.92f, 1.05f)));
            g.AddQuadOut({ 0, th, 0 }, { a.x, th, a.y }, { b.x, th, b.y }, { 0, th, 0 }, { 0, 0, 0 });
            g.AddQuadOut({ 0, -th, 0 }, { a.x * 0.94f, -th, a.y * 0.94f }, { b.x * 0.94f, -th, b.y * 0.94f }, { 0, -th, 0 }, { 0, 0, 0 });
            g.AddTri({ 0, th, 0 }, { b.x, th, b.y }, { a.x, th, a.y });
            g.AddTri({ 0, -th, 0 }, { a.x * 0.94f, -th, a.y * 0.94f }, { b.x * 0.94f, -th, b.y * 0.94f });
            g.SetColor(Tone(broken, r(0.8f, 1.1f)));
            const Vector3 m0{ a.x * r(1.0f, 1.07f), r(-0.4f, 0.4f) * th, a.y * r(1.0f, 1.07f) };
            g.AddQuadOut({ a.x, th, a.y }, { b.x, th, b.y }, { b.x * 0.94f, -th, b.y * 0.94f }, { a.x * 0.94f, -th, a.y * 0.94f }, { 0, 0, 0 });
            (void)m0;
            if (k % 2 == 0) { // Bars
                g.SetColor(steel);
                const float l = r(0.35f, 1.0f), ln = std::max(0.01f, std::hypot(a.x, a.y));
                const Vector3 p0{ a.x * 0.9f, r(-0.5f, 0.5f) * th, a.y * 0.9f }, p1{ p0.x + a.x / ln * l, p0.y + r(-0.2f, 0.35f), p0.z + a.y / ln * l }, p2{ p1.x + a.x / ln * l * 0.4f + r(-0.2f, 0.2f), p1.y + r(-0.5f, 0.2f), p1.z + a.y / ln * l * 0.4f + r(-0.2f, 0.2f) };
                Rod(g, kId, p0, p1, 0.022f, 5); Rod(g, kId, p1, p2, 0.022f, 5);
            }
        }
    };
    switch (kind) {
        case 0: slab(1.9f, 1.3f, 0.14f); break;
        case 1: slab(1.2f, 1.0f, 0.16f); break;
        case 2: slab(2.6f, 1.0f, 0.12f); break;
        case 3: // Column snapped at both ends
            g.SetColor(concrete);
            Box(g, Mul(MatrixRotateZ(0.02f), kId), { 0.62f, 0.62f, 3.4f }, 0.06f);
            for (float s : { -1.0f, 1.0f }) {
                g.SetColor(broken);
                for (int k = 0; k < 5; ++k) Box(g, Mul(Mul(MatrixRotateXYZ({ r(-1, 1), r(-1, 1), r(-1, 1) }), kId), At(r(-0.18f, 0.18f), r(-0.18f, 0.18f), s * 1.72f)), { r(0.2f, 0.4f), r(0.2f, 0.4f), r(0.2f, 0.4f) }, 0.05f);
                g.SetColor(steel);
                for (float x : { -0.2f, 0.2f }) for (float y : { -0.2f, 0.2f }) { const Vector3 a{ x, y, s * 1.65f }, b{ x + r(-0.1f, 0.1f), y + r(-0.1f, 0.2f), s * 2.2f }, c{ b.x + r(-0.3f, 0.3f), b.y + r(-0.4f, 0.2f), s * 2.55f }; Rod(g, kId, a, b, 0.024f, 5); Rod(g, kId, b, c, 0.024f, 5); }
            }
            break;
        case 4: // Flight of stairs
            for (int k = 0; k < 8; ++k) { g.SetColor(Tone(concrete, 0.94f + 0.02f * static_cast<float>(k % 4))); Box(g, At(0, -0.55f + 0.17f * static_cast<float>(k), -1.0f + 0.28f * static_cast<float>(k)), { 1.5f, 0.17f, 0.32f }, 0.01f); }
            g.SetColor(broken);
            Box(g, Mul(MatrixRotateX(-0.545f), At(0, -0.12f, 0.0f)), { 1.4f, 0.16f, 2.5f }, 0.03f);
            break;
        default: break; // The heap itself: BuildRuinHeapMesh
    }
}

void BuildBrokenFloorMesh(ArenaMeshBuilder& g) {
    Rnd r{ 0xF100Fu };
    const int n = 56;
    std::vector<Vector2> o;
    for (int k = 0; k < n; ++k) { const float a = 2.0f * PI * static_cast<float>(k) / static_cast<float>(n), c = std::cos(a), s = std::sin(a), q = 1.0f / std::pow(std::pow(std::fabs(c), 6.0f) + std::pow(std::fabs(s), 6.0f), 1.0f / 6.0f), t = r(0.80f, 0.93f); o.push_back({ c * q * t, s * q * t }); }
    for (int k = 0; k < n; ++k) {
        const Vector2 a = o[static_cast<size_t>(k)], b = o[static_cast<size_t>((k + 1) % n)];
        g.SetColor(Tone(Color{ 136, 130, 122, 255 }, r(0.8f, 1.05f)));
        g.AddTri({ 0, 0.16f, 0 }, { b.x, 0.16f, b.y }, { a.x, 0.16f, a.y });
        g.AddTri({ 0, -0.16f, 0 }, { a.x, -0.16f, a.y }, { b.x, -0.16f, b.y });
        g.SetColor(Tone(Color{ 104, 98, 90, 255 }, r(0.8f, 1.1f)));
        g.AddQuadOut({ a.x, 0.16f, a.y }, { b.x, 0.16f, b.y }, { b.x, -0.16f, b.y }, { a.x, -0.16f, a.y }, { 0, 0, 0 });
        g.SetColor(Color{ 98, 62, 42, 255 }); // Bars sticking out
        const float l = r(0.03f, 0.10f);
        const Vector3 p{ a.x * 0.97f, r(-0.08f, 0.08f), a.y * 0.97f }, q{ a.x * (1.0f + l), r(-0.5f, 0.6f), a.y * (1.0f + l) };
        g.AddPole(p, q, 0.004f, 0.004f, 4);
    }
    for (int k = 0; k < 7; ++k) { // Partitions and columns still standing on the floor
        const float x = r(-0.75f, 0.75f), z = r(-0.75f, 0.75f);
        g.SetColor(k & 1 ? Color{ 156, 146, 128, 255 } : Color{ 126, 122, 116, 255 });
        g.AddBox({ x, 0.9f, z }, k & 1 ? 0.34f : 0.05f, r(1.0f, 1.9f), k & 1 ? 0.018f : 0.05f);
    }
}

namespace {
struct Ring { float y, rx, rz, cx = 0.0f, cz = 0.0f, sq = 1.0f; }; // Section of a limb: sq below 1 = squarer
// Skin stretched over sections, smooth everywhere; fold = depth of the creases of the cloth
void Loft(ArenaMeshBuilder& g, const std::vector<Ring>& rs, int segs, float fold = 0.0f, float seed = 0.0f) {
    const int n = static_cast<int>(rs.size());
    auto sp = [](float v, float e) { return std::copysign(std::pow(std::fabs(v), e), v); };
    auto pt = [&](int i, int k) {
        const Ring& r = rs[static_cast<size_t>(std::clamp(i, 0, n - 1))];
        const float a = 2.0f * PI * static_cast<float>(k) / static_cast<float>(segs);
        const float f = 1.0f + fold * (std::sin(a * 3.0f + r.y * 31.0f + seed) * 0.6f + std::sin(a * 5.0f - r.y * 47.0f + seed * 2.0f) * 0.4f);
        return Vector3{ r.cx + r.rx * f * sp(std::sin(a), r.sq), r.y, r.cz + r.rz * f * sp(std::cos(a), r.sq) };
    };
    auto nm = [&](int i, int k) {
        const Vector3 du = Vector3Subtract(pt(i, k + 1), pt(i, k - 1)), dv = Vector3Subtract(pt(std::min(i + 1, n - 1), k), pt(std::max(i - 1, 0), k));
        Vector3 q = Vector3CrossProduct(dv, du);
        const Ring& r = rs[static_cast<size_t>(i)];
        const Vector3 o = Vector3Subtract(pt(i, k), Vector3{ r.cx, r.y, r.cz });
        if (Vector3LengthSqr(q) < 1e-14f) q = Vector3{ o.x, (i == 0) == (rs[0].y < rs[static_cast<size_t>(n - 1)].y) ? -0.05f : 0.05f, o.z };
        q = Vector3Normalize(q);
        return Vector3DotProduct(q, o) < 0.0f ? Vector3Negate(q) : q;
    };
    const bool up = rs.back().y > rs.front().y;
    for (int i = 0; i + 1 < n; ++i) for (int k = 0; k < segs; ++k) {
        const int a = up ? k : k + 1, b = up ? k + 1 : k;
        const Vector3 p[4] = { pt(i, a), pt(i, b), pt(i + 1, b), pt(i + 1, a) }, q[4] = { nm(i, a), nm(i, b), nm(i + 1, b), nm(i + 1, a) };
        const Vector2 t[4] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
        g.AddSmoothQuad(p, t, q);
    }
}
} // namespace

void BuildPersonMesh(int part, ArenaMeshBuilder& g) {
    const Color w{ 255, 255, 255, 255 }, dim{ 205, 205, 205, 255 }, dark{ 60, 60, 64, 255 };
    g.SetColor(w);
    switch (part) {
        case kPersonTorso: // Waist at 0, neck at 0.52
            Loft(g, { { -0.05f, 0.150f, 0.105f, 0, 0, 0.85f }, { -0.03f, 0.168f, 0.118f, 0, 0, 0.85f }, { 0.06f, 0.160f, 0.112f, 0, 0, 0.85f }, { 0.16f, 0.165f, 0.115f, 0, 0.005f, 0.85f },
                      { 0.27f, 0.182f, 0.125f, 0, 0.010f, 0.82f }, { 0.36f, 0.196f, 0.122f, 0, 0.004f, 0.80f }, { 0.43f, 0.192f, 0.104f, 0, -0.006f, 0.82f }, { 0.475f, 0.150f, 0.082f, 0, -0.012f, 0.9f },
                      { 0.505f, 0.085f, 0.066f, 0, -0.010f }, { 0.53f, 0.064f, 0.060f, 0, -0.004f }, { 0.532f, 0.045f, 0.045f } }, 20, 0.022f);
            g.SetColor(dim); // Zip, pockets
            g.AddBox({ 0.0f, 0.22f, 0.127f }, 0.012f, 0.44f, 0.012f);
            for (float s : { -1.0f, 1.0f }) g.AddBox({ s * 0.10f, 0.06f, 0.105f }, 0.075f, 0.012f, 0.012f);
            break;
        case kPersonPelvis: Loft(g, { { -0.14f, 0.120f, 0.085f }, { -0.11f, 0.155f, 0.110f, 0, -0.008f }, { -0.03f, 0.168f, 0.122f, 0, -0.012f }, { 0.05f, 0.155f, 0.108f }, { 0.08f, 0.140f, 0.098f } }, 18, 0.015f); break;
        case kPersonThigh: Loft(g, { { 0.05f, 0.060f, 0.070f }, { 0.01f, 0.086f, 0.096f }, { -0.12f, 0.082f, 0.092f }, { -0.28f, 0.066f, 0.074f, 0, 0.004f }, { -0.40f, 0.058f, 0.064f, 0, 0.006f }, { -0.46f, 0.052f, 0.055f, 0, 0.004f }, { -0.48f, 0.02f, 0.02f } }, 14, 0.030f, 1.3f); break;
        case kPersonShin: Loft(g, { { 0.03f, 0.030f, 0.032f }, { 0.00f, 0.054f, 0.058f }, { -0.12f, 0.056f, 0.066f, 0, -0.012f }, { -0.26f, 0.050f, 0.056f, 0, -0.008f }, { -0.36f, 0.050f, 0.056f }, { -0.405f, 0.056f, 0.064f, 0, 0.004f }, { -0.41f, 0.03f, 0.03f } }, 14, 0.040f, 2.1f); break;
        case kPersonShoe:
            g.SetColor(w);
            Loft(g, { { -0.360f, 0.036f, 0.044f, 0, -0.004f }, { -0.395f, 0.040f, 0.060f, 0, 0.010f }, { -0.420f, 0.045f, 0.105f, 0, 0.046f, 0.8f }, { -0.440f, 0.047f, 0.130f, 0, 0.062f, 0.75f } }, 16);
            g.SetColor(Color{ 235, 235, 235, 255 });
            Loft(g, { { -0.438f, 0.049f, 0.134f, 0, 0.062f, 0.75f }, { -0.462f, 0.049f, 0.133f, 0, 0.062f, 0.75f }, { -0.464f, 0.02f, 0.05f, 0, 0.062f } }, 16);
            break;
        case kPersonUpperArm: Loft(g, { { 0.055f, 0.010f, 0.012f, -0.004f }, { 0.048f, 0.030f, 0.036f, -0.002f }, { 0.025f, 0.049f, 0.055f }, { -0.02f, 0.056f, 0.061f }, { -0.12f, 0.050f, 0.054f }, { -0.24f, 0.044f, 0.047f }, { -0.30f, 0.040f, 0.043f }, { -0.32f, 0.015f, 0.015f } }, 12, 0.045f, 0.7f); break;
        case kPersonForearm: Loft(g, { { 0.02f, 0.02f, 0.02f }, { 0.00f, 0.042f, 0.044f }, { -0.08f, 0.043f, 0.045f }, { -0.19f, 0.036f, 0.038f }, { -0.225f, 0.037f, 0.039f }, { -0.23f, 0.02f, 0.02f } }, 12, 0.045f, 3.7f); break;
        case kPersonHand:
            Loft(g, { { -0.215f, 0.020f, 0.024f }, { -0.245f, 0.017f, 0.036f }, { -0.290f, 0.017f, 0.040f, 0, 0.002f }, { -0.330f, 0.015f, 0.036f, 0, 0.006f }, { -0.380f, 0.011f, 0.026f, 0, 0.012f }, { -0.390f, 0.004f, 0.010f, 0, 0.014f } }, 10);
            Loft(g, { { -0.250f, 0.010f, 0.012f, 0, 0.034f }, { -0.290f, 0.010f, 0.011f, 0, 0.050f }, { -0.325f, 0.008f, 0.009f, 0, 0.054f }, { -0.330f, 0.002f, 0.002f, 0, 0.054f } }, 8);
            break;
        case kPersonHead: { // Neck at 0
            Loft(g, { { -0.03f, 0.055f, 0.055f, 0, -0.012f }, { 0.05f, 0.051f, 0.054f, 0, -0.004f }, { 0.075f, 0.052f, 0.066f, 0, 0.012f }, { 0.092f, 0.056f, 0.082f, 0, 0.020f }, { 0.125f, 0.066f, 0.092f, 0, 0.014f },
                      { 0.170f, 0.074f, 0.096f, 0, 0.004f }, { 0.215f, 0.077f, 0.098f, 0, -0.002f }, { 0.260f, 0.072f, 0.090f, 0, -0.008f }, { 0.295f, 0.050f, 0.064f, 0, -0.012f }, { 0.312f, 0.015f, 0.02f, 0, -0.014f } }, 20);
            Loft(g, { { 0.142f, 0.014f, 0.010f, 0, 0.104f }, { 0.150f, 0.017f, 0.020f, 0, 0.104f }, { 0.170f, 0.011f, 0.015f, 0, 0.102f }, { 0.200f, 0.007f, 0.008f, 0, 0.096f }, { 0.204f, 0.002f, 0.002f, 0, 0.094f } }, 10); // Nose
            for (float s : { -1.0f, 1.0f }) Loft(g, { { 0.150f, 0.006f, 0.010f, s * 0.074f, 0.0f }, { 0.175f, 0.010f, 0.020f, s * 0.080f, -0.004f }, { 0.200f, 0.011f, 0.020f, s * 0.081f, -0.008f }, { 0.212f, 0.003f, 0.006f, s * 0.079f, -0.008f } }, 8);
            for (float s : { -1.0f, 1.0f }) { // Eyes and brows
                g.SetColor(Color{ 250, 250, 250, 255 }); g.AddBox({ s * 0.029f, 0.190f, 0.0925f }, 0.024f, 0.010f, 0.006f);
                g.SetColor(Color{ 40, 30, 26, 255 });    g.AddBox({ s * 0.029f, 0.190f, 0.0945f }, 0.010f, 0.011f, 0.006f);
                g.SetColor(Color{ 90, 66, 54, 255 });    g.AddBox({ s * 0.030f, 0.206f, 0.0920f }, 0.030f, 0.006f, 0.008f);
            }
            g.SetColor(Color{ 214, 140, 130, 255 }); g.AddBox({ 0.0f, 0.117f, 0.103f }, 0.040f, 0.010f, 0.008f);
            break;
        }
        case kPersonHairShort: Loft(g, { { 0.140f, 0.070f, 0.066f, 0, -0.040f }, { 0.190f, 0.083f, 0.080f, 0, -0.032f }, { 0.232f, 0.086f, 0.100f, 0, -0.012f }, { 0.275f, 0.080f, 0.098f, 0, -0.008f }, { 0.310f, 0.055f, 0.070f, 0, -0.012f }, { 0.328f, 0.012f, 0.015f, 0, -0.014f } }, 18, 0.05f); break;
        case kPersonHairLong: Loft(g, { { -0.060f, 0.060f, 0.022f, 0, -0.085f }, { 0.030f, 0.080f, 0.040f, 0, -0.070f }, { 0.120f, 0.088f, 0.062f, 0, -0.050f }, { 0.200f, 0.090f, 0.084f, 0, -0.028f }, { 0.236f, 0.090f, 0.103f, 0, -0.010f }, { 0.280f, 0.082f, 0.099f, 0, -0.008f }, { 0.315f, 0.055f, 0.070f, 0, -0.012f }, { 0.333f, 0.012f, 0.015f, 0, -0.014f } }, 18, 0.06f); break;
        case kPersonCap:
            Loft(g, { { 0.222f, 0.086f, 0.105f, 0, -0.006f }, { 0.262f, 0.085f, 0.103f, 0, -0.008f }, { 0.305f, 0.065f, 0.080f, 0, -0.010f }, { 0.330f, 0.012f, 0.015f, 0, -0.012f } }, 18);
            g.SetColor(dim); Loft(g, { { 0.222f, 0.066f, 0.070f, 0, 0.120f }, { 0.230f, 0.064f, 0.068f, 0, 0.118f }, { 0.231f, 0.01f, 0.01f, 0, 0.11f } }, 14);
            break;
        case kPersonCoat: // Skirt of a coat, hanging under the waist
            Loft(g, { { 0.02f, 0.166f, 0.120f }, { -0.12f, 0.186f, 0.136f }, { -0.30f, 0.200f, 0.150f }, { -0.46f, 0.212f, 0.164f }, { -0.47f, 0.200f, 0.150f }, { -0.30f, 0.186f, 0.136f } }, 22, 0.035f, 1.0f);
            g.SetColor(dark); Loft(g, { { 0.035f, 0.167f, 0.121f }, { 0.000f, 0.172f, 0.126f } }, 22);
            break;
        case kPersonSkirt: Loft(g, { { 0.05f, 0.150f, 0.108f }, { -0.10f, 0.186f, 0.142f }, { -0.26f, 0.215f, 0.172f }, { -0.38f, 0.238f, 0.198f }, { -0.385f, 0.225f, 0.185f }, { -0.20f, 0.19f, 0.15f } }, 26, 0.055f, 2.0f); break;
        case kPersonBag:
            Loft(g, { { 0.05f, 0.050f, 0.030f, 0, -0.165f, 0.6f }, { 0.07f, 0.125f, 0.062f, 0, -0.170f, 0.6f }, { 0.25f, 0.130f, 0.070f, 0, -0.170f, 0.6f }, { 0.40f, 0.110f, 0.052f, 0, -0.158f, 0.6f }, { 0.43f, 0.045f, 0.020f, 0, -0.150f, 0.6f } }, 18, 0.02f);
            g.SetColor(dim); for (float s : { -1.0f, 1.0f }) { g.AddBox({ s * 0.115f, 0.30f, 0.112f }, 0.030f, 0.26f, 0.018f); g.AddBox({ s * 0.115f, 0.452f, -0.01f }, 0.030f, 0.018f, 0.22f); }
            break;
        case kPersonUmbrella:
            for (int k = 0; k < 16; ++k) { // Eight ribs, cloth sagging between them, seen from both sides
                auto at = [&](int i, int j) { const float a = 2.0f * PI * static_cast<float>(i) / 16.0f, t = static_cast<float>(j) / 5.0f, r = 0.56f * t * ((i & 1) ? 1.0f - 0.05f * t : 1.0f);
                    return Vector3{ std::sin(a) * r, 0.24f * (1.0f - t * t) - ((i & 1) ? 0.0f : 0.02f * t * t), std::cos(a) * r }; };
                for (int j = 0; j < 5; ++j) {
                    g.SetColor((k / 2) % 2 ? dim : w);
                    const Vector3 a = at(k, j), b = at(k + 1, j), c = at(k + 1, j + 1), d = at(k, j + 1);
                    g.AddTri(d, c, a); if (j) g.AddTri(c, b, a);
                    g.SetColor(Color{ 150, 150, 150, 255 });
                    g.AddTri(a, c, d); if (j) g.AddTri(a, b, c);
                }
            }
            g.SetColor(dark); g.AddPole({ 0, 0.28f, 0 }, { 0, -0.62f, 0 }, 0.010f, 0.010f, 8);
            break;
        default: break;
    }
}

void BuildStreetCableMesh(float len, bool lanterns, bool lights, ArenaMeshBuilder& g) {
    const float sag = 0.05f * len;
    auto at = [&](float t) { return Vector3{ (t - 0.5f) * len, -sag * 4.0f * t * (1.0f - t), 0.0f }; };
    const int n = static_cast<int>(len / 1.6f);
    if (!lights) {
        g.SetColor(Color{ 26, 26, 30, 255 });
        for (int k = 0; k < 16; ++k) g.AddPole(at(k / 16.0f), at((k + 1) / 16.0f), 0.022f, 0.022f, 6, false);
        for (float s : { 0.0f, 1.0f }) { const Vector3 p = at(s); g.AddBox(p, 0.12f, 0.22f, 0.16f); }
    }
    for (int k = 1; k < n; ++k) {
        const Vector3 p = at(static_cast<float>(k) / static_cast<float>(n));
        if (lanterns) {
            if (!lights) {
                g.SetColor(Color{ 176, 132, 52, 255 });
                for (float y : { -0.13f, -0.51f }) Lathe(g, At(p.x, p.y + y, 0), { { 0.0f, -0.02f }, { 0.10f, -0.02f }, { 0.10f, 0.02f }, { 0.0f, 0.02f } }, 12);
                g.AddPole({ p.x, p.y, 0 }, { p.x, p.y - 0.12f, 0 }, 0.008f, 0.008f, 5, false); g.AddPole({ p.x, p.y - 0.53f, 0 }, { p.x, p.y - 0.74f, 0 }, 0.016f, 0.004f, 6);
            } else { // Paper stretched over hoops
                std::vector<Vector2> pr;
                for (int j = 0; j <= 14; ++j) { const float a = PI * (0.12f + 0.76f * static_cast<float>(j) / 14.0f); pr.push_back({ 0.235f * std::sin(a) * ((j & 1) ? 0.965f : 1.0f), -0.32f - 0.20f * std::cos(a) }); }
                g.SetColor(k % 4 == 2 ? Color{ 255, 176, 70, 255 } : Color{ 238, 46, 30, 255 });
                Lathe(g, At(p.x, p.y, 0), pr, 16, true);
            }
        } else if (lights) {
            g.SetColor(Color{ 255, 206, 132, 255 });
            Lathe(g, At(p.x, p.y, 0), { { 0.012f, -0.17f }, { 0.048f, -0.145f }, { 0.052f, -0.12f }, { 0.024f, -0.07f } }, 8, true);
        } else { g.SetColor(Color{ 30, 30, 34, 255 }); g.AddPole({ p.x, p.y, 0 }, { p.x, p.y - 0.08f, 0 }, 0.022f, 0.026f, 6); }
    }
}

} // namespace game
