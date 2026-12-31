#include "loading.h"
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include "city_arena.h"
#include "city_buildings.h"
#include "city_mesh.h"
#include "city_plan.h"
#include "raymath.h"

// Meshes of the city: drawn on the flat plan, then bent and raised with the same transformation as the physics
namespace game {

namespace {

// Ground materials, read by the shader in the texture coordinates
constexpr float kMatAsphalt = 0.0f, kMatPaving = 1.0f, kMatSand = 2.0f, kMatGrass = 3.0f, kMatConcrete = 4.0f, kMatFar = 5.0f; // kMatFar: distant buildings, windows made by the shader

struct Palette {
    Color asphalt, pavingA, pavingB, plaza, grass, concrete, rail, deck;
    Color line, center;
};

Palette PaletteOf(DmCity c) {
    if (c == DmCity::Miami) return { { 66, 68, 74, 255 }, { 150, 140, 128, 255 }, { 158, 146, 130, 255 }, { 168, 142, 130, 255 }, { 62, 104, 48, 255 },
                                     { 168, 166, 158, 255 }, { 186, 184, 176, 255 }, { 84, 86, 92, 255 }, { 196, 196, 190, 255 }, { 206, 160, 40, 255 } };
    if (c == DmCity::HongKong) return { { 30, 33, 40, 255 }, { 58, 60, 68, 255 }, { 64, 62, 66, 255 }, { 72, 62, 62, 255 }, { 30, 58, 40, 255 },
                                        { 74, 78, 84, 255 }, { 92, 96, 102, 255 }, { 44, 48, 56, 255 }, { 170, 172, 170, 255 }, { 190, 150, 44, 255 } };
    return { { 30, 34, 46, 255 }, { 52, 58, 76, 255 }, { 47, 53, 72, 255 }, { 44, 52, 74, 255 }, { 32, 60, 34, 255 },
             { 62, 68, 86, 255 }, { 70, 78, 98, 255 }, { 46, 52, 70, 255 }, { 150, 158, 172, 255 }, { 0, 210, 255, 190 } };
}

// Solid with 8 corners: a0..a3 at one end (bottom in, bottom out, top out, top in), b0..b3 at the other end
void Prism(ArenaMeshBuilder& mb, const Vector3 (&a)[4], const Vector3 (&b)[4], bool caps = true) {
    Vector3 mid{ 0, 0, 0 };
    for (int i = 0; i < 4; ++i) mid = Vector3Add(mid, Vector3Add(a[i], b[i]));
    mid = Vector3Scale(mid, 0.125f);
    for (int i = 0; i < 4; ++i) {
        const int k = (i + 1) % 4;
        mb.AddQuadOut(a[i], a[k], b[k], b[i], mid);
    }
    if (caps) { mb.AddQuadOut(a[0], a[1], a[2], a[3], mid); mb.AddQuadOut(b[0], b[1], b[2], b[3], mid); }
}

// Points of a square with rounded corners, with their outward direction
struct Station { float u, v, nu, nv, a; bool straight; };

std::vector<Station> LoopStations(float half, float corner, float step) {
    std::vector<Station> out;
    const float s = half - corner;
    const int n = static_cast<int>(std::round(2.0f * s / step)), m = std::max(4, static_cast<int>(corner * PI * 0.5f / step));
    static const float kDir[4][4] = { { 0, 1, 1, 0 }, { -1, 0, 0, 1 }, { 0, -1, -1, 0 }, { 1, 0, 0, -1 } }; // Along, outward
    for (const auto& d : kDir) {
        for (int i = 0; i <= n; ++i) {
            const float t = -s + 2.0f * s * static_cast<float>(i) / static_cast<float>(n);
            out.push_back({ d[0] * t + d[2] * half, d[1] * t + d[3] * half, d[2], d[3], t, true });
        }
        for (int i = 1; i < m; ++i) {
            const float a = PI * 0.5f * static_cast<float>(i) / static_cast<float>(m), ca = std::cos(a), sa = std::sin(a);
            const float nu = d[2] * ca + d[0] * sa, nv = d[3] * ca + d[1] * sa;
            out.push_back({ s * (d[2] + d[0]) + corner * nu, s * (d[3] + d[1]) + corner * nv, nu, nv, 0.0f, false });
        }
    }
    return out;
}

std::vector<Station> StationsOf(const std::vector<Vector4>& loop) {
    std::vector<Station> out;
    for (const Vector4& p : loop) out.push_back({ p.x, p.y, p.z, p.w, 0.0f, false });
    return out;
}

// Strip between two stations: o0..o1 across, y0..y1 high
void Strip(ArenaMeshBuilder& mb, const Station& p, const Station& q, float o0, float o1, float y0, float y1, bool caps = false) {
    auto at = [](const Station& s, float o, float y) { return Vector3{ s.u + s.nu * o, y, s.v + s.nv * o }; };
    Prism(mb, { at(p, o0, y0), at(p, o1, y0), at(p, o1, y1), at(p, o0, y1) }, { at(q, o0, y0), at(q, o1, y0), at(q, o1, y1), at(q, o0, y1) }, caps);
}

} // namespace

// Splits the long triangles, then moves every vertex from the plan to the world
void CityArena::WarpMesh(ArenaMeshBuilder& mb, float maxEdge) const {
    if (straight_) return;
    ArenaMeshBuilder out;
    out.verts.reserve(mb.verts.size() * 2); out.norms.reserve(mb.verts.size() * 2);
    out.uvs.reserve(mb.uvs.size() * 2);     out.cols.reserve(mb.cols.size() * 2);
    struct Vtx { Vector3 p; Vector2 t; };
    struct Tri { Vtx v[3]; };
    std::vector<Tri> stack;
    const float max2 = maxEdge * maxEdge;
    const size_t count = mb.verts.size() / 9;
    for (size_t i = 0; i < count; ++i) {
        Tri t0{};
        for (size_t k = 0; k < 3; ++k) {
            const size_t o = i * 9 + k * 3, uvo = i * 6 + k * 2;
            t0.v[k] = { { mb.verts[o], mb.verts[o + 1], mb.verts[o + 2] }, { mb.uvs[uvo], mb.uvs[uvo + 1] } };
        }
        const float ny = mb.norms[i * 9 + 1];
        const unsigned char* c = &mb.cols[i * 12];
        stack.push_back(t0);
        while (!stack.empty()) {
            const Tri t = stack.back();
            stack.pop_back();
            int   worst = -1;
            float len = max2;
            for (int k = 0; k < 3; ++k) {
                const Vector3 &a = t.v[k].p, &b = t.v[(k + 1) % 3].p;
                const float l = (a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z);
                if (l > len) { len = l; worst = k; }
            }
            if (worst >= 0) {
                const Vtx &a = t.v[worst], &b = t.v[(worst + 1) % 3], &d = t.v[(worst + 2) % 3];
                const Vtx m{ Vector3Lerp(a.p, b.p, 0.5f), Vector2Lerp(a.t, b.t, 0.5f) };
                stack.push_back({ { a, m, d } });
                stack.push_back({ { m, b, d } });
                continue;
            }
            Vector3 w[3];
            for (int k = 0; k < 3; ++k) w[k] = ToWorld(t.v[k].p.x, t.v[k].p.z, t.v[k].p.y);
            Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(w[1], w[0]), Vector3Subtract(w[2], w[0])));
            for (int k = 0; k < 3; ++k) {
                Vector3 nk = n;
                if (std::fabs(ny) > 0.98f) { // Flat ground: smooth shading over the hills
                    nk = { 0.0f, ny, 0.0f };
                    if (hill_ > 0.0f) {
                        const float gx = (HillY(w[k].x + 1.0f, w[k].z) - HillY(w[k].x - 1.0f, w[k].z)) * 0.5f, gz = (HillY(w[k].x, w[k].z + 1.0f) - HillY(w[k].x, w[k].z - 1.0f)) * 0.5f;
                        nk = Vector3Scale(Vector3Normalize({ -gx, 1.0f, -gz }), std::copysign(1.0f, ny));
                    }
                }
                out.verts.insert(out.verts.end(), { w[k].x, w[k].y, w[k].z });
                out.norms.insert(out.norms.end(), { nk.x, nk.y, nk.z });
                out.uvs.insert(out.uvs.end(), { t.v[k].t.x, t.v[k].t.y });
                out.cols.insert(out.cols.end(), c, c + 4);
            }
        }
    }
    mb.verts.swap(out.verts); mb.norms.swap(out.norms); mb.uvs.swap(out.uvs); mb.cols.swap(out.cols);
}

// Streets, pavements, squares, parks and beaches: one tile per cell of an irregular grid following every edge
void CityArena::BuildGroundTiles(ArenaMeshBuilder& g, ArenaMeshBuilder& gn) const {
    const Palette pal = PaletteOf(city_);
    const bool neon = (city_ == DmCity::Neon || city_ == DmCity::TestGrid);
    std::vector<float> cuts;
    for (int a = 0; a < 8; ++a) for (float o : { -18.0f, -12.0f, 0.0f, 12.0f, 18.0f }) cuts.push_back(AvenueCenterCoord(a) + o);
    for (int b = 1; b < 8; ++b) cuts.push_back(BlockCenterCoord(b));
    for (float s : { -1.0f, 1.0f }) for (float c : { kDM.tunnelHalfWidth, kDM.tunnelFlatHalf, kDM.tunnelTopCoord, kDM.arenaHalfExtent, 580.0f, 640.0f, 700.0f }) cuts.push_back(s * c);
    if (city_ == DmCity::Miami)    cuts.push_back(554.0f);
    for (const Canal& c : canals_) for (float e : { c.c - kCanalHalf, c.c + kCanalHalf, c.lo, c.hi }) if (std::fabs(e) < 540.0f) cuts.push_back(e);
    if (!canals_.empty())          for (int a = 0; a < 8; ++a) for (float o : { -13.5f, 13.5f }) cuts.push_back(AvenueCenterCoord(a) + o);
    if (city_ == DmCity::HongKong) cuts.push_back(544.0f);
    std::sort(cuts.begin(), cuts.end());
    std::vector<float> line;
    for (float c : cuts) {
        if (!line.empty() && c - line.back() < 0.05f) continue;
        if (!line.empty() && std::fabs(c) < 560.0f) {
            const float a = line.back();
            const int n = static_cast<int>(std::ceil((c - a) / 8.1f));
            for (int i = 1; i < n; ++i) line.push_back(a + (c - a) * static_cast<float>(i) / static_cast<float>(n));
        }
        line.push_back(c);
    }
    auto heightOf = [](Surface s) {
        switch (s) {
            case Surface::Paving: case Surface::Stairs: case Surface::Grass: return kPavingY;
            case Surface::Plaza:  return 0.08f;
            case Surface::Sand: case Surface::Dirt: return 0.04f;
            default:              return 0.0f;
        }
    };
    auto paint = [&](Surface s, float u, float v) {
        switch (s) {
            case Surface::Paving: {
                const int k = static_cast<int>(std::floor((u + 540.0f) / 120.0f)) + static_cast<int>(std::floor((v + 540.0f) / 120.0f));
                g.kind = kMatPaving; g.SetColor((k & 1) ? pal.pavingA : pal.pavingB); break;
            }
            case Surface::Stairs: g.kind = kMatPaving;  g.SetColor(pal.pavingB); break;
            case Surface::Plaza:  g.kind = kMatPaving;  g.SetColor(pal.plaza);   break;
            case Surface::Grass:  g.kind = kMatGrass;   g.SetColor(pal.grass);   break;
            case Surface::Sand:   g.kind = kMatSand;    g.SetColor(Color{ 206, 182, 136, 255 }); break;
            case Surface::Dirt:   g.kind = kMatSand;    g.SetColor(Color{ 122, 98, 74, 255 }); break;
            default:              g.kind = kMatAsphalt; g.SetColor(pal.asphalt); break;
        }
    };
    const size_t n = line.size() - 1;
    std::vector<Surface> cell(n * n);
    for (size_t i = 0; i < n; ++i) for (size_t k = 0; k < n; ++k) {
        const float mu = 0.5f * (line[i] + line[i + 1]), mv = 0.5f * (line[k] + line[k + 1]);
        Surface s = SurfaceAt(mu, mv);
        if (!straight_ && !neon && (s == Surface::Paving || s == Surface::Asphalt) && LimitDist(mu, mv) > 7.0f) s = Surface::Grass; // Waste ground behind the wall
        cell[i * n + k] = s;
    }
    // Cells touched by a diagonal avenue: which block, 0 = none
    std::vector<uint8_t> cut(n * n, 0);
    for (size_t i = 0; i < n; ++i) for (size_t k = 0; k < n; ++k) {
        const float mu = 0.5f * (line[i] + line[i + 1]), mv = 0.5f * (line[k] + line[k + 1]);
        if (std::fabs(mu) > 540.0f || std::fabs(mv) > 540.0f) continue;
        const int bx = static_cast<int>((mu + 540.0f) / kDM.blockSize), bz = static_cast<int>((mv + 540.0f) / kDM.blockSize);
        const float bu = BlockCenterCoord(bx), bv = BlockCenterCoord(bz);
        if (bx > 8 || bz > 8 || diag_[bx][bz] == 0 || std::max(std::fabs(mu - bu), std::fabs(mv - bv)) > 48.0f) continue;
        const float half = 0.70710678f * 0.5f * (line[i + 1] - line[i] + line[k + 1] - line[k]);
        if (DiagDist(mu - bu, mv - bv, diag_[bx][bz]) < 9.5f + half) cut[i * n + k] = static_cast<uint8_t>(1 + bx * 9 + bz);
    }
    for (size_t i = 0; i < n; ++i) {
        for (size_t k = 0; k < n; ++k) {
            Surface s = cell[i * n + k];
            if (s == Surface::Void) continue;
            const uint8_t cutBlock = cut[i * n + k];
            int bx = 0, bz = 0;
            if (cutBlock) { bx = (cutBlock - 1) / 9; bz = (cutBlock - 1) % 9; s = BlockSurface(bx, bz, 0.5f * (line[i] + line[i + 1]) - BlockCenterCoord(bx), 0.5f * (line[k] + line[k + 1]) - BlockCenterCoord(bz)); }
            const float u0 = line[i], u1 = line[i + 1], v0 = line[k], v1 = line[k + 1], y = heightOf(s);
            // Rounded kerb at the corner of the blocks: paved quarter of a disc over the asphalt
            const float mu = 0.5f * (u0 + u1), mv = 0.5f * (v0 + v1);
            const float du = std::remainder(mu, kDM.blockSize), dv = std::remainder(mv, kDM.blockSize);
            const bool corner = !cutBlock && (s == Surface::Paving || s == Surface::Plaza) && std::fabs(du) > 42.0f && std::fabs(du) < 48.0f && std::fabs(dv) > 42.0f && std::fabs(dv) < 48.0f && std::fabs(mu) < 430.0f && std::fabs(mv) < 430.0f;
            if (corner) {
                const float cu = du > 0.0f ? u0 : u1, cv = dv > 0.0f ? v0 : v1, ru = u1 - u0, rv = v1 - v0, su = std::copysign(1.0f, du), sv = std::copysign(1.0f, dv);
                g.kind = kMatAsphalt; g.SetColor(pal.asphalt);
                g.AddQuadUp({ u0, 0.0f, v0 }, { u1, 0.0f, v0 }, { u1, 0.0f, v1 }, { u0, 0.0f, v1 });
                for (int q = 0; q < 5; ++q) {
                    const float a0 = PI * 0.1f * static_cast<float>(q), a1 = a0 + PI * 0.1f;
                    const Vector3 p0{ cu + su * ru * std::cos(a0), y, cv + sv * rv * std::sin(a0) }, p1{ cu + su * ru * std::cos(a1), y, cv + sv * rv * std::sin(a1) }, c{ cu, y, cv };
                    paint(s, mu, mv);
                    g.AddQuadUp(c, p0, p1, p1);
                    g.kind = kMatConcrete; g.SetColor(pal.rail);
                    g.AddQuadOut(p0, p1, { p1.x, 0.0f, p1.z }, { p0.x, 0.0f, p0.z }, { cu, 0.0f, cv });
                }
                continue;
            }
            if (!cutBlock) paint(s, mu, mv);
            const float slope = (s == Surface::Sand && u0 > 539.0f) ? 1.9f : 0.0f; // The beach dives under the sea
            if (!cutBlock) g.AddQuadUp({ u0, y, v0 }, { u1, y - slope, v0 }, { u1, y - slope, v1 }, { u0, y, v1 });
            // Kerbs towards lower ground, quays towards the water
            const float cu = mu, cv = mv;
            auto side = [&](size_t oi, size_t ok, Vector3 a, Vector3 b) {
                if (oi >= n || ok >= n) return;
                const Surface o = cell[oi * n + ok];
                if (cut[oi * n + ok] || cutBlock) { // Same block: the avenue has its own kerbs
                    const float ou = 0.5f * (line[oi] + line[oi + 1]), ov = 0.5f * (line[ok] + line[ok + 1]);
                    const int   at = cutBlock ? cutBlock : cut[oi * n + ok], ox = (at - 1) / 9, oz = (at - 1) % 9;
                    if (o != Surface::Void && std::max({ std::fabs(ou - BlockCenterCoord(ox)), std::fabs(ov - BlockCenterCoord(oz)), std::fabs(mu - BlockCenterCoord(ox)), std::fabs(mv - BlockCenterCoord(oz)) }) < 48.0f) return;
                }
                const bool water = (o == Surface::Void) && !InTrench(0.5f * (line[oi] + line[oi + 1]), 0.5f * (line[ok] + line[ok + 1]));
                const float low = water ? -3.2f : heightOf(o);
                if ((o == Surface::Void && !water) || low > y - 0.06f || slope > 0.0f) return;
                g.kind = kMatConcrete; g.SetColor(pal.rail);
                if (!water && y - low < 0.6f) { // Rounded kerb stone, slightly proud of the paving
                    const float hx = 0.5f * (a.x + b.x) - cu, hz = 0.5f * (a.z + b.z) - cv, hl = std::max(0.001f, std::hypot(hx, hz));
                    const Vector3 o3{ hx / hl, 0.0f, hz / hl };
                    Vector2 pr[7] = { { -0.22f, 0.012f }, { -0.05f, 0.015f }, { 0.0f, 0.005f }, { 0.035f, -0.020f }, { 0.05f, -0.055f }, { 0.055f, -0.10f }, { 0.06f, low - y } };
                    for (int q = 0; q < 6; ++q) {
                        auto pt = [&](Vector3 e, Vector2 d) { return Vector3{ e.x + o3.x * d.x, y + d.y, e.z + o3.z * d.x }; };
                        g.AddQuadOut(pt(a, pr[q]), pt(b, pr[q]), pt(b, pr[q + 1]), pt(a, pr[q + 1]), { cu, y - 2.0f, cv });
                    }
                    return;
                }
                g.AddQuadOut(a, b, { b.x, low, b.z }, { a.x, low, a.z }, { cu, y - 0.1f, cv });
            };
            if (cutBlock) { // Asphalt below, then the part of the cell left on each side of the avenue
                g.kind = kMatAsphalt; g.SetColor(pal.asphalt);
                g.AddQuadUp({ u0, 0.0f, v0 }, { u1, 0.0f, v0 }, { u1, 0.0f, v1 }, { u0, 0.0f, v1 });
                const float bu = BlockCenterCoord(bx), bv = BlockCenterCoord(bz), d = static_cast<float>(diag_[bx][bz]);
                for (float sg : { -1.0f, 1.0f }) {
                    auto off = [&](Vector2 p) { return sg * ((p.x - bu) - (p.y - bv) * d) * 0.70710678f - 9.5f; }; // Above 0: on this side
                    const Vector2 q[4] = { { u0, v0 }, { u1, v0 }, { u1, v1 }, { u0, v1 } };
                    std::vector<Vector2> poly;
                    for (int e = 0; e < 4; ++e) {
                        const Vector2 a = q[e], b = q[(e + 1) % 4];
                        const float   da = off(a), db = off(b);
                        if (da >= 0.0f) poly.push_back(a);
                        if ((da >= 0.0f) != (db >= 0.0f)) poly.push_back(Vector2Lerp(a, b, da / (da - db)));
                    }
                    if (poly.size() < 3) continue;
                    paint(s, mu, mv);
                    for (size_t e = 1; e + 1 < poly.size(); ++e) g.AddQuadUp({ poly[0].x, y, poly[0].y }, { poly[e].x, y, poly[e].y }, { poly[e + 1].x, y, poly[e + 1].y }, { poly[e + 1].x, y, poly[e + 1].y });
                    for (size_t e = 0; e < poly.size(); ++e) { // Kerbs along the streets only
                        const Vector2 a = poly[e], b = poly[(e + 1) % poly.size()];
                        if (Vector2Distance(a, b) < 0.05f) continue;
                        const Vector3 a3{ a.x, y, a.y }, b3{ b.x, y, b.y };
                        if (a.x == u1 && b.x == u1) side(i + 1, k, a3, b3);
                        if (a.x == u0 && b.x == u0) side(i - 1, k, a3, b3);
                        if (a.y == v1 && b.y == v1) side(i, k + 1, a3, b3);
                        if (a.y == v0 && b.y == v0) side(i, k - 1, a3, b3);
                    }
                }
                continue;
            }
            side(i + 1, k, { u1, y, v0 }, { u1, y, v1 });
            side(i - 1, k, { u0, y, v0 }, { u0, y, v1 });
            side(i, k + 1, { u0, y, v1 }, { u1, y, v1 });
            side(i, k - 1, { u0, y, v0 }, { u1, y, v0 });
        }
    }

    // Plazas: giant roundabout drawn on the ground and floating statue
    const Color accents[3] = { neon ? Color{ 0, 238, 255, 255 } : Color{ 255, 190, 90, 255 }, Color{ 255, 48, 178, 255 }, Color{ 255, 48, 178, 255 } };
    for (int p = 0; p < 3; ++p) {
        const Vector2 c = PlazaPlan(p);
        ArenaMeshBuilder& m = neon ? gn : g;
        g.kind = kMatPaving;
        m.SetColor(neon ? accents[p] : (city_ == DmCity::Miami ? Color{ 206, 96, 104, 255 } : Color{ 150, 60, 52, 255 }));
        for (int s = 0; s < 24; ++s) {
            const float a0 = static_cast<float>(s) * (2.0f * PI / 24.0f), a1 = (static_cast<float>(s) + (neon ? 0.72f : 1.0f)) * (2.0f * PI / 24.0f), w = neon ? 0.6f : 2.2f;
            for (float rr : { 13.0f, 27.0f }) {
                g.kind = kMatPaving;
                m.AddQuadUp({ c.x + std::cos(a0) * rr, 0.13f, c.y + std::sin(a0) * rr }, { c.x + std::cos(a1) * rr, 0.13f, c.y + std::sin(a1) * rr },
                            { c.x + std::cos(a1) * (rr + w), 0.13f, c.y + std::sin(a1) * (rr + w) }, { c.x + std::cos(a0) * (rr + w), 0.13f, c.y + std::sin(a0) * (rr + w) });
            }
        }
        if (city_ == DmCity::Miami) continue;
        gn.SetColor(accents[p]); // No ground obstacle: cars and drop crates pass underneath
        gn.AddOctahedron({ c.x, 21.0f, c.y }, 4.2f, 8.5f);
        for (int s = 0; s < 16; ++s) {
            const float a = static_cast<float>(s) * (2.0f * PI / 16.0f);
            gn.AddBox({ c.x + std::cos(a) * 9.0f, 17.0f + std::sin(a * 2.0f) * 1.4f, c.y + std::sin(a) * 9.0f }, 1.6f, 0.45f, 1.6f);
        }
    }

    // Paths of the parks: a loop and four ways out to the corners of the block
    g.kind = kMatPaving;
    for (int bx = 0; bx < 9; ++bx) for (int bz = 0; bz < 9; ++bz) {
        if (district_[bx][bz] != District::Park || diag_[bx][bz] != 0 || CanalOverBlock(bx, bz)) continue;
        if ((bz == 4 && (bx == 2 || bx == 6)) || (bx == 4 && (bz == 2 || bz == 6))) continue;
        const float cu = BlockCenterCoord(bx), cv = BlockCenterCoord(bz);
        g.SetColor(pal.pavingA);
        auto at = [&](float a, float r) { return Vector3{ cu + std::cos(a) * r, 0.19f, cv + std::sin(a) * r }; };
        for (int s = 0; s < 32; ++s) {
            const float a0 = PI * static_cast<float>(s) / 16.0f, a1 = a0 + PI / 16.0f;
            g.AddQuadUp(at(a0, 19.0f), at(a1, 19.0f), at(a1, 22.2f), at(a0, 22.2f));
        }
        for (int s = 0; s < 4; ++s) for (float r = 22.0f; r < 40.0f; r += 6.0f) {
            const float a = PI * 0.5f * static_cast<float>(s), ox = -std::sin(a) * 1.6f, oz = std::cos(a) * 1.6f;
            const Vector3 p = at(a, r), q = at(a, std::min(r + 6.0f, 40.5f));
            g.AddQuadUp({ p.x - ox, p.y, p.z - oz }, { q.x - ox, q.y, q.z - oz }, { q.x + ox, q.y, q.z + oz }, { p.x + ox, p.y, p.z + oz });
        }
    }

    // Paint: lane lines, zebra crossings, steps of the stairs
    g.kind = kMatAsphalt;
    auto road = [&](float u, float v) { return SurfaceAt(u, v) == Surface::Asphalt && std::fabs(EvalPlanSurface(u, v, 0.0f).y) < 0.05f && !OnSlipRoad(u, v, 1.0f) && LimitDist(u, v) < -4.0f; };
    auto mark = [&](ArenaMeshBuilder& m, float u, float v, float hu, float hv, float y) {
        m.AddQuadUp({ u - hu, y, v - hv }, { u + hu, y, v - hv }, { u + hu, y, v + hv }, { u - hu, y, v + hv });
    };
    for (int a = 0; a < 8; ++a) {
        const float av = AvenueCenterCoord(a);
        for (float d = -498.0f; d <= 498.0f; d += 6.0f) {
            const float cross = std::fabs(std::remainder(d, kDM.blockSize));
            if (cross > 42.0f) continue; // Crossroads stay clear
            const int k = static_cast<int>(std::lround((d + 498.0f) / 6.0f));
            for (int axis = 0; axis < 2; ++axis) {
                const float u = axis ? d : av, v = axis ? av : d;
                if (!road(u, v)) continue;
                if (neon) {
                    gn.SetColor(pal.center);
                    if (k % 4 != 3) mark(gn, u, v, axis ? 3.0f : 0.15f, axis ? 0.15f : 3.0f, 0.05f);
                } else {
                    g.SetColor(pal.center);
                    for (float o : { -0.28f, 0.28f }) mark(g, axis ? u : u + o, axis ? v + o : v, axis ? 3.0f : 0.11f, axis ? 0.11f : 3.0f, 0.02f);
                }
                g.SetColor(pal.line);
                if (k % 2 == 0) for (float o : { -6.0f, 6.0f }) mark(g, axis ? u : u + o, axis ? v + o : v, axis ? 1.5f : 0.10f, axis ? 0.10f : 1.5f, 0.02f);
            }
        }
        const float half = kDM.avenueWidth * 0.5f;
        g.SetColor(pal.line);
        for (int b = 0; b < 8; ++b) {
            const float az = AvenueCenterCoord(b);
            for (float s : { -1.0f, 1.0f }) {
                const bool ru = road(av + s * (half + 3.0f), az), rv = road(av, az + s * (half + 3.0f));
                for (float o = -half + 1.3f; o <= half - 1.2f; o += 1.9f) {
                    if (rv) mark(g, av + o, az + s * (half + 2.8f), 0.42f, 1.7f, 0.02f);
                    if (ru) mark(g, av + s * (half + 2.8f), az + o, 1.7f, 0.42f, 0.02f);
                }
                if (rv) mark(g, av - s * 6.0f, az + s * (half + 6.2f), 5.4f, 0.25f, 0.02f); // Stop lines
                if (ru) mark(g, av + s * (half + 6.2f), az + s * 6.0f, 0.25f, 5.4f, 0.02f);
            }
        }
    }
    for (int bx = 0; bx < 9; ++bx) {
        for (int bz = 0; bz < 9; ++bz) {
            if (diag_[bx][bz] == 0) continue;
            const float d = static_cast<float>(diag_[bx][bz]), r = 0.70710678f, cu = BlockCenterCoord(bx), cv = BlockCenterCoord(bz);
            ArenaMeshBuilder& m = neon ? gn : g;
            m.SetColor(pal.center);
            for (float t = -48.0f; t < 49.0f; t += 8.0f) {
                auto at = [&](float tt, float nn) { return Vector3{ cu + (tt + nn) * r, neon ? 0.05f : 0.02f, cv + (tt - nn) * r * d }; };
                m.AddQuadUp(at(t - 2.4f, -0.15f), at(t + 2.4f, -0.15f), at(t + 2.4f, 0.15f), at(t - 2.4f, 0.15f));
            }
            // Kerb along the diagonal
            g.kind = kMatConcrete; g.SetColor(pal.rail);
            for (float s : { -9.5f, 9.5f }) {
                constexpr float kEnd = 57.2f, kStep = kEnd / 7.0f; // Up to the kerb of the street
                for (int q = 0; q < 14; ++q) {
                    const float t = -kEnd + kStep * static_cast<float>(q);
                    auto at = [&](float tt, float nn, float y) { return Vector3{ cu + (tt + nn) * r, y, cv + (tt - nn) * r * d }; };
                    const float s1 = s + std::copysign(0.5f, s);
                    Prism(g, { at(t, s, 0.0f), at(t, s1, 0.0f), at(t, s1, 0.2f), at(t, s, 0.2f) }, { at(t + kStep, s, 0.0f), at(t + kStep, s1, 0.0f), at(t + kStep, s1, 0.2f), at(t + kStep, s, 0.2f) });
                }
            }
            g.kind = kMatAsphalt;
        }
    }
    for (int i = 0; i < 7; ++i) {
        for (int k = 0; k < 8; ++k) {
            for (int axis = 0; axis < 2; ++axis) {
                const Infill f = (axis == 0) ? segU_[i][k] : segV_[k][i];
                if (f != Infill::Stairs && f != Infill::Park) continue;
                const float a = BlockCenterCoord(i + 1), l = AvenueCenterCoord(k);
                g.kind = kMatPaving;
                if (f == Infill::Park) { // Winding path
                    g.SetColor(pal.pavingA);
                    for (float o = -48.0f; o < 47.0f; o += 4.0f) {
                        const float w0 = 5.0f * std::sin(o * 0.085f), w1 = 5.0f * std::sin((o + 4.0f) * 0.085f);
                        auto at = [&](float oo, float ll) { return axis == 0 ? Vector3{ a + oo, 0.19f, l + ll } : Vector3{ l + ll, 0.19f, a + oo }; };
                        g.AddQuadUp(at(o, w0 - 1.6f), at(o + 4.0f, w1 - 1.6f), at(o + 4.0f, w1 + 1.6f), at(o, w0 + 1.6f));
                    }
                    continue;
                }
                for (float o = -47.0f; o <= 47.0f; o += 1.6f) { // Nosing of every step, and a handrail in the middle
                    g.SetColor(pal.line);
                    if (axis == 0) mark(g, a + o, l, 0.10f, 11.6f, 0.19f); else mark(g, l, a + o, 11.6f, 0.10f, 0.19f);
                    g.SetColor(Color{ 24, 26, 30, 255 });
                    if (axis == 0) mark(g, a + o + 0.25f, l, 0.14f, 11.6f, 0.185f); else mark(g, l, a + o + 0.25f, 11.6f, 0.14f, 0.185f);
                }
            }
        }
    }
    // Kerb light line along the blocks
    if (neon) {
        for (int bx = 0; bx < kDM.gridBlocks; ++bx) {
            for (int bz = 0; bz < kDM.gridBlocks; ++bz) {
                if (IsPlazaBlock(bx, bz)) continue;
                const float cu = BlockCenterCoord(bx), cv = BlockCenterCoord(bz);
                gn.SetColor(((bx * 3 + bz) & 3) == 0 ? Color{ 255, 58, 178, 190 } : Color{ 0, 150, 200, 170 });
                for (float o = -39.0f; o < 40.0f; o += 6.0f) {
                    for (float s : { -1.0f, 1.0f }) {
                        if (SurfaceAt(cu + o, cv + s * 47.0f) == Surface::Paving && SurfaceAt(cu + o, cv + s * 49.0f) == Surface::Asphalt) gn.AddBox({ cu + o, 0.19f, cv + s * 48.1f }, 6.0f, 0.06f, 0.16f);
                        if (SurfaceAt(cu + s * 47.0f, cv + o) == Surface::Paving && SurfaceAt(cu + s * 49.0f, cv + o) == Surface::Asphalt) gn.AddBox({ cu + s * 48.1f, 0.19f, cv + o }, 0.16f, 0.06f, 6.0f);
                    }
                }
            }
        }
    }
}

// Same shapes as BuildRoadMeshes below, for the bullets, the missiles and the sight
void CityArena::BuildSightBlocks() {
    sight_.clear();
    const float yR = kDM.ringRoadY, hw = kDM.ringRoadHalfWidth, in = DeckInner(), rail = kDM.railSightHeight;
    // a0, a1: both sides at one end, b0, b1: at the other end
    auto add = [&](Vector2 a0, Vector2 a1, Vector2 b0, Vector2 b1, Vector2 dir, float loA, float hiA, float loB, float hiB) {
        SightBlock s{};
        s.o = a0; s.dir = dir;
        auto lat = [&](Vector2 p) { return (p.y - a0.y) * dir.x - (p.x - a0.x) * dir.y; };
        s.len = (b0.x - a0.x) * dir.x + (b0.y - a0.y) * dir.y;
        s.lat0[0] = std::min(lat(a0), lat(a1)); s.lat1[0] = std::max(lat(a0), lat(a1));
        s.lat0[1] = std::min(lat(b0), lat(b1)); s.lat1[1] = std::max(lat(b0), lat(b1));
        s.lo[0] = loA; s.hi[0] = hiA; s.lo[1] = loB; s.hi[1] = hiB;
        if (s.len > 0.01f) sight_.push_back(s);
    };
    // Guardrails of the ring road
    const std::vector<Station> st = LoopStations(kDM.ringRoadRadius, kRingCorner, 5.0f);
    for (size_t i = 0; i < st.size(); ++i) {
        const Station &p = st[i], &q = st[(i + 1) % st.size()];
        if (std::hypot(p.u - q.u, p.v - q.v) < 0.01f) continue;
        auto side = [&](float o0, float o1) {
            const Vector2 a0{ p.u + p.nu * o0, p.v + p.nv * o0 }, a1{ p.u + p.nu * o1, p.v + p.nv * o1 }, b0{ q.u + q.nu * o0, q.v + q.nv * o0 }, b1{ q.u + q.nu * o1, q.v + q.nv * o1 };
            const float l = std::hypot(b0.x - a0.x, b0.y - a0.y);
            add(a0, a1, b0, b1, { (b0.x - a0.x) / l, (b0.y - a0.y) / l }, yR, yR + rail, yR, yR + rail);
        };
        side(hw - 0.4f, hw);
        const float am = std::fabs(0.5f * (p.a + q.a));
        if (!(p.straight && q.straight && ((am > kSlipEnd && am < kSlipTop) || JumpGap(0.5f * (p.u + q.u), 0.5f * (p.v + q.v))))) side(-hw, -hw + 0.4f);
    }
    // Slip roads: the earth, then their walls
    for (int side = 0; side < 4; ++side) {
        const float sg = (side & 1) ? -1.0f : 1.0f;
        for (float dir : { -1.0f, 1.0f }) {
            auto P = [&](float a, float lat) { return side < 2 ? Vector2{ sg * lat, dir * a } : Vector2{ dir * a, sg * lat }; };
            const Vector2 up = side < 2 ? Vector2{ 0.0f, -dir } : Vector2{ -dir, 0.0f };
            for (float a = kSlipStart; a > kSlipEnd + 0.1f; a -= 4.0f) {
                const float b = a - 4.0f, ya = SlipHeight(a), yb = SlipHeight(b), ia = SlipInner(a), ib = SlipInner(b);
                const bool  climb = b >= kSlipTop - 0.1f;
                if (climb) add(P(a, in - kSlipWidth), P(a, in), P(b, in - kSlipWidth), P(b, in), up, -0.7f, ya, -0.7f, yb);
                if (yb <= 0.35f) continue;
                add(P(a, ia), P(a, ia + 0.4f), P(b, ib), P(b, ib + 0.4f), up, ya - 0.1f, ya + rail, yb - 0.1f, yb + rail);
                if (climb && ya < yR - 0.15f) add(P(a, in - 0.4f), P(a, in), P(b, in - 0.4f), P(b, in), up, ya - 0.1f, ya + rail, yb - 0.1f, yb + rail);
            }
        }
    }
    // Jump ramps (a slab in the air), kickers and tunnel accesses (earth below)
    for (const auto& rm : ramps_) {
        const Vector2 d{ rm.endPos.x - rm.startPos.x, rm.endPos.z - rm.startPos.z };
        const float   l = std::hypot(d.x, d.y), y0 = rm.startPos.y, y1 = rm.endPos.y, w = rm.halfWidth;
        const Vector2 e{ d.x / l, d.y / l };
        const bool    slab = y0 > 1.0f;
        const float   floor = y1 < 0.0f ? kDM.tunnelY - 2.0f : -0.7f;
        auto at = [&](const Vector3& p, float s) { return Vector2{ p.x - e.y * w * s, p.z + e.x * w * s }; };
        add(at(rm.startPos, -1.0f), at(rm.startPos, 1.0f), at(rm.endPos, -1.0f), at(rm.endPos, 1.0f), e, slab ? y0 - 1.0f : floor, y0, slab ? y1 - 1.0f : floor, y1);
    }
}

// Ring road, slip roads, jump ramps and tunnels
void CityArena::BuildRoadMeshes(ArenaMeshBuilder& g, ArenaMeshBuilder& gn) const {
    const Palette pal = PaletteOf(city_);
    const bool neon = (city_ == DmCity::Neon || city_ == DmCity::TestGrid), day = (city_ == DmCity::Miami);
    const float yR = kDM.ringRoadY, hw = kDM.ringRoadHalfWidth, r = kDM.ringRoadRadius, in = DeckInner();
    const Color railOut = neon ? Color{ 255, 58, 178, 255 } : Color{ 255, 150, 60, 255 }, railIn = neon ? Color{ 0, 220, 255, 255 } : Color{ 255, 206, 120, 255 };

    const std::vector<Station> st = LoopStations(r, kRingCorner, 5.0f);
    for (size_t i = 0; i < st.size(); ++i) {
        const Station &p = st[i], &q = st[(i + 1) % st.size()];
        if (std::hypot(p.u - q.u, p.v - q.v) < 0.01f) continue;
        g.kind = kMatConcrete; g.SetColor(pal.concrete);
        Strip(g, p, q, -hw, hw, yR - 1.2f, yR - 0.02f);
        g.kind = kMatAsphalt; g.SetColor(pal.deck);
        auto at = [](const Station& s, float o, float y) { return Vector3{ s.u + s.nu * o, y, s.v + s.nv * o }; };
        g.AddQuadUp(at(p, -hw, yR), at(q, -hw, yR), at(q, hw, yR), at(p, hw, yR));
        // Lanes: edge lines and central dashes
        g.SetColor(pal.line);
        for (float o : { -8.6f, 8.6f }) g.AddQuadUp(at(p, o - 0.12f, yR + 0.02f), at(q, o - 0.12f, yR + 0.02f), at(q, o + 0.12f, yR + 0.02f), at(p, o + 0.12f, yR + 0.02f));
        if (i % 3 == 0) {
            ArenaMeshBuilder& m = neon ? gn : g;
            m.SetColor(neon ? Color{ 255, 200, 60, 200 } : pal.line);
            m.AddQuadUp(at(p, -0.15f, yR + 0.04f), at(q, -0.15f, yR + 0.04f), at(q, 0.15f, yR + 0.04f), at(p, 0.15f, yR + 0.04f));
        }
        g.kind = kMatConcrete;
        auto rail = [&](float o0, float o1, Color light) {
            g.SetColor(pal.rail);
            Strip(g, p, q, o0, o1, yR, yR + 0.80f, true);
            if (day) return;
            gn.SetColor(light);
            Strip(gn, p, q, o0 + 0.08f, o1 - 0.08f, yR + 0.80f, yR + 0.94f);
        };
        rail(hw - 0.4f, hw, railOut);
        const float am = std::fabs(0.5f * (p.a + q.a)), mu = 0.5f * (p.u + q.u), mv = 0.5f * (p.v + q.v);
        const bool  open = p.straight && q.straight && ((am > kSlipEnd && am < kSlipTop) || JumpGap(mu, mv));
        if (!open) rail(-hw, -hw + 0.4f, railIn);
        // Steel girders under the deck
        g.SetColor(Color{ static_cast<unsigned char>(pal.concrete.r * 3 / 4), static_cast<unsigned char>(pal.concrete.g * 3 / 4), static_cast<unsigned char>(pal.concrete.b * 3 / 4), 255 });
        for (float o : { -6.0f, 0.0f, 6.0f }) Strip(g, p, q, o - 0.35f, o + 0.35f, yR - 1.75f, yR - 1.2f);
    }
    // Cross-beams resting on the pillars
    g.kind = kMatConcrete;
    g.SetColor(pal.concrete);
    for (int side = 0; side < 4; ++side) {
        const float sg = (side & 1) ? -1.0f : 1.0f;
        for (int k = -2; k <= 2; ++k) {
            const float c = static_cast<float>(k) * kDM.blockSize;
            if (side < 2) g.AddBox({ sg * r, yR - 1.95f, c }, 24.0f, 1.1f, 1.8f);
            else          g.AddBox({ c, yR - 1.95f, sg * r }, 1.8f, 1.1f, 24.0f);
        }
    }

    // Yellow and black bands on one face of a low wall, from p to q (points on the face, at the height of the ground), each end with its own heights
    auto hazardFace = [&](Vector3 p, Vector3 q, float yp0, float yp1, float yq0, float yq1, Vector3 inside, float stripe) {
        const float len = std::hypot(q.x - p.x, q.z - p.z);
        const int   n   = std::max(2, static_cast<int>(std::lround(len / stripe)));
        const float lean = std::min(0.45f / static_cast<float>(n), 0.40f / std::max(0.4f, len));
        auto at = [&](float t, float up) {
            const float lo = yp0 + (yq0 - yp0) * t, hi = yp1 + (yq1 - yp1) * t;
            return Vector3{ p.x + (q.x - p.x) * t, lo + (hi - lo) * up, p.z + (q.z - p.z) * t };
        };
        g.kind = kMatConcrete;
        for (int i = 0; i < n; ++i) {
            const float a = static_cast<float>(i) / static_cast<float>(n), b = static_cast<float>(i + 1) / static_cast<float>(n);
            g.SetColor((i & 1) ? Color{ 26, 26, 30, 255 } : Color{ 250, 196, 30, 255 });
            g.AddQuadOut(at(a, 0.0f), at(b, 0.0f), at(std::min(1.0f, b + lean), 1.0f), at(i == 0 ? 0.0f : a + lean, 1.0f), inside);
        }
    };

    // Slip roads
    for (int side = 0; side < 4; ++side) {
        const float sg = (side & 1) ? -1.0f : 1.0f;
        for (float dir : { -1.0f, 1.0f }) {
            auto P = [&](float a, float lat, float y) { return side < 2 ? Vector3{ sg * lat, y, dir * a } : Vector3{ dir * a, y, sg * lat }; };
            auto bar = [&](ArenaMeshBuilder& m, float a0, float a1, float l00, float l01, float l10, float l11, float y00, float y01, float y10, float y11) {
                Prism(m, { P(a0, l00, y00), P(a0, l01, y00), P(a0, l01, y01), P(a0, l00, y01) }, { P(a1, l10, y10), P(a1, l11, y10), P(a1, l11, y11), P(a1, l10, y11) }, true); // Closed at both ends: seen from the other side of the avenue too
            };
            const float step = 4.0f, o0 = in - kSlipWidth;
            for (float a = kSlipStart; a > kSlipEnd + 0.1f; a -= step) {
                const float b = a - step, ya = SlipHeight(a), yb = SlipHeight(b), ia = SlipInner(a), ib = SlipInner(b);
                const bool climb = b >= kSlipTop - 0.1f;
                g.kind = kMatConcrete; g.SetColor(pal.concrete);
                if (climb) bar(g, a, b, o0, in, o0, in, 0.0f, ya - 0.02f, 0.0f, yb - 0.02f);           // Retaining walls
                else       bar(g, a, b, ia, in + 0.2f, ib, in + 0.2f, yR - 1.2f, yR - 0.02f, yR - 1.2f, yR - 0.02f);
                g.kind = kMatAsphalt; g.SetColor(pal.deck);
                g.AddQuadUp(P(a, climb ? o0 : ia, ya + 0.012f), P(b, climb ? o0 : ib, yb + 0.012f), P(b, in + 0.1f, yb + 0.012f), P(a, in + 0.1f, ya + 0.012f));
                g.SetColor(pal.line);
                const float ea = ia + 1.3f, eb = ib + 1.3f;
                g.AddQuadUp(P(a, ea, ya + 0.04f), P(b, eb, yb + 0.04f), P(b, eb + 0.24f, yb + 0.04f), P(a, ea + 0.24f, ya + 0.04f));
                if (!climb && static_cast<int>(a) % 8 == 0) g.AddQuadUp(P(a, in + 1.8f, yR + 0.04f), P(b, in + 1.8f, yR + 0.04f), P(b, in + 2.2f, yR + 0.04f), P(a, in + 2.2f, yR + 0.04f)); // Merging dashes
                g.kind = kMatConcrete;
                if (yb > 0.35f) {
                    g.SetColor(pal.rail);
                    bar(g, a, b, ia, ia + 0.4f, ib, ib + 0.4f, ya - 0.1f, ya + 0.8f, yb - 0.1f, yb + 0.8f);
                    const bool inner = climb && ya < yR - 0.15f;
                    if (inner) bar(g, a, b, in - 0.4f, in, in - 0.4f, in, ya - 0.1f, ya + 0.8f, yb - 0.1f, yb + 0.8f);
                    if (climb && ya < 1.6f) { // First metres of both walls: marked on every side, they rise from the road without a warning
                        const bool first = ya <= 0.35f;
                        for (int w = 0; w < (inner ? 2 : 1); ++w) {
                            const float l0 = w ? in - 0.4f : ia, l1 = w ? in : ia + 0.4f, k0 = w ? in - 0.4f : ib, k1 = w ? in : ib + 0.4f;
                            const Vector3 mid = P(0.5f * (a + b), 0.5f * (l0 + l1), 0.5f * (ya + yb) + 0.4f);
                            for (int s = 0; s < 2; ++s) {
                                const float l = s ? l1 + 0.02f : l0 - 0.02f, k = s ? k1 + 0.02f : k0 - 0.02f;
                                hazardFace(P(a, l, 0.0f), P(b, k, 0.0f), ya + 0.10f, ya + 0.78f, yb + 0.10f, yb + 0.78f, mid, 1.3f);
                            }
                            if (first) {
                                hazardFace(P(a + 0.02f, l0, 0.0f), P(a + 0.02f, l1, 0.0f), ya + 0.02f, ya + 0.80f, ya + 0.02f, ya + 0.80f, mid, 0.2f);
                                g.SetColor(Color{ 250, 196, 30, 255 });
                                g.AddQuadUp(P(a, l0, ya + 0.815f), P(b, k0, yb + 0.815f), P(b, k1, yb + 0.815f), P(a, l1, ya + 0.815f));
                                g.SetColor(pal.rail);
                            }
                        }
                    }
                    if (!day) {
                        gn.SetColor(railIn);
                        bar(gn, a, b, ia + 0.08f, ia + 0.32f, ib + 0.08f, ib + 0.32f, ya + 0.8f, ya + 0.94f, yb + 0.8f, yb + 0.94f);
                    }
                }
                if (climb && ya > 2.4f && static_cast<int>(a) % 8 == 0) { // Buttresses of the wall
                    g.SetColor(pal.rail);
                    bar(g, a, a - 0.7f, o0 - 0.35f, o0, o0 - 0.35f, o0, 0.0f, ya - 0.3f, 0.0f, ya - 0.3f);
                }
            }
            // Wall under the top of the ramp, facing the cars coming the other way: hazard panel and marker lights
            {
                const float l0 = o0 + 0.6f, l1 = in - 0.6f, w = (l1 - l0) / 10.0f, aw = kSlipTop - 0.12f;
                g.kind = kMatConcrete;
                g.SetColor(Color{ 30, 30, 34, 255 });
                bar(g, kSlipTop, aw, l0 - 0.2f, l1 + 0.2f, l0 - 0.2f, l1 + 0.2f, 0.7f, 2.5f, 0.7f, 2.5f);
                const Vector3 inside = P(kSlipTop + 2.0f, 0.5f * (l0 + l1), 1.6f);
                g.SetColor(Color{ 250, 184, 24, 255 });
                for (int k = 0; k < 10; k += 2) {
                    const float x = l0 + w * static_cast<float>(k);
                    g.AddQuadOut(P(aw - 0.03f, x, 0.8f), P(aw - 0.03f, x + w, 0.8f), P(aw - 0.03f, std::min(l1, x + 2.0f * w), 2.4f), P(aw - 0.03f, x + w, 2.4f), inside);
                }
                ArenaMeshBuilder& lm = day ? g : gn;
                lm.SetColor(Color{ 255, 150, 30, 255 });
                bar(lm, kSlipTop, aw - 0.05f, l0 - 0.2f, l1 + 0.2f, l0 - 0.2f, l1 + 0.2f, 2.55f, 2.70f, 2.55f, 2.70f);
            }
            // Painted arrows, and a direction sign over the foot of the ramp
            g.kind = kMatAsphalt; g.SetColor(pal.line);
            for (float a : { 158.0f, 130.0f, 102.0f }) {
                const float m = in - kSlipWidth * 0.5f;
                auto Q = [&](float da, float dl) { return P(a - da, m + dl, SlipHeight(a - da) + 0.05f); };
                g.AddQuadUp(Q(0, -0.18f), Q(3.0f, -0.18f), Q(3.0f, 0.18f), Q(0, 0.18f));
                g.AddQuadUp(Q(3.0f, -0.9f), Q(5.2f, 0.0f), Q(5.2f, 0.0f), Q(3.0f, 0.9f));
            }
            g.kind = kMatConcrete; g.SetColor(Color{ 110, 116, 126, 255 });
            const float ag = 150.0f;
            for (float l : { o0 - 0.5f, in + 0.6f }) bar(g, ag, ag - 0.35f, l - 0.18f, l + 0.18f, l - 0.18f, l + 0.18f, 0.0f, 8.2f, 0.0f, 8.2f);
            bar(g, ag, ag - 0.35f, o0 - 0.5f, in + 0.6f, o0 - 0.5f, in + 0.6f, 8.0f, 8.35f, 8.0f, 8.35f);
            g.SetColor(Color{ 18, 92, 72, 255 });
            bar(g, ag + 0.25f, ag, o0 + 1.6f, in - 1.6f, o0 + 1.6f, in - 1.6f, 6.2f, 8.9f, 6.2f, 8.9f);
            ArenaMeshBuilder& sm = day ? g : gn;
            sm.SetColor(Color{ 232, 240, 236, 255 });
            const float sa = ag + 0.30f, sm0 = in - kSlipWidth * 0.5f;
            const Vector3 inside = P(ag - 1.0f, sm0, 7.5f);
            sm.AddQuadOut(P(sa, sm0 - 0.2f, 6.6f), P(sa, sm0 + 0.2f, 6.6f), P(sa, sm0 + 0.2f, 7.7f), P(sa, sm0 - 0.2f, 7.7f), inside); // Arrow up
            sm.AddQuadOut(P(sa, sm0 - 0.7f, 7.6f), P(sa, sm0 + 0.7f, 7.6f), P(sa, sm0, 8.5f), P(sa, sm0, 8.5f), inside);
            for (float l : { -2.9f, 2.9f }) for (int k = 0; k < 3; ++k) {
                const float w = 1.0f - 0.22f * static_cast<float>(k), y = 8.2f - 0.6f * static_cast<float>(k);
                sm.AddQuadOut(P(sa, sm0 + l - w, y - 0.13f), P(sa, sm0 + l + w, y - 0.13f), P(sa, sm0 + l + w, y + 0.13f), P(sa, sm0 + l - w, y + 0.13f), inside);
            }
        }
    }

    // Every static solid (pillars, trench walls, parapets, quays)
    g.kind = kMatConcrete;
    for (const auto& s : staticSolids_) {
        if (s.hidden) continue;
        g.SetColor(s.minY < -4.0f ? Color{ 44, 50, 66, 255 } : (s.maxY > 20.0f ? Color{ 206, 110, 40, 255 } : pal.concrete));
        g.AddBox({ 0.5f * (s.minX + s.maxX), 0.5f * (s.minY + s.maxY), 0.5f * (s.minZ + s.maxZ) }, s.maxX - s.minX, s.maxY - s.minY, s.maxZ - s.minZ);
        if (s.minY < -2.9f && s.maxY > 0.9f && s.maxY < 1.0f) { // Quay of a canal: low, grey on grey, and water behind it
            const Vector3 mid{ 0.5f * (s.minX + s.maxX), 0.6f, 0.5f * (s.minZ + s.maxZ) };
            const float x0 = s.minX - 0.03f, x1 = s.maxX + 0.03f, z0 = s.minZ - 0.03f, z1 = s.maxZ + 0.03f, y0 = 0.22f, y1 = 0.90f;
            hazardFace({ x0, 0, z0 }, { x1, 0, z0 }, y0, y1, y0, y1, mid, x1 - x0 < 2.0f ? 0.4f : 1.5f);
            hazardFace({ x0, 0, z1 }, { x1, 0, z1 }, y0, y1, y0, y1, mid, x1 - x0 < 2.0f ? 0.4f : 1.5f);
            hazardFace({ x0, 0, z0 }, { x0, 0, z1 }, y0, y1, y0, y1, mid, z1 - z0 < 2.0f ? 0.4f : 1.5f);
            hazardFace({ x1, 0, z0 }, { x1, 0, z1 }, y0, y1, y0, y1, mid, z1 - z0 < 2.0f ? 0.4f : 1.5f);
        }
    }

    // Parapets of the tunnel accesses: hazard stripes on both sides, light coping and amber light line, so that the hole never reads as road
    {
        const float e0 = kDM.tunnelFlatHalf - 0.2f, e1 = kDM.tunnelTopCoord - 2.0f, wIn = kDM.tunnelHalfWidth, wOut = wIn + 1.2f;
        for (int axis = 0; axis < 2; ++axis) for (float e : { -1.0f, 1.0f }) {
            // l: along the wall, o: across it
            auto wall = [&](bool along, float l0, float l1, float o0, float o1, bool insideToo) {
                auto at = [&](float l, float y, float o) {
                    const float a = along ? l : o, c = along ? o : l;
                    return (axis == 0) ? Vector3{ e * a, y, c } : Vector3{ c, y, e * a };
                };
                const float mid = 0.5f * (o0 + o1);
                const int   n   = std::max(1, static_cast<int>((l1 - l0) / 1.5f));
                const float dl  = (l1 - l0) / static_cast<float>(n), y0 = 0.30f, y1 = 1.02f, lean = 0.45f * dl;
                g.kind = kMatConcrete;
                for (int side = insideToo ? 0 : 1; side < 2; ++side) {
                    const bool  far = std::fabs(o1) > std::fabs(o0);
                    const float o   = (side == 1) == far ? o1 + (o1 > mid ? 0.03f : -0.03f) : o0 + (o0 > mid ? 0.03f : -0.03f);
                    for (int i = 0; i < n; ++i) {
                        const float a = l0 + dl * static_cast<float>(i), b = a + dl;
                        g.SetColor((i & 1) ? Color{ 26, 26, 30, 255 } : Color{ 250, 196, 30, 255 });
                        g.AddQuadOut(at(a, y0, o), at(b, y0, o), at(std::min(b + lean, l1), y1, o), at(i == 0 ? a : a + lean, y1, o), at(a, 0.6f, mid));
                    }
                }
                auto bar = [&](ArenaMeshBuilder& m, float w, float yb, float h) {
                    const Vector3 a = at(l0, yb, mid - w), b = at(l1, yb + h, mid + w);
                    m.AddBox({ 0.5f * (a.x + b.x), yb + h * 0.5f, 0.5f * (a.z + b.z) }, std::fabs(b.x - a.x), h, std::fabs(b.z - a.z));
                };
                g.SetColor(Color{ 214, 210, 198, 255 });
                bar(g, 0.5f * std::fabs(o1 - o0) + 0.08f, 1.08f, 0.12f);
                gn.SetColor(Color{ 255, 168, 36, 255 });
                bar(gn, 0.11f, 1.19f, 0.09f);
            };
            for (float s : { -1.0f, 1.0f }) {
                wall(true, e0, e1, s * wIn, s * wOut, true);
                auto face = [&](float o) { return (axis == 0) ? Vector3{ e * (e1 + 0.03f), 0.0f, o } : Vector3{ o, 0.0f, e * (e1 + 0.03f) }; };
                const Vector3 c = face(s * 0.5f * (wIn + wOut));
                hazardFace(face(s * wIn), face(s * wOut), 0.10f, 1.06f, 0.10f, 1.06f, { c.x - (axis == 0 ? e : 0.0f), 0.6f, c.z - (axis == 0 ? 0.0f : e) }, 0.4f); // The end that faces the cars coming down
            }
            wall(false, -wOut, wOut, e0, e0 - 1.2f, true); // Above the mouth of the tunnel
        }
    }

    // Jump ramps, kickers and tunnel accesses with glowing edges
    for (const auto& rm : ramps_) {
        g.kind = rm.isJump ? kMatConcrete : kMatAsphalt;
        g.SetColor(rm.isJump ? Color{ 214, 150, 36, 255 } : pal.deck);
        g.AddSlabRamp(rm.startPos, rm.endPos, rm.halfWidth, (rm.isJump && rm.startPos.y < 1.0f) ? 0.35f : 1.0f);
        const Vector3 seg = Vector3Subtract(rm.endPos, rm.startPos);
        const float   len = std::hypot(seg.x, seg.z);
        const Vector3 lat{ seg.z / len, 0.0f, -seg.x / len };
        if (rm.isJump) { // Black chevrons
            g.SetColor(Color{ 30, 30, 34, 255 });
            for (float t = 0.12f; t < 0.95f; t += 0.22f) {
                for (float s : { -1.0f, 1.0f }) {
                    auto at = [&](float tt, float w) { Vector3 p = Vector3Add(Vector3Lerp(rm.startPos, rm.endPos, tt), Vector3Scale(lat, w * s)); p.y += 0.04f; return p; };
                    const float dt = 1.6f / len;
                    g.AddQuadUp(at(t, 0.0f), at(t - dt * 1.5f, rm.halfWidth * 0.8f), at(t - dt * 0.6f, rm.halfWidth * 0.8f), at(t + dt, 0.0f));
                }
            }
        }
        if (day) continue;
        gn.SetColor(rm.isJump ? Color{ 255, 210, 60, 255 } : Color{ 0, 228, 255, 230 });
        for (float s : { -1.0f, 1.0f }) {
            Vector3 off = Vector3Scale(lat, s * (rm.halfWidth - 0.3f));
            off.y = 0.06f;
            gn.AddSlabRamp(Vector3Add(rm.startPos, off), Vector3Add(rm.endPos, off), 0.22f, 0.05f);
        }
    }

    // Underground tunnels: floor, walls, ceiling, light strips
    const float tw = kDM.tunnelHalfWidth, tF = kDM.tunnelFlatHalf;
    for (int axis = 0; axis < 2; ++axis) {
        auto box = [&](float along, float y, float across, float len, float h, float w, ArenaMeshBuilder& mb) {
            if (axis == 0) mb.AddBox({ along, y, across }, len, h, w);
            else           mb.AddBox({ across, y, along }, w, h, len);
        };
        const float yT = kDM.tunnelY, ceilY = yT + kDM.tunnelClearance;
        g.kind = kMatAsphalt; g.SetColor(Color{ 30, 35, 48, 255 });
        box(0.0f, yT - 0.5f + static_cast<float>(axis) * 0.01f, 0.0f, tF * 2.0f, 1.0f, tw * 2.0f, g);
        g.kind = kMatConcrete; g.SetColor(Color{ 24, 28, 40, 255 });
        box(0.0f, ceilY + 0.3f, 0.0f, tF * 2.0f, 0.6f, tw * 2.0f, g);
        const float wl = tF - tw;
        for (int e = -1; e <= 1; e += 2) {
            for (int s = -1; s <= 1; s += 2) {
                const float fe = static_cast<float>(e), fs = static_cast<float>(s);
                g.SetColor(Color{ 48, 54, 72, 255 });
                box(fe * (tw + wl * 0.5f), 0.5f * (yT + ceilY), fs * (tw + 0.5f), wl, kDM.tunnelClearance, 1.0f, g);
                gn.SetColor(axis == 0 ? Color{ 40, 255, 180, 235 } : Color{ 255, 120, 40, 235 });
                box(fe * (tw + wl * 0.5f), yT + 3.4f, fs * (tw - 0.15f), wl, 0.28f, 0.2f, gn);
            }
            gn.SetColor(Color{ 210, 235, 255, 255 });
            for (float d = 22.0f; d < tF; d += 22.0f) box(static_cast<float>(e) * d, ceilY - 0.1f, 0.0f, 5.0f, 0.12f, 0.8f, gn);
        }
    }
}

// What surrounds the arena: city limit, distant skyline, harbour, beach, lanterns above the streets
// Light really thrown on the street by the shop windows and the neon signs: gathered from the meshes themselves
struct GlowSpot { float x, z, h; float r, g, b; float nx, nz; };

static void CollectGlow(const CityBuilding& b, const ArenaMeshBuilder& body, const ArenaMeshBuilder& neon, std::vector<GlowSpot>& out) {
    struct Sum { float x = 0, z = 0, h = 0, w = 0, r = 0, g = 0, b = 0, nx = 0, nz = 0; };
    std::unordered_map<int64_t, Sum> cells;
    auto take = [&](const ArenaMeshBuilder& m, bool shops) {
        for (size_t v = 0; v + 2 < m.verts.size() / 3; v += 3) {
            const float* p = &m.verts[v * 3];
            const unsigned char* c = &m.cols[v * 4];
            const float ny = m.norms[v * 3 + 1];
            if (shops && (c[3] != 102 || std::fabs(ny) > 0.4f)) continue;
            const float h = (p[1] + p[4] + p[7]) / 3.0f;
            if (h > 34.0f || h < -1.0f) continue;
            const Vector3 e0{ p[3] - p[0], p[4] - p[1], p[5] - p[2] }, e1{ p[6] - p[0], p[7] - p[1], p[8] - p[2] };
            const float area = 0.5f * Vector3Length(Vector3CrossProduct(e0, e1));
            if (area < 1e-4f) continue;
            const float lx = (p[0] + p[3] + p[6]) / 3.0f, lz = (p[2] + p[5] + p[8]) / 3.0f;
            const Vector2 n = b.DirToWorld(m.norms[v * 3], m.norms[v * 3 + 2]);
            const Vector3 w = b.PointToWorld(lx, h, lz);
            const float k = area * (shops ? 0.34f : 1.35f) / (1.0f + h * h / 60.0f);
            const float warm = 0.5f + 0.5f * std::sin(std::floor(lx * 0.12f) * 12.9f + std::floor(lz * 0.12f) * 78.2f + static_cast<float>(b.seed % 91u));
            const float cr = shops ? 1.0f : static_cast<float>(c[0]) / 255.0f, cg = shops ? 0.80f + 0.10f * warm : static_cast<float>(c[1]) / 255.0f, cb = shops ? 0.56f + 0.38f * warm : static_cast<float>(c[2]) / 255.0f;
            Sum& s = cells[(static_cast<int64_t>(std::floor(w.x / 2.0f)) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(static_cast<int>(std::floor(w.z / 2.0f)) * 64 + static_cast<int>(h / 5.0f)))];
            s.x += w.x * k; s.z += w.z * k; s.h += h * k; s.w += k; s.r += cr * k; s.g += cg * k; s.b += cb * k; s.nx += n.x * k; s.nz += n.y * k;
        }
    };
    take(body, true);
    take(neon, false);
    for (const auto& [key, s] : cells) if (s.w > 0.02f) out.push_back({ s.x / s.w, s.z / s.w, s.h / s.w, s.r, s.g, s.b, s.nx / s.w, s.nz / s.w });
}

void CityArena::BuildGlowMap(const std::vector<GlowSpot>& spots) {
    const int   N = 1024;
    const float E = kGlowHalf, px = 2.0f * E / static_cast<float>(N);
    std::vector<float> acc(static_cast<size_t>(N * N * 3), 0.0f);
    for (const GlowSpot& s : spots) {
        const float r = 8.0f + 0.60f * s.h, ln = std::hypot(s.nx, s.nz), norm = 3.4f / (r * r * 0.35f + 6.0f);
        const float cx = s.x + s.nx * 1.2f, cz = s.z + s.nz * 1.2f;
        const int x0 = std::max(0, static_cast<int>((cx - r + E) / px)), x1 = std::min(N - 1, static_cast<int>((cx + r + E) / px));
        const int z0 = std::max(0, static_cast<int>((cz - r + E) / px)), z1 = std::min(N - 1, static_cast<int>((cz + r + E) / px));
        for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) {
            const float wx = -E + (static_cast<float>(x) + 0.5f) * px, wz = -E + (static_cast<float>(z) + 0.5f) * px, dx = wx - cx, dz = wz - cz, d = (dx * dx + dz * dz) / (r * r);
            if (d >= 1.0f) continue;
            float k = (1.0f - d) * (1.0f - d) * norm;
            if (ln > 0.5f) k *= std::clamp(((wx - s.x) * s.nx + (wz - s.z) * s.nz) / ln + 0.6f, 0.0f, 1.0f); // Nothing goes through the facade
            float* a = &acc[static_cast<size_t>((z * N + x) * 3)];
            a[0] += s.r * k; a[1] += s.g * k; a[2] += s.b * k;
        }
    }
    float lo = 1e9f, hi = -1e9f;
    std::vector<float> ground(static_cast<size_t>(129 * 129));
    for (int z = 0; z <= 128; ++z) for (int x = 0; x <= 128; ++x) { const float y = TerrainY(-E + 2.0f * E * static_cast<float>(x) / 128.0f, -E + 2.0f * E * static_cast<float>(z) / 128.0f); ground[static_cast<size_t>(z * 129 + x)] = y; lo = std::min(lo, y); hi = std::max(hi, y); }
    hi = std::max(hi, lo + 1.0f);
    std::vector<unsigned char> img(static_cast<size_t>(N * N * 4));
    for (int z = 0; z < N; ++z) for (int x = 0; x < N; ++x) {
        const float* a = &acc[static_cast<size_t>((z * N + x) * 3)];
        unsigned char* o = &img[static_cast<size_t>((z * N + x) * 4)];
        for (int c = 0; c < 3; ++c) { const float v = a[c] * 1.0f, t = v / (1.0f + 0.35f * v); o[c] = static_cast<unsigned char>(std::clamp(std::sqrt(t / 2.86f) * 255.0f, 0.0f, 255.0f)); }
        const float gx = static_cast<float>(x) / static_cast<float>(N) * 128.0f, gz = static_cast<float>(z) / static_cast<float>(N) * 128.0f;
        const int ix = static_cast<int>(gx), iz = static_cast<int>(gz);
        const float fx = gx - static_cast<float>(ix), fz = gz - static_cast<float>(iz), *g = &ground[static_cast<size_t>(iz * 129 + ix)];
        const float y = (g[0] * (1 - fx) + g[1] * fx) * (1 - fz) + (g[129] * (1 - fx) + g[130] * fx) * fz;
        o[3] = static_cast<unsigned char>(std::clamp((y - lo) / (hi - lo) * 255.0f, 0.0f, 255.0f));
    }
    glowLow_ = lo; glowRange_ = hi - lo;
    bg::OnGpu([&] {
        Image im{ img.data(), N, N, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
        glowTex_ = LoadTextureFromImage(im);
        SetTextureFilter(glowTex_, TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(glowTex_, TEXTURE_WRAP_CLAMP);
    });
}

void CityArena::BuildScenery(ArenaMeshBuilder& g, ArenaMeshBuilder& gn) const {
    const bool neon = (city_ == DmCity::Neon || city_ == DmCity::TestGrid), miami = (city_ == DmCity::Miami), hongKong = (city_ == DmCity::HongKong);
    auto seaSide = [&](float u, float v) { return (miami && u > kDM.arenaHalfExtent - 70.0f && u >= std::fabs(v) - 30.0f) || (hongKong && v > kDM.arenaHalfExtent - 70.0f && v >= std::fabs(u) - 30.0f); };
    g.kind = kMatConcrete;

    {
        const std::vector<Station> st = StationsOf(LimitLoop(8.0f));
        for (size_t i = 0; i < st.size(); ++i) {
            const Station &p = st[i], &q = st[(i + 1) % st.size()];
            if (std::hypot(p.u - q.u, p.v - q.v) < 0.01f) continue;
            if (seaSide(p.u, p.v)) {
                if (hongKong) { // Quay with its bollards
                    g.SetColor(Color{ 196, 160, 50, 255 });
                    Strip(g, p, q, 0.0f, 0.7f, -3.0f, 0.55f);
                    if (i % 2 == 0) g.AddCylinder({ p.u + p.nu * 1.6f, 0.0f, p.v + p.nv * 1.6f }, 0.4f, 0.8f, 8);
                }
                continue;
            }
            if (neon) {
                g.SetColor(Color{ 46, 54, 74, 255 });
                Strip(g, p, q, 0.0f, 3.0f, 0.0f, 8.0f);
                for (float y : { 2.0f, 5.2f, 8.2f }) {
                    gn.SetColor(y > 8.0f ? Color{ 0, 238, 255, 220 } : Color{ 120, 60, 255, 170 });
                    Strip(gn, p, q, -0.12f, 0.3f, y - 0.2f, y + 0.2f);
                }
            } else {
                g.SetColor(miami ? Color{ 208, 198, 182, 255 } : Color{ 78, 78, 76, 255 });
                const float h = miami ? 3.0f : 6.0f + 2.5f * std::sin(static_cast<float>(i) * 0.7f);
                Strip(g, p, q, 0.0f, 1.2f, 0.0f, h);
                if (miami) { g.SetColor(Color{ 236, 150, 130, 255 }); Strip(g, p, q, -0.1f, 1.3f, 2.7f, 3.0f); }
                g.kind = kMatGrass; g.SetColor(miami ? Color{ 58, 104, 46, 255 } : Color{ 28, 50, 36, 255 }); // Hedge
                Strip(g, p, q, 1.2f, 7.0f, 0.0f, h + 1.2f + 0.8f * std::sin(static_cast<float>(i) * 2.1f));
                g.kind = kMatConcrete;
            }
        }
    }

    // Distant buildings (scenery only, out of reach)
    {
        static const Color kSkyNeon[4] = { Color{ 0, 220, 255, 255 }, Color{ 255, 42, 180, 255 }, Color{ 255, 170, 40, 255 }, Color{ 150, 80, 255, 255 } };
        static const Color kPastel[5]  = { Color{ 222, 214, 200, 255 }, Color{ 226, 186, 176, 255 }, Color{ 176, 206, 206, 255 }, Color{ 232, 212, 160, 255 }, Color{ 206, 208, 214, 255 } };
        uint32_t sr = seed_ * 2246822519u + 0x5C1F1A7Eu;
        if (sr == 0u) sr = 1u;
        auto tower = [&](float cu, float cv, float w, float dep, float h, float nu, float nv) {
            const float tu = -nv, tv = nu; // Along the limit
            static const Color kFarNeon[5] = { Color{ 92, 100, 112, 255 }, Color{ 128, 118, 106, 255 }, Color{ 70, 82, 100, 255 }, Color{ 118, 88, 74, 255 }, Color{ 104, 108, 110, 255 } };
            static const Color kFarHk[5]   = { Color{ 162, 150, 138, 255 }, Color{ 140, 150, 154, 255 }, Color{ 170, 146, 132, 255 }, Color{ 134, 148, 142, 255 }, Color{ 96, 112, 128, 255 } };
            const uint32_t pick = RngNext(sr);
            const Color body = miami ? kPastel[pick % 5u] : (hongKong ? kFarHk[pick % 5u] : kFarNeon[pick % 5u]);
            auto at = [&](float a, float o, float y) { return Vector3{ cu + tu * a + nu * o, y, cv + tv * a + nv * o }; };
            auto block = [&](float hw, float hd, float y0, float y1, float a0 = 0.0f, float o0 = 0.0f) {
                Prism(g, { at(a0 - hw, o0 - hd, y0), at(a0 + hw, o0 - hd, y0), at(a0 + hw, o0 - hd, y1), at(a0 - hw, o0 - hd, y1) },
                         { at(a0 - hw, o0 + hd, y0), at(a0 + hw, o0 + hd, y0), at(a0 + hw, o0 + hd, y1), at(a0 - hw, o0 + hd, y1) });
            };
            const int   shape = static_cast<int>((pick >> 8) % 4u);
            const float hw = w * 0.5f, hd = dep * 0.5f;
            g.kind = kMatFar; g.SetColor(body);
            if (shape == 0)      { block(hw, hd, -4.0f, h * 0.55f); block(hw * 0.78f, hd * 0.78f, h * 0.55f, h * 0.84f); block(hw * 0.52f, hd * 0.52f, h * 0.84f, h); }      // Set back
            else if (shape == 1) { block(hw, hd * 0.62f, -4.0f, h); block(hw * 0.62f, hd, -4.0f, h + 1.5f); }                                                              // Cross
            else if (shape == 2) { block(hw * 1.1f, hd * 1.1f, -4.0f, h * 0.18f); block(hw * 0.86f, hd * 0.86f, h * 0.18f, h); }                                             // On its base
            else                   block(hw, hd, -4.0f, h);
            g.kind = kMatConcrete; g.SetColor(Color{ static_cast<unsigned char>(body.r * 0.6f), static_cast<unsigned char>(body.g * 0.6f), static_cast<unsigned char>(body.b * 0.6f), 255 });
            block(hw * 0.30f, hd * 0.30f, h, h + 3.6f, hw * 0.15f);
            block(0.22f, 0.22f, h, h + 9.0f + static_cast<float>((pick >> 12) % 9u), -hw * 0.2f);
            const Color tint = kSkyNeon[RngNext(sr) % 4u];
            auto pane = [&](ArenaMeshBuilder& m, float a, float y, float ha, float hy, Color c) {
                m.SetColor(c);
                const float o = -dep * 0.55f - 0.3f;
                m.AddQuadOut(at(a - ha, o, y - hy), at(a + ha, o, y - hy), at(a + ha, o, y + hy), at(a - ha, o, y + hy), { cu, y, cv });
            };
            if (!miami && shape == 3 && Rng01(sr) < 0.45f) pane(gn, 0.0f, h - 2.0f, w * 0.42f, 0.7f, tint);
            if (!miami && shape == 3 && Rng01(sr) < 0.30f) pane(gn, w * 0.28f, h * 0.55f, 1.6f, h * 0.18f, tint);
        };
        const std::vector<Station> st = StationsOf(LimitLoop(34.0f));
        std::vector<Vector2> taken;
        for (int row = 0; row < 2; ++row) {
            for (const Station& s : st) {
                const float w = RngRange(sr, 20.0f, 32.0f), dep = RngRange(sr, 16.0f, 26.0f), off = (row == 0 ? 26.0f : 72.0f) + RngRange(sr, 0.0f, 18.0f);
                const float h = miami ? RngRange(sr, 12.0f, 62.0f) : (hongKong ? RngRange(sr, 60.0f, 150.0f) : RngRange(sr, 38.0f, 128.0f));
                if (seaSide(s.u, s.v)) continue;
                const Vector2 at{ s.u + s.nu * off, s.v + s.nv * off };
                if (LimitDist(at.x, at.y) < 0.6f * w + 6.0f) continue; // Would stand in the city, on the other side of a bay
                if (std::any_of(taken.begin(), taken.end(), [&](Vector2 o) { return Vector2Distance(o, at) < 24.0f; })) continue;
                taken.push_back(at);
                tower(at.x, at.y, w, dep, h, s.nu, s.nv);
            }
        }
        if (hongKong) { // The other bank of the harbour
            for (float u = -760.0f; u < 760.0f; u += RngRange(sr, 26.0f, 40.0f)) tower(u, 980.0f + RngRange(sr, 0.0f, 60.0f), RngRange(sr, 20.0f, 32.0f), 20.0f, RngRange(sr, 40.0f, 190.0f), 0.0f, 1.0f);
        }
    }

    if (hongKong) {
        // Gantry cranes and a container ship along the quay
        static const Color kBox[6] = { Color{ 176, 52, 44, 255 }, Color{ 36, 92, 150, 255 }, Color{ 38, 124, 92, 255 }, Color{ 206, 138, 40, 255 }, Color{ 150, 154, 160, 255 }, Color{ 112, 62, 122, 255 } };
        for (float u : { -260.0f, -20.0f, 220.0f }) {
            g.SetColor(Color{ 206, 110, 40, 255 });
            for (float o : { -11.0f, 11.0f }) {
                g.AddBox({ u + o, 30.5f, 535.0f }, 1.3f, 2.0f, 92.0f);
                g.AddBox({ u + o, 14.0f, 515.0f }, 1.0f, 1.2f, 30.0f);
                g.AddSlabRamp({ u + o, 46.0f, 530.0f }, { u + o, 31.0f, 578.0f }, 0.35f, 0.5f);
                g.AddBox({ u + o, 38.0f, 530.0f }, 1.2f, 16.0f, 1.2f);
            }
            for (float v : { 500.0f, 530.0f, 579.0f }) g.AddBox({ u, 30.5f, v }, 23.0f, 1.6f, 1.4f);
            g.AddBox({ u, 28.4f, 556.0f }, 5.0f, 2.2f, 4.0f);
            g.AddBox({ u, 22.0f, 556.0f }, 0.2f, 11.0f, 0.2f);
            g.SetColor(kBox[static_cast<int>(u + 260.0f) / 240 % 6]);
            g.AddBox({ u, 15.4f, 556.0f }, 12.2f, 2.6f, 2.44f);
            gn.SetColor(Color{ 255, 236, 190, 255 });
            for (float o : { -8.0f, 0.0f, 8.0f }) gn.AddBox({ u + o, 29.5f, 512.0f }, 1.6f, 0.3f, 1.0f);
            gn.SetColor(Color{ 255, 40, 36, 255 });
            gn.AddOctahedron({ u - 11.0f, 47.0f, 530.0f }, 0.6f, 0.7f);
        }
        uint32_t sr = seed_ | 1u;
        const float sv = 572.0f;
        g.SetColor(Color{ 46, 60, 84, 255 });
        Prism(g, { { -170.0f, -3.0f, sv - 13.0f }, { -170.0f, -3.0f, sv + 13.0f }, { -176.0f, 9.0f, sv + 15.0f }, { -176.0f, 9.0f, sv - 15.0f } },
                 { { 130.0f, -3.0f, sv - 1.0f }, { 130.0f, -3.0f, sv + 1.0f }, { 146.0f, 11.0f, sv + 1.5f }, { 146.0f, 11.0f, sv - 1.5f } });
        for (float u = -120.0f; u < 86.0f; u += 13.2f) {
            const float wide = 13.0f * std::clamp((140.0f - u) / 110.0f, 0.25f, 1.0f);
            for (float o = -wide + 1.4f; o < wide - 1.0f; o += 2.6f) {
                const int n = 1 + static_cast<int>(RngNext(sr) % 4u);
                for (int k = 0; k < n; ++k) { g.SetColor(kBox[RngNext(sr) % 6u]); g.AddBox({ u, 10.4f + 2.6f * static_cast<float>(k), sv + o }, 12.2f, 2.55f, 2.44f); }
            }
        }
        g.SetColor(Color{ 214, 214, 208, 255 });
        g.AddBox({ -152.0f, 18.0f, sv }, 14.0f, 20.0f, 24.0f);
        gn.SetColor(Color{ 255, 226, 170, 255 });
        for (float y : { 14.0f, 18.0f, 22.0f, 26.0f }) for (float o = -10.0f; o < 11.0f; o += 4.0f) gn.AddBox({ -144.8f, y, sv + o }, 0.2f, 1.0f, 1.8f);
    }
    uint32_t br = seed_ | 1u;
    auto boat = [&](float u, float v, float yaw, float len) {
        const float c = std::cos(yaw), s = std::sin(yaw);
        auto at = [&](float a, float y, float b) { return Vector3{ u + a * s + b * c, kWaterY + y, v + a * c - b * s }; };
        const float w = len * 0.17f;
        g.SetColor(Color{ 240, 240, 236, 255 });
        Prism(g, { at(-len * 0.5f, -0.6f, -w * 0.7f), at(-len * 0.5f, -0.6f, w * 0.7f), at(-len * 0.5f, 0.9f, w), at(-len * 0.5f, 0.9f, -w) },
                 { at(len * 0.18f, -0.6f, -w * 0.6f), at(len * 0.18f, -0.6f, w * 0.6f), at(len * 0.18f, 1.0f, w), at(len * 0.18f, 1.0f, -w) });
        Prism(g, { at(len * 0.18f, -0.6f, -w * 0.6f), at(len * 0.18f, -0.6f, w * 0.6f), at(len * 0.18f, 1.0f, w), at(len * 0.18f, 1.0f, -w) },
                 { at(len * 0.46f, -0.1f, -0.05f), at(len * 0.46f, -0.1f, 0.05f), at(len * 0.52f, 1.3f, 0.05f), at(len * 0.52f, 1.3f, -0.05f) });
        g.SetColor(Color{ 50, 74, 96, 255 });
        Prism(g, { at(-len * 0.20f, 0.95f, -w * 0.7f), at(-len * 0.20f, 0.95f, w * 0.7f), at(-len * 0.18f, 2.2f, w * 0.6f), at(-len * 0.18f, 2.2f, -w * 0.6f) },
                 { at(len * 0.16f, 0.95f, -w * 0.6f), at(len * 0.16f, 0.95f, w * 0.6f), at(len * 0.04f, 2.2f, w * 0.5f), at(len * 0.04f, 2.2f, -w * 0.5f) });
    };
    g.kind = kMatConcrete;
    for (const Canal& cn : canals_) {
        for (float a = cn.lo + 14.0f; a < cn.hi - 20.0f; a += RngRange(br, 24.0f, 46.0f)) {
            const float lat = cn.c + ((RngNext(br) & 1u) ? 5.3f : -5.3f), cell = std::fabs(std::remainder(a - AvenueCenterCoord(0), kDM.blockSize));
            if (cell < 24.0f) continue;
            if (cn.alongU) boat(a, lat, PI * 0.5f, RngRange(br, 7.0f, 11.0f)); else boat(lat, a, 0.0f, RngRange(br, 7.0f, 11.0f));
        }
    }
    if (miami) {
        // Life guard huts, moored boats and foam where the waves break
        g.kind = kMatConcrete;
        static const Color kHut[4] = { Color{ 236, 120, 140, 255 }, Color{ 90, 190, 196, 255 }, Color{ 246, 206, 96, 255 }, Color{ 150, 190, 110, 255 } };
        int k = 0;
        for (float v : { -400.0f, -120.0f, 30.0f, 190.0f, 440.0f }) {
            const Color c = kHut[k++ % 4];
            g.SetColor(Color{ 238, 232, 220, 255 });
            for (float ou : { -1.8f, 1.8f }) for (float ov : { -1.8f, 1.8f }) g.AddBox({ 545.0f + ou, 1.4f, v + ov }, 0.25f, 3.0f, 0.25f);
            g.AddBox({ 545.0f, 2.8f, v }, 6.0f, 0.25f, 6.0f);
            g.SetColor(c);
            g.AddBox({ 545.0f, 4.3f, v }, 4.0f, 2.8f, 4.0f);
            g.SetColor(Color{ 250, 246, 236, 255 });
            g.AddPyramid({ 545.0f, 5.7f, v }, 3.1f, 3.1f, 1.5f);
        }
        for (int i = 0; i < 14; ++i) boat(RngRange(br, 620.0f, 900.0f), RngRange(br, -560.0f, 560.0f), RngRange(br, 0.0f, 6.0f), RngRange(br, 9.0f, 22.0f));
        g.kind = kMatSand;
        for (float v = -560.0f; v < 560.0f; v += 6.0f) {
            g.SetColor(Color{ 244, 246, 244, 255 });
            auto edge = [](float x) { return 549.0f + 1.4f * std::sin(x * 0.11f) + 0.8f * std::sin(x * 0.31f); };
            const float e0 = edge(v), e1 = edge(v + 6.0f);
            g.AddQuadUp({ e0, -1.05f, v }, { e0 + 1.1f, -1.05f, v }, { e1 + 1.1f, -1.05f, v + 6.0f }, { e1, -1.05f, v + 6.0f });
        }
    }

    // Garlands of lanterns strung across the streets, well above the cars
    if (!miami) {
        g.kind = kMatConcrete;
        uint32_t lr = seed_ ^ 0x1A27E125u;
        if (lr == 0u) lr = 1u;
        static const Color kLantern[4] = { Color{ 255, 116, 60, 255 }, Color{ 255, 190, 96, 255 }, Color{ 255, 72, 130, 255 }, Color{ 90, 220, 255, 255 } };
        for (int a = 0; a < 8; ++a) {
            for (int k = 1; k < kDM.gridBlocks - 1; ++k) {
                for (int axis = 0; axis < 2; ++axis) {
                    const float av = AvenueCenterCoord(a), al = BlockCenterCoord(k) + RngRange(lr, -26.0f, 26.0f), roll = Rng01(lr);
                    const Color lc = hongKong ? Color{ 255, 70, 44, 255 } : kLantern[RngNext(lr) % 4u];
                    const float u = axis ? al : av, v = axis ? av : al;
                    if (roll > (hongKong ? 0.60f : 0.42f) || OnRingDeck(u, v, 16.0f) || OnSlipRoad(u, v, 14.0f) || SurfaceAt(u, v) != Surface::Asphalt) continue;
                    if (InTrench(u, v, 4.0f) || EvalPlanSurface(u, v, 0.0f).y > 0.1f || LimitDist(u, v) > -20.0f) continue;
                    auto at = [&](float t) { // Hanging cable, 14 m on each side
                        const float w = -14.0f + 28.0f * t, y = 11.6f - 2.6f * 4.0f * t * (1.0f - t);
                        return axis ? Vector3{ al, y, av + w } : Vector3{ av + w, y, al };
                    };
                    g.SetColor(Color{ 34, 36, 46, 255 });
                    for (int s = 0; s < 10; ++s) g.AddSlabRamp(at(static_cast<float>(s) / 10.0f), at(static_cast<float>(s + 1) / 10.0f), 0.04f, 0.07f);
                    for (float e : { 0.0f, 1.0f }) { const Vector3 p = at(e); g.AddBox({ p.x, p.y * 0.5f, p.z }, 0.22f, p.y, 0.22f); }
                    gn.SetColor(lc);
                    for (int s = 1; s < 10; ++s) { Vector3 p = at(static_cast<float>(s) / 10.0f); p.y -= 0.55f; gn.AddOctahedron(p, hongKong ? 0.42f : 0.30f, hongKong ? 0.46f : 0.42f); }
                }
            }
        }
    }
}

void CityArena::BuildWater(ArenaMeshBuilder& w) const {
    w.SetColor(WHITE);
    auto sheet = [&](float u0, float u1, float v0, float v1, float step) {
        for (float u = u0; u < u1 - 0.01f; u += step) {
            for (float v = v0; v < v1 - 0.01f; v += step) {
                const float a = std::min(u + step, u1), b = std::min(v + step, v1);
                w.AddQuadUp({ u, kWaterY, v }, { a, kWaterY, v }, { a, kWaterY, b }, { u, kWaterY, b });
            }
        }
    };
    for (const Canal& c : canals_) {
        if (c.alongU) sheet(c.lo, c.hi > kDM.arenaHalfExtent ? c.hi + 6.0f : c.hi, c.c - kCanalHalf, c.c + kCanalHalf, 8.0f);
        else          sheet(c.c - kCanalHalf, c.c + kCanalHalf, c.lo, c.hi, 8.0f);
    }
    if (city_ == DmCity::Miami)    { sheet(546.0f, 702.0f, -900.0f, 900.0f, 52.0f); sheet(702.0f, 2300.0f, -2000.0f, 2000.0f, 400.0f); }
    if (city_ == DmCity::HongKong) sheet(-900.0f, 900.0f, 541.0f, 1100.0f, 60.0f);
}

bool CityArena::BuildGPU(Shader lightingShader) {
    bg::OnMain([&] { Unload(); });

    // 1. Ground, roads and surroundings
    {
        ArenaMeshBuilder g, gn, w; // gn: emissive strips (turned off during the Blackout)
        LoadTick("Trace des rues", 0.05f);
        BuildGroundTiles(g, gn);
        BuildRoadMeshes(g, gn);
        LoadTick("Trace des rues", 0.10f);
        BuildScenery(g, gn);
        if (bg::Cancelled()) return false;
        BuildWater(w);
        WarpMesh(g, 12.0f);
        WarpMesh(gn, 12.0f);
        WarpMesh(w, 60.0f);
        groundModel_     = gfx::Upload(g.Pack(gfx::Uv::Keep, 48.0f, false)); // By squares: only those in the view are drawn
        groundNeonModel_ = gfx::Upload(gn.Pack(gfx::Uv::None, 96.0f, false));
        waterModel_      = gfx::Upload(w.Pack(gfx::Uv::Keep, 0.0f, false));
    }
    // 2. One detailed mesh per building (architecture, shops, balconies, rooftops and signs all differ)
    bldgBody_.assign(buildings_.size(), gfx::CityMesh{});
    bldgNeon_.assign(buildings_.size(), gfx::CityMesh{});
    bldgBodyFar_.assign(buildings_.size(), gfx::CityMesh{});
    bldgNeonFar_.assign(buildings_.size(), gfx::CityMesh{});
    screens_.clear();
    // The meshes are computed by several threads; this one sends them to the graphics card, in order
    struct Built { gfx::Packed bb, bn, fb, fn; std::vector<CityScreen> screens, already; std::vector<GlowSpot> glow; };
    std::vector<GlowSpot> glow;
    const size_t               count = buildings_.size(), ahead = 96;
    std::vector<std::unique_ptr<Built>> built(count);
    std::atomic<size_t>        next{ 0 };
    size_t                     sent = 0;
    std::mutex                 lock;
    std::condition_variable    ready, room;
    std::vector<std::thread>   workers;
    const bool                 behind = bg::InWorker(); // The menu keeps one more core for itself
    const unsigned int         cores = std::clamp(std::thread::hardware_concurrency(), behind ? 3u : 2u, 9u) - (behind ? 2u : 1u);
    for (unsigned int w = 0; w < cores; ++w) workers.emplace_back([&]() {
        if (behind) bg::Enter();
        ArenaMeshBuilder bb, bn, fb, fn; // Kept from one building to the next: their memory too
        for (size_t i = next++; i < count; i = next++) {
            { std::unique_lock<std::mutex> l(lock); room.wait(l, [&]() { return i < sent + ahead; }); } // Not too far ahead: memory
            auto b = std::make_unique<Built>();
            for (ArenaMeshBuilder* m : { &bb, &bn, &fb, &fn }) { m->verts.clear(); m->norms.clear(); m->uvs.clear(); m->cols.clear(); }
            BuildCityBuildingMesh(*this, buildings_[i], static_cast<int>(i), bb, bn, b->screens);
            BuildCityBuildingMesh(*this, buildings_[i], static_cast<int>(i), fb, fn, b->already, true); // The screens are the same ones
            CollectGlow(buildings_[i], bb, bn, b->glow);
            b->bb = bb.Pack(gfx::Uv::WallsOnly, 0.0f, true); b->bn = bn.Pack(gfx::Uv::None, 0.0f, true);
            b->fb = fb.Pack(gfx::Uv::WallsOnly, 0.0f, true); b->fn = fn.Pack(gfx::Uv::None, 0.0f, true);
            { std::lock_guard<std::mutex> l(lock); built[i] = std::move(b); }
            ready.notify_one();
        }
    });
    size_t vertices = 0, bytes = 0;
    for (size_t i = 0; i < count; ++i) {
        std::unique_ptr<Built> b;
        if (bg::Cancelled()) { // Nobody wants this city any more: the threads finish what they hold
            { std::lock_guard<std::mutex> l(lock); next = count; sent = count; }
            room.notify_all();
            for (std::thread& w : workers) w.join();
            return false;
        }
        { std::unique_lock<std::mutex> l(lock); ready.wait(l, [&]() { return built[i] != nullptr; }); b = std::move(built[i]); sent = i + 1; }
        room.notify_all();
        auto send = [&] {
            bldgBody_[i]    = gfx::Upload(b->bb, true);
            bldgNeon_[i]    = gfx::Upload(b->bn, true);
            bldgBodyFar_[i] = gfx::Upload(b->fb, true);
            bldgNeonFar_[i] = gfx::Upload(b->fn, true);
        };
        if (bg::HasContext()) send(); else bg::OnMain(send);
        for (const gfx::Packed* m : { &b->bb, &b->bn, &b->fb, &b->fn }) vertices += m->v.size();
        for (const gfx::CityMesh* m : { &bldgBody_[i], &bldgNeon_[i], &bldgBodyFar_[i], &bldgNeonFar_[i] }) bytes += m->bytes;
        screens_.insert(screens_.end(), b->screens.begin(), b->screens.end());
        glow.insert(glow.end(), b->glow.begin(), b->glow.end());
        if ((i & 7u) == 0u) LoadTick("Construction des immeubles", 0.18f + 0.70f * static_cast<float>(i) / static_cast<float>(count));
    }
    for (std::thread& w : workers) w.join();
    for (size_t at = 0; at < count; at += 40) bg::OnMain([&] {
        for (size_t i = at; i < std::min(count, at + 40); ++i) for (gfx::CityMesh* m : { &bldgBody_[i], &bldgNeon_[i], &bldgBodyFar_[i], &bldgNeonFar_[i] }) gfx::Attach(*m);
    });
    LoadTick("Eclairage des rues", 0.90f);
    BuildGlowMap(glow);
    LoadTick("Mobilier et passants", 0.94f);
    TraceLog(LOG_INFO, "[LOAD] %d immeubles, %.1f millions de sommets, %.0f Mo", static_cast<int>(count), static_cast<double>(vertices) * 1e-6, static_cast<double>(bytes) / 1048576.0);
    for (int k = 0; k < kDecorKindCount; ++k) {
        for (bool distant : { false, true }) {
        ArenaMeshBuilder d;
        d.coarse = distant;
        BuildStreetPropMesh(static_cast<CityLightPropKind>(kFirstDecorKind + k), d);
        if (city_ != DmCity::Miami) for (size_t v = 0; v + 3 < d.cols.size(); v += 4) { // Purple leaves: green in Hong Kong, softer cherry trees in Neon City
            unsigned char* c = &d.cols[v];
            if (c[0] < c[1] * 1.35f || c[2] < c[1] * 1.25f) continue;
            const float l = (c[0] + c[1] + c[2]) / 3.0f, g[3] = { 0.62f, 1.05f, 0.46f }, p[3] = { 1.32f, 0.86f, 1.02f };
            for (int q = 0; q < 3; ++q) c[q] = static_cast<unsigned char>(std::min(255.0f, l * (city_ == DmCity::HongKong ? g[q] : p[q])));
        }
        (distant ? decorFar_ : decorModels_)[k] = d.BuildModel();
        }
    }
    {
        ArenaMeshBuilder sc;
        BuildSkyCarMesh(sc);
        skyCarModel_ = sc.BuildModel();
    }
    // 4. Explosive Props (Fuel Tanker, Gas Pump, High-Voltage Transformer)
    {
        ArenaMeshBuilder t, gp, tr, fl;
        BuildFuelTankMesh(t);    propTankerModel_ = t.BuildModel();
        BuildFuelDrumsMesh(gp);  propPumpModel_ = gp.BuildModel();
        BuildTransformerMesh(tr);
        for (int k = 0; k < kCarBitModels; ++k) { ArenaMeshBuilder b; BuildCarBitMesh(k, b); carBitModels_[k] = b.BuildModel(); }
        for (int k = 0; k < kRuinModels; ++k)   { ArenaMeshBuilder b; BuildRuinMesh(k, b);   ruinModels_[k] = b.BuildModel(); }
        BuildBrokenFloorMesh(fl); floorModel_ = fl.BuildModel();
        for (int k = 0; k < kPersonParts; ++k) { ArenaMeshBuilder b; BuildPersonMesh(k, b); personModels_[k] = b.BuildModel(); }
        HangStreetCables();
        for (int k = 0; k < kCableSizes; ++k) for (int l = 0; l < 2; ++l) {
            if (std::none_of(cables_.begin(), cables_.end(), [&](const StreetCable& c) { return c.size == k; })) continue;
            ArenaMeshBuilder b; BuildStreetCableMesh(10.0f + 2.0f * static_cast<float>(k), city_ == DmCity::HongKong, l == 1, b); cableModels_[l][k] = b.BuildModel();
        }
        propTransModel_ = tr.BuildModel();
    }

    // Cranes (local axes of their building, so that they fall with it), wrecking ball and mad tanker
    for (const auto& c : cranes_) {
        ArenaMeshBuilder m;
        const CityBuilding& home = buildings_[static_cast<size_t>(c.buildingIdx)];
        const Vector2 b = home.ToLocal(c.ball.x, c.ball.z);
        const float   y0 = home.height, top = y0 + c.mastH, l = std::max(1.0f, std::hypot(b.x, b.y)), dx = b.x / l, dz = b.y / l;
        auto bar = [&](Vector3 p, Vector3 q, float w) {
            const Vector3 d = Vector3Normalize(Vector3Subtract(q, p));
            const Vector3 u = Vector3Scale(Vector3Normalize(Vector3CrossProduct(d, std::fabs(d.y) > 0.9f ? Vector3{ 1, 0, 0 } : Vector3{ 0, 1, 0 })), w * 0.5f);
            const Vector3 v = Vector3Scale(Vector3Normalize(Vector3CrossProduct(d, u)), w * 0.5f), mid = Vector3Scale(Vector3Add(p, q), 0.5f);
            Vector3 a[4], e[4];
            for (int k = 0; k < 4; ++k) {
                const Vector3 o = Vector3Add(Vector3Scale(u, (k == 0 || k == 3) ? 1.0f : -1.0f), Vector3Scale(v, k < 2 ? 1.0f : -1.0f));
                a[k] = Vector3Add(p, o); e[k] = Vector3Add(q, o);
            }
            for (int k = 0; k < 4; ++k) m.AddQuadOut(a[k], a[(k + 1) % 4], e[(k + 1) % 4], e[k], mid);
        };
        auto at = [&](float along, float side, float y) { return Vector3{ dx * along - dz * side, y, dz * along + dx * side }; };
        m.SetColor(Color{ 236, 176, 34, 255 });
        for (float s : { -1.0f, 1.0f }) for (float a : { -1.0f, 1.0f }) bar(at(a, s, y0 - 0.5f), at(a, s, top), 0.26f);
        for (float y = y0; y < top - 0.5f; y += 2.0f) for (float s : { -1.0f, 1.0f }) { bar(at(-1.0f, s, y), at(1.0f, s, y + 2.0f), 0.14f); bar(at(s, 1.0f, y), at(s, -1.0f, y + 2.0f), 0.14f); }
        const float tip = l + 2.5f, back = -10.0f;
        for (float s : { -0.8f, 0.8f }) bar(at(back, s, top), at(tip, s, top), 0.24f);
        bar(at(0.0f, 0.0f, top + 1.7f), at(tip, 0.0f, top + 0.4f), 0.24f);
        for (float a = 1.0f; a < tip - 2.0f; a += 2.6f) for (float s : { -0.8f, 0.8f }) { bar(at(a, s, top), at(a + 1.3f, 0.0f, top + 1.4f), 0.12f); bar(at(a + 1.3f, 0.0f, top + 1.4f), at(a + 2.6f, s, top), 0.12f); }
        bar(at(0.0f, 0.0f, top), at(0.0f, 0.0f, top + 5.0f), 0.4f);
        bar(at(0.0f, 0.0f, top + 5.0f), at(l * 0.7f, 0.0f, top + 1.0f), 0.10f);
        bar(at(0.0f, 0.0f, top + 5.0f), at(back, 0.0f, top + 0.3f), 0.10f);
        m.SetColor(Color{ 92, 94, 100, 255 });
        m.AddBox(at(back + 1.6f, 0.0f, top - 0.9f), 2.6f, 2.2f, 2.6f); // Counterweight
        m.AddBox(at(l, 0.0f, top - 0.4f), 1.2f, 0.6f, 1.2f);           // Trolley above the ball
        m.SetColor(Color{ 214, 70, 46, 255 });
        m.AddBox(at(1.6f, 0.0f, top - 1.5f), 1.8f, 2.0f, 1.8f);        // Cabin
        craneModels_.push_back(m.BuildModel());
    }
    if (!cranes_.empty()) {
        ArenaMeshBuilder m;
        const float R = kDM.craneBallRadius;
        const int   N = 40, M = 24; // Closed on both poles, smooth normals
        auto n = [&](int i, int j) {
            const float a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(N), e = PI * (static_cast<float>(j) / static_cast<float>(M) - 0.5f);
            return Vector3{ std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e) };
        };
        auto dent = [&](Vector3 d) { // Forged steel: shallow dents and one raised seam
            float k = 1.0f - 0.012f * (std::sin(d.x * 9.0f + d.y * 4.0f) * std::sin(d.z * 8.0f - d.y * 5.0f) + 1.0f);
            if (std::fabs(d.y) < 0.10f) k += 0.02f;
            return k * R;
        };
        for (int j = 0; j < M; ++j) for (int i = 0; i < N; ++i) {
            const float wear = 0.5f + 0.5f * std::sin(static_cast<float>(i) * 1.7f) * std::sin(static_cast<float>(j) * 2.3f);
            const bool  band = j >= 10 && j <= 13;
            Color c = band ? (((i / 4) & 1) ? Color{ 214, 160, 34, 255 } : Color{ 34, 34, 38, 255 }) : Color{ 74, 76, 82, 255 };
            if (!band && wear > 0.72f) c = Color{ 104, 78, 60, 255 }; // Rust
            m.SetColor(c);
            const Vector3 d[4] = { n(i, j), n(i, j + 1), n(i + 1, j + 1), n(i + 1, j) };
            const Vector3 q[4] = { Vector3Scale(d[0], dent(d[0])), Vector3Scale(d[1], dent(d[1])), Vector3Scale(d[2], dent(d[2])), Vector3Scale(d[3], dent(d[3])) };
            const Vector2 t[4] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
            m.AddSmoothQuad(q, t, d);
        }
        m.SetColor(Color{ 50, 52, 58, 255 });
        m.AddPole({ 0.0f, R - 0.1f, 0.0f }, { 0.0f, R + 0.25f, 0.0f }, 0.42f, 0.34f, 14);
        for (int k = 0; k < 10; ++k) { // Shackle holding the cable
            const float a0 = PI * static_cast<float>(k) / 10.0f, a1 = PI * static_cast<float>(k + 1) / 10.0f;
            m.AddPole({ std::cos(a0) * 0.26f, R + 0.2f + std::sin(a0) * 0.36f, 0.0f }, { std::cos(a1) * 0.26f, R + 0.2f + std::sin(a1) * 0.36f, 0.0f }, 0.07f, 0.07f, 8);
        }
        ballModel_ = m.BuildModel();
    }
    {
        ArenaMeshBuilder m;
        m.SetColor(Color{ 30, 31, 35, 255 });
        m.AddBox({ 0.0f, 0.85f, -0.4f }, 1.5f, 0.35f, 9.0f);
        for (float z : { 3.3f, -1.9f, -3.4f }) for (float s : { -1.0f, 1.0f }) for (int k = 0; k < 3; ++k) { // Wheels: three crossed boxes
            const float a = PI * static_cast<float>(k) / 6.0f, c = std::fabs(std::cos(a)) + std::fabs(std::sin(a));
            m.AddBox({ s * 1.12f, 0.55f, z }, 0.42f, 1.10f / c + (k == 1 ? 0.12f : 0.0f), k == 1 ? 0.92f : 0.80f);
        }
        m.SetColor(Color{ 214, 44, 34, 255 }); // Cab
        m.AddBox({ 0.0f, 1.75f, 3.5f }, 2.4f, 1.6f, 2.0f);
        m.AddBox({ 0.0f, 2.85f, 3.2f }, 2.2f, 0.7f, 1.4f);
        m.SetColor(Color{ 24, 30, 40, 255 });
        m.AddBox({ 0.0f, 2.72f, 3.93f }, 1.9f, 0.62f, 0.12f);
        m.SetColor(Color{ 205, 210, 216, 255 });
        m.AddBox({ 0.0f, 1.10f, 4.55f }, 2.5f, 0.45f, 0.35f);
        for (float s : { -1.0f, 1.0f }) m.AddBox({ s * 1.05f, 3.0f, 2.35f }, 0.18f, 2.4f, 0.18f);
        auto ring = [&](int i, float z, float r) { const float a = 2.0f * PI * static_cast<float>(i) / 14.0f; return Vector3{ std::cos(a) * r, 2.25f + std::sin(a) * r, z }; };
        const float zs[8] = { 2.1f, 1.9f, 0.9f, 0.3f, -2.1f, -2.7f, -4.5f, -4.8f };
        for (int k = 0; k < 7; ++k) for (int i = 0; i < 14; ++i) { // Tank with warning bands
            const float r0 = (k == 0) ? 0.7f : 1.28f, r1 = (k == 6) ? 0.7f : 1.28f;
            m.SetColor(k == 2 || k == 4 ? ((i & 1) ? Color{ 250, 190, 30, 255 } : Color{ 30, 30, 34, 255 }) : Color{ 206, 212, 220, 255 });
            m.AddQuadOut(ring(i, zs[k], r0), ring(i + 1, zs[k], r0), ring(i + 1, zs[k + 1], r1), ring(i, zs[k + 1], r1), { 0.0f, 2.25f, (zs[k] + zs[k + 1]) * 0.5f });
            m.AddQuadOut({ 0.0f, 2.25f, k == 0 ? zs[0] : zs[7] }, ring(i, k == 0 ? zs[0] : zs[7], 0.7f), ring(i + 1, k == 0 ? zs[0] : zs[7], 0.7f), { 0.0f, 2.25f, k == 0 ? zs[0] : zs[7] }, { 0.0f, 2.25f, -1.0f });
        }
        m.SetColor(Color{ 255, 110, 24, 255 });
        m.AddBox({ 0.0f, 2.25f, -4.83f }, 0.9f, 0.9f, 0.08f);
        tankerTruckModel_ = m.BuildModel();
    }

    // 5. Breakable Light Props
    {
        ArenaMeshBuilder lm;
        lm.SetColor(Color{ 92, 102, 122, 255 });
        lm.AddPole({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.55f, 0.0f }, 0.20f, 0.17f, 16);
        lm.AddPole({ 0.0f, 0.55f, 0.0f }, { 0.0f, 5.6f, 0.0f }, 0.11f, 0.075f, 16, false);
        Vector3 prev{ 0.0f, 5.6f, 0.0f };
        for (int k = 1; k <= 8; ++k) { // Swan neck
            const float a = PI * 0.5f * static_cast<float>(k) / 8.0f;
            const Vector3 q{ 0.85f * (1.0f - std::cos(a)), 5.6f + 0.78f * std::sin(a), 0.0f };
            lm.AddPole(prev, q, 0.075f, 0.065f, 12, false); prev = q;
        }
        lm.AddPole(prev, { 1.45f, 6.36f, 0.0f }, 0.09f, 0.17f, 14);
        lm.AddPole({ 1.35f, 6.36f, 0.0f }, { 1.35f, 6.26f, 0.0f }, 0.17f, 0.13f, 14);
        lampModel_ = lm.BuildModel();

        ArenaMeshBuilder bm;
        bm.SetColor(Color{ 64, 72, 92, 255 });
        bm.AddPole({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.95f, 0.0f }, 0.17f, 0.15f, 18, false); bm.AddPole({ 0.0f, 0.95f, 0.0f }, { 0.0f, 1.08f, 0.0f }, 0.17f, 0.08f, 18);
        bollardModel_ = bm.BuildModel();

        ArenaMeshBuilder sm;
        sm.SetColor(Color{ 92, 102, 122, 255 });
        sm.AddBox({ 0.0f, 1.9f, 0.0f }, 0.18f, 3.8f, 0.18f);
        sm.SetColor(Color{ 255, 86, 150, 255 });
        sm.AddBox({ 0.0f, 3.5f, 0.0f }, 2.6f, 1.3f, 0.16f);
        sm.SetColor(Color{ 240, 250, 255, 255 });
        sm.AddBox({ 0.0f, 3.5f, 0.0f }, 1.7f, 0.28f, 0.22f);
        signModel_ = sm.BuildModel();
    }

    gpuReady_ = true;
    ApplyShader(lightingShader);
    LoadTick("Tout le monde en place", 1.0f);
    char map[128]{}; // Districts, row by row (v), for the --view screenshots
    for (int bz = 0, n = 0; bz < 9; ++bz) { for (int bx = 0; bx < 9; ++bx) map[n++] = IsPlazaBlock(bx, bz) ? '*' : (CanalOverBlock(bx, bz) ? '~' : (diag_[bx][bz] != 0 ? '/' : "-AVIPC"[static_cast<int>(district_[bx][bz])])); map[n++] = ' '; }
    TraceLog(LOG_INFO, "[ARENA] quartiers %s relief=%d", map, hill_ > 0.0f ? 1 : 0);
    return true;
}

// Lantern strings and light garlands from one facade to the other, over the streets of the crowded cities
void CityArena::HangStreetCables() {
    cables_.clear();
    if (city_ != DmCity::Neon && city_ != DmCity::HongKong) return;
    uint32_t rng = 0xCAB1E5u + static_cast<uint32_t>(city_) * 977u;
    for (const auto& b : buildings_) for (int side = 0; side < 4; ++side) for (int row = 0; row < 3; ++row) {
        const float t = RngRange(rng, -0.8f, 0.8f), h = RngRange(rng, 8.5f, 13.5f), odd = RngRange(rng, 0.0f, 1.0f);
        if (odd > (city_ == DmCity::HongKong ? 0.75f : 0.45f) || b.height < h + 3.0f) continue;
        const float sg = (side & 1) ? 1.0f : -1.0f;
        const float lx = side < 2 ? sg * b.halfW : t * b.halfW * 0.9f, lz = side < 2 ? t * b.halfD * 0.9f : sg * b.halfD;
        const Vector2 d = side < 2 ? b.DirToWorld(sg, 0.0f) : b.DirToWorld(0.0f, sg);
        const Vector3 p = b.PointToWorld(lx, h, lz);
        float len = 0.0f; int hit = -1;
        for (float s = 3.0f; s < 33.0f && hit < 0; s += 0.25f) {
            const float x = p.x + d.x * s, z = p.z + d.y * s;
            for (const auto& o : buildings_) if (o.id != b.id && std::fabs(o.center.x - x) < 40.0f && std::fabs(o.center.z - z) < 40.0f && o.DistanceTo(x, z) <= 0.0f) { hit = o.id; len = s; break; }
        }
        if (hit < b.id || len < 10.0f) continue; // Seen from one side only, and no cable over an alley
        const CityBuilding& o = buildings_[static_cast<size_t>(hit)];
        Vector3 q{ p.x + d.x * len, o.center.y + h + RngRange(rng, -1.0f, 1.0f), p.z + d.y * len };
        if (o.height < h + 3.0f) continue;
        StreetCable c{};
        const float full = std::hypot(len, q.y - p.y);
        c.pos = Vector3Scale(Vector3Add(p, q), 0.5f); c.a = b.id; c.b = hit; c.end[0] = p; c.end[1] = q;
        c.yaw = std::atan2(-d.y, d.x); c.pitch = std::atan2(q.y - p.y, len);
        c.size = std::clamp(static_cast<int>(std::lround((full - 10.0f) / 2.0f)), 0, kCableSizes - 1);
        c.stretch = full / (10.0f + 2.0f * static_cast<float>(c.size));
        if (std::any_of(cables_.begin(), cables_.end(), [&](const StreetCable& e) { return Vector3DistanceSqr(e.pos, c.pos) < 36.0f; })) continue;
        cables_.push_back(c);
    }
    TraceLog(LOG_INFO, "[ARENA] %d street cables", static_cast<int>(cables_.size()));
}

const Model& CityArena::GetStreetPropModel(CityLightPropKind k, bool distant) const {
    if (k == CityLightPropKind::StreetLamp)  return lampModel_;
    if (k == CityLightPropKind::NeonBollard) return bollardModel_;
    if (k == CityLightPropKind::RoadSign)    return signModel_;
    return (distant ? decorFar_ : decorModels_)[static_cast<int>(k) - kFirstDecorKind];
}

const Model& CityArena::GetPropModel(ExplosivePropKind k) const {
    if (k == ExplosivePropKind::GasPump)     return propPumpModel_;
    if (k == ExplosivePropKind::Transformer) return propTransModel_;
    return propTankerModel_;
}

void CityArena::PrepareRuins() const {
    if (!gpuReady_) return;
    ruinHeaps_.resize(buildings_.size());
    for (size_t i = 0; i < buildings_.size(); ++i) {
        const CityBuilding& b = buildings_[i];
        if (b.state == CityBuildingState::Intact || ruinHeaps_[i].meshCount > 0) continue;
        ArenaMeshBuilder g;
        BuildRuinHeapMesh(b.halfW * 1.02f, b.halfD * 1.02f, kDM.rubbleHeight * 1.15f, [&](float lx, float lz) {
            const Vector3 w = b.PointToWorld(lx, 0.0f, lz);
            return TerrainY(w.x, w.z) - b.center.y;
        }, g);
        ruinHeaps_[i] = g.BuildModel();
        for (int k = 0; k < ruinHeaps_[i].materialCount; ++k) ruinHeaps_[i].materials[k].shader = ruinModels_[0].materials[0].shader;
    }
}

void CityArena::ApplyShader(Shader lightingShader) const {
    if (!gpuReady_ || lightingShader.id == 0) return;
    auto setS = [&](const Model& m) {
        for (int i = 0; i < m.materialCount; ++i) m.materials[i].shader = lightingShader;
    };
    for (const auto& m : decorModels_) setS(m);
    for (const auto& m : decorFar_) setS(m);
    setS(skyCarModel_);
    for (const auto& m : craneModels_) setS(m);
    setS(ballModel_);
    setS(tankerTruckModel_);
    setS(propTankerModel_);
    setS(propPumpModel_);
    setS(propTransModel_);
    for (const auto& m : carBitModels_) setS(m);
    for (const auto& m : ruinModels_) setS(m);
    for (const auto& m : ruinHeaps_) if (m.meshCount > 0) setS(m);
    setS(floorModel_);
    for (const auto& m : personModels_) setS(m);
    for (const auto& r : cableModels_) for (const auto& m : r) if (m.meshCount > 0) setS(m);
    setS(lampModel_);
    setS(bollardModel_);
    setS(signModel_);
}

bool CityArena::UnloadSome(int buildings) {
    for (; buildings > 0 && !bldgBody_.empty(); --buildings) {
        for (auto* set : { &bldgBody_, &bldgNeon_, &bldgBodyFar_, &bldgNeonFar_ }) if (!set->empty()) { gfx::Free(set->back()); set->pop_back(); }
    }
    if (!bldgBody_.empty()) return false;
    Unload();
    return true;
}

void CityArena::Unload() {
    auto ul = [](Model& m) {
        if (m.meshCount > 0) { UnloadModel(m); m = Model{}; }
    };
    gfx::Free(groundModel_);
    gfx::Free(groundNeonModel_);
    gfx::Free(waterModel_);
    for (auto* set : { &bldgBody_, &bldgNeon_, &bldgBodyFar_, &bldgNeonFar_ }) for (auto& m : *set) gfx::Free(m);
    bldgBody_.clear();
    bldgNeon_.clear();
    bldgBodyFar_.clear();
    bldgNeonFar_.clear();
    screens_.clear();
    for (auto& m : decorModels_) ul(m);
    for (auto& m : decorFar_) ul(m);
    ul(skyCarModel_);
    for (auto& m : craneModels_) ul(m);
    craneModels_.clear();
    ul(ballModel_);
    ul(tankerTruckModel_);
    ul(propTankerModel_);
    ul(propPumpModel_);
    ul(propTransModel_);
    for (auto& m : carBitModels_) ul(m);
    for (auto& m : ruinModels_) ul(m);
    for (auto& m : ruinHeaps_) ul(m);
    ruinHeaps_.clear();
    ul(floorModel_);
    for (auto& m : personModels_) ul(m);
    for (auto& r : cableModels_) for (auto& m : r) ul(m);
    if (glowTex_.id) { UnloadTexture(glowTex_); glowTex_ = Texture2D{}; }
    ul(lampModel_);
    ul(bollardModel_);
    ul(signModel_);
    gpuReady_ = false;
}

} // namespace game
