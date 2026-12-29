#include "city_arena.h"
#include "city_buildings.h"
#include "city_mesh.h"
#include "city_plan.h"
#include "raymath.h"

// Meshes of the city: drawn on the flat plan, then bent and raised with the same transformation as the physics
namespace game {

namespace {

// Ground materials, read by the shader in the texture coordinates
constexpr float kMatAsphalt = 0.0f, kMatPaving = 1.0f, kMatSand = 2.0f, kMatGrass = 3.0f, kMatConcrete = 4.0f;

struct Palette {
    Color asphalt, pavingA, pavingB, plaza, grass, concrete, rail, deck;
    Color line, center;
};

Palette PaletteOf(DmCity c) {
    if (c == DmCity::Miami) return { { 66, 68, 74, 255 }, { 150, 140, 128, 255 }, { 158, 146, 130, 255 }, { 168, 142, 130, 255 }, { 62, 104, 48, 255 },
                                     { 168, 166, 158, 255 }, { 186, 184, 176, 255 }, { 84, 86, 92, 255 }, { 196, 196, 190, 255 }, { 206, 160, 40, 255 } };
    if (c == DmCity::HongKong) return { { 30, 33, 40, 255 }, { 58, 60, 68, 255 }, { 64, 62, 66, 255 }, { 72, 62, 62, 255 }, { 30, 58, 40, 255 },
                                        { 74, 78, 84, 255 }, { 92, 96, 102, 255 }, { 44, 48, 56, 255 }, { 170, 172, 170, 255 }, { 190, 150, 44, 255 } };
    return { { 30, 34, 46, 255 }, { 52, 58, 76, 255 }, { 47, 53, 72, 255 }, { 44, 52, 74, 255 }, { 28, 54, 44, 255 },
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
    if (city_ == DmCity::Miami)    for (float c : { 368.0f, 352.0f, -128.0f, -112.0f, -284.0f, 76.0f, -248.0f, -232.0f, 554.0f }) cuts.push_back(c);
    if (city_ == DmCity::Miami)    for (int a = 0; a < 8; ++a) for (float o : { -13.5f, 13.5f }) cuts.push_back(AvenueCenterCoord(a) + o);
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
            case Surface::Sand:   return 0.04f;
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
            default:              g.kind = kMatAsphalt; g.SetColor(pal.asphalt); break;
        }
    };
    const size_t n = line.size() - 1;
    std::vector<Surface> cell(n * n);
    for (size_t i = 0; i < n; ++i) for (size_t k = 0; k < n; ++k) cell[i * n + k] = SurfaceAt(0.5f * (line[i] + line[i + 1]), 0.5f * (line[k] + line[k + 1]));
    for (size_t i = 0; i < n; ++i) {
        for (size_t k = 0; k < n; ++k) {
            const Surface s = cell[i * n + k];
            if (s == Surface::Void) continue;
            const float u0 = line[i], u1 = line[i + 1], v0 = line[k], v1 = line[k + 1], y = heightOf(s);
            // Rounded kerb at the corner of the blocks: paved quarter of a disc over the asphalt
            const float mu = 0.5f * (u0 + u1), mv = 0.5f * (v0 + v1);
            const float du = std::remainder(mu, kDM.blockSize), dv = std::remainder(mv, kDM.blockSize);
            const bool corner = (s == Surface::Paving || s == Surface::Plaza) && std::fabs(du) > 42.0f && std::fabs(du) < 48.0f && std::fabs(dv) > 42.0f && std::fabs(dv) < 48.0f && std::fabs(mu) < 430.0f && std::fabs(mv) < 430.0f;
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
            paint(s, mu, mv);
            const float slope = (s == Surface::Sand && u0 > 539.0f) ? 1.9f : 0.0f; // The beach dives under the sea
            g.AddQuadUp({ u0, y, v0 }, { u1, y - slope, v0 }, { u1, y - slope, v1 }, { u0, y, v1 });
            // Kerbs towards lower ground, quays towards the water
            const float cu = mu, cv = mv;
            auto side = [&](size_t oi, size_t ok, Vector3 a, Vector3 b) {
                if (oi >= n || ok >= n) return;
                const Surface o = cell[oi * n + ok];
                const bool water = (o == Surface::Void) && !InTrench(0.5f * (line[oi] + line[oi + 1]), 0.5f * (line[ok] + line[ok + 1]));
                const float low = water ? -3.2f : heightOf(o);
                if ((o == Surface::Void && !water) || low > y - 0.06f || slope > 0.0f) return;
                g.kind = kMatConcrete; g.SetColor(pal.rail);
                g.AddQuadOut(a, b, { b.x, low, b.z }, { a.x, low, a.z }, { cu, y - 0.1f, cv });
            };
            side(i + 1, k, { u1, y, v0 }, { u1, y, v1 });
            side(i - 1, k, { u0, y, v0 }, { u0, y, v1 });
            side(i, k + 1, { u0, y, v1 }, { u1, y, v1 });
            side(i, k - 1, { u0, y, v0 }, { u1, y, v0 });
        }
    }

    // Plazas: giant roundabout drawn on the ground and floating statue
    const Color accents[3] = { neon ? Color{ 0, 238, 255, 255 } : Color{ 255, 190, 90, 255 }, Color{ 255, 48, 178, 255 }, Color{ 255, 48, 178, 255 } };
    for (int p = 0; p < 3; ++p) {
        const float c = (p == 0) ? 0.0f : (p == 1 ? -240.0f : 240.0f);
        ArenaMeshBuilder& m = neon ? gn : g;
        g.kind = kMatPaving;
        m.SetColor(neon ? accents[p] : (city_ == DmCity::Miami ? Color{ 206, 96, 104, 255 } : Color{ 150, 60, 52, 255 }));
        for (int s = 0; s < 24; ++s) {
            const float a0 = static_cast<float>(s) * (2.0f * PI / 24.0f), a1 = (static_cast<float>(s) + (neon ? 0.72f : 1.0f)) * (2.0f * PI / 24.0f), w = neon ? 0.6f : 2.2f;
            for (float rr : { 13.0f, 27.0f }) {
                g.kind = kMatPaving;
                m.AddQuadUp({ c + std::cos(a0) * rr, 0.13f, c + std::sin(a0) * rr }, { c + std::cos(a1) * rr, 0.13f, c + std::sin(a1) * rr },
                            { c + std::cos(a1) * (rr + w), 0.13f, c + std::sin(a1) * (rr + w) }, { c + std::cos(a0) * (rr + w), 0.13f, c + std::sin(a0) * (rr + w) });
            }
        }
        if (city_ == DmCity::Miami) continue;
        gn.SetColor(accents[p]); // No ground obstacle: cars and drop crates pass underneath
        gn.AddOctahedron({ c, 21.0f, c }, 4.2f, 8.5f);
        for (int s = 0; s < 16; ++s) {
            const float a = static_cast<float>(s) * (2.0f * PI / 16.0f);
            gn.AddBox({ c + std::cos(a) * 9.0f, 17.0f + std::sin(a * 2.0f) * 1.4f, c + std::sin(a) * 9.0f }, 1.6f, 0.45f, 1.6f);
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
                for (float t = -56.0f; t < 56.0f; t += 8.0f) {
                    auto at = [&](float tt, float nn, float y) { return Vector3{ cu + (tt + nn) * r, y, cv + (tt - nn) * r * d }; };
                    const float s1 = s + std::copysign(0.5f, s);
                    if (std::max(std::fabs(at(t, s, 0).x - cu), std::fabs(at(t, s, 0).z - cv)) > 47.0f || std::max(std::fabs(at(t + 8.0f, s, 0).x - cu), std::fabs(at(t + 8.0f, s, 0).z - cv)) > 47.0f) continue;
                    Prism(g, { at(t, s, 0.0f), at(t, s1, 0.0f), at(t, s1, 0.2f), at(t, s, 0.2f) }, { at(t + 8.0f, s, 0.0f), at(t + 8.0f, s1, 0.0f), at(t + 8.0f, s1, 0.2f), at(t + 8.0f, s, 0.2f) });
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
                    if (climb && ya < yR - 0.15f) bar(g, a, b, in - 0.4f, in, in - 0.4f, in, ya - 0.1f, ya + 0.8f, yb - 0.1f, yb + 0.8f);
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
void CityArena::BuildScenery(ArenaMeshBuilder& g, ArenaMeshBuilder& gn) const {
    const bool neon = (city_ == DmCity::Neon || city_ == DmCity::TestGrid), miami = (city_ == DmCity::Miami), hongKong = (city_ == DmCity::HongKong);
    auto seaSide = [&](float u, float v) { return (miami && u > kDM.arenaHalfExtent - 70.0f && u >= std::fabs(v) - 30.0f) || (hongKong && v > kDM.arenaHalfExtent - 70.0f && v >= std::fabs(u) - 30.0f); };
    g.kind = kMatConcrete;

    {
        const std::vector<Station> st = LoopStations(kDM.arenaHalfExtent, kLimitCorner, 8.0f);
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
            const Color body = miami ? kPastel[RngNext(sr) % 5u] : Color{ 24, 28, 44, 255 };
            g.SetColor(body);
            auto at = [&](float a, float o, float y) { return Vector3{ cu + tu * a + nu * o, y, cv + tv * a + nv * o }; };
            Prism(g, { at(-w * 0.5f, -dep * 0.5f, -4.0f), at(w * 0.5f, -dep * 0.5f, -4.0f), at(w * 0.5f, -dep * 0.5f, h), at(-w * 0.5f, -dep * 0.5f, h) },
                     { at(-w * 0.5f, dep * 0.5f, -4.0f), at(w * 0.5f, dep * 0.5f, -4.0f), at(w * 0.5f, dep * 0.5f, h), at(-w * 0.5f, dep * 0.5f, h) });
            const Color tint = kSkyNeon[RngNext(sr) % 4u];
            auto pane = [&](ArenaMeshBuilder& m, float a, float y, float ha, float hy, Color c) {
                m.SetColor(c);
                const float o = -dep * 0.5f - 0.2f;
                m.AddQuadOut(at(a - ha, o, y - hy), at(a + ha, o, y - hy), at(a + ha, o, y + hy), at(a - ha, o, y + hy), { cu, y, cv });
            };
            for (float y = miami ? 6.0f : 12.0f; y < h - 4.0f; y += miami ? 5.0f : 7.0f) {
                if (miami) { pane(g, 0.0f, y, w * 0.45f, 1.1f, Color{ 74, 104, 124, 255 }); continue; }
                for (float a = -w * 0.5f + 3.0f; a < w * 0.5f - 2.0f; a += 4.6f) {
                    const float roll = Rng01(sr);
                    if (roll < 0.36f) pane(gn, a, y, 1.3f, 1.0f, roll < 0.12f ? Color{ 74, 104, 140, 255 } : Color{ 136, 108, 72, 255 });
                }
            }
            if (!miami && Rng01(sr) < 0.45f) pane(gn, 0.0f, h - 2.0f, w * 0.42f, 0.7f, tint);
            if (!miami && Rng01(sr) < 0.30f) pane(gn, w * 0.28f, h * 0.55f, 1.6f, h * 0.18f, tint);
        };
        const std::vector<Station> st = LoopStations(kDM.arenaHalfExtent, kLimitCorner, 34.0f);
        for (int row = 0; row < 2; ++row) {
            for (const Station& s : st) {
                const float w = RngRange(sr, 20.0f, 32.0f), dep = RngRange(sr, 16.0f, 26.0f), off = (row == 0 ? 26.0f : 72.0f) + RngRange(sr, 0.0f, 18.0f);
                const float h = miami ? RngRange(sr, 12.0f, 62.0f) : (hongKong ? RngRange(sr, 60.0f, 150.0f) : RngRange(sr, 38.0f, 128.0f));
                if (seaSide(s.u, s.v)) continue;
                tower(s.u + s.nu * off, s.v + s.nv * off, w, dep, h, s.nu, s.nv);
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
        uint32_t sr = seed_ | 1u;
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
        for (const Canal& cn : canals_) {
            for (float a = cn.lo + 14.0f; a < cn.hi - 20.0f; a += RngRange(sr, 24.0f, 46.0f)) {
                const float lat = cn.c + ((RngNext(sr) & 1u) ? 5.3f : -5.3f), cell = std::fabs(std::remainder(a - AvenueCenterCoord(0), kDM.blockSize));
                if (cell < 24.0f) continue;
                if (cn.alongU) boat(a, lat, PI * 0.5f, RngRange(sr, 7.0f, 11.0f)); else boat(lat, a, 0.0f, RngRange(sr, 7.0f, 11.0f));
            }
        }
        for (int i = 0; i < 14; ++i) boat(RngRange(sr, 620.0f, 900.0f), RngRange(sr, -560.0f, 560.0f), RngRange(sr, 0.0f, 6.0f), RngRange(sr, 9.0f, 22.0f));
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
        if (c.alongU) sheet(c.lo, c.hi + 6.0f, c.c - kCanalHalf, c.c + kCanalHalf, 8.0f);
        else          sheet(c.c - kCanalHalf, c.c + kCanalHalf, c.lo, c.hi, 8.0f);
    }
    if (city_ == DmCity::Miami)    { sheet(546.0f, 702.0f, -900.0f, 900.0f, 52.0f); sheet(702.0f, 2300.0f, -2000.0f, 2000.0f, 400.0f); }
    if (city_ == DmCity::HongKong) sheet(-900.0f, 900.0f, 541.0f, 1100.0f, 60.0f);
}

void CityArena::BuildGPU(Shader lightingShader) {
    Unload();

    // 1. Ground, roads and surroundings
    {
        ArenaMeshBuilder g, gn, w; // gn: emissive strips (turned off during the Blackout)
        BuildGroundTiles(g, gn);
        BuildRoadMeshes(g, gn);
        BuildScenery(g, gn);
        BuildWater(w);
        WarpMesh(g, 12.0f);
        WarpMesh(gn, 12.0f);
        WarpMesh(w, 60.0f);
        groundModel_     = g.BuildModel();
        groundNeonModel_ = gn.BuildModel();
        waterModel_      = w.BuildModel();
    }
    // 2. One detailed mesh per building (architecture, shops, balconies, rooftops and signs all differ)
    bldgBody_.assign(buildings_.size(), Model{});
    bldgNeon_.assign(buildings_.size(), Model{});
    bldgBodyFar_.assign(buildings_.size(), Model{});
    bldgNeonFar_.assign(buildings_.size(), Model{});
    screens_.clear();
    for (size_t i = 0; i < buildings_.size(); ++i) {
        ArenaMeshBuilder bb, bn;
        BuildCityBuildingMesh(*this, buildings_[i], static_cast<int>(i), bb, bn, screens_);
        bldgBody_[i] = bb.BuildModel();
        bldgNeon_[i] = bn.BuildModel();
        ArenaMeshBuilder fb, fn;
        std::vector<CityScreen> already; // The screens are the same ones
        BuildCityBuildingMesh(*this, buildings_[i], static_cast<int>(i), fb, fn, already, true);
        bldgBodyFar_[i] = fb.BuildModel();
        bldgNeonFar_[i] = fn.BuildModel();
    }
    for (int k = 0; k < kDecorKindCount; ++k) {
        ArenaMeshBuilder d;
        BuildStreetPropMesh(static_cast<CityLightPropKind>(kFirstDecorKind + k), d);
        decorModels_[k] = d.BuildModel();
    }
    {
        ArenaMeshBuilder sc;
        BuildSkyCarMesh(sc);
        skyCarModel_ = sc.BuildModel();
    }
    // 3. Traversable rubble mound (unit halfW/halfD = 1, height = 1) with broken slabs
    {
        ArenaMeshBuilder rb;
        rb.SetColor(Color{ 84, 86, 98, 255 });
        rb.AddPyramid({ 0.0f, 0.0f, 0.0f }, 1.0f, 1.0f, 1.0f);
        uint32_t rr = 0xBADC0DE5u;
        for (int i = 0; i < 18; ++i) {
            float x = RngRange(rr, -0.75f, 0.75f), z = RngRange(rr, -0.75f, 0.75f);
            float h = 1.0f - std::max(std::fabs(x), std::fabs(z));
            rb.SetColor(i % 3 == 0 ? Color{ 120, 112, 110, 255 } : Color{ 98, 100, 114, 255 });
            rb.AddBox({ x, h * 0.92f, z }, RngRange(rr, 0.08f, 0.24f), RngRange(rr, 0.08f, 0.26f), RngRange(rr, 0.08f, 0.24f));
        }
        rubbleModel_ = rb.BuildModel();
    }

    // 4. Explosive Props (Fuel Tanker, Gas Pump, High-Voltage Transformer)
    {
        ArenaMeshBuilder t;
        t.SetColor(Color{ 225, 62, 34, 255 });
        t.AddBox({ 0.0f, 1.2f, 0.0f }, 2.6f, 2.2f, 5.2f);
        t.SetColor(Color{ 255, 198, 42, 255 });
        t.AddBox({ 0.0f, 2.45f, 0.0f }, 1.8f, 0.35f, 4.4f);
        propTankerModel_ = t.BuildModel();

        ArenaMeshBuilder gp;
        gp.SetColor(Color{ 238, 86, 36, 255 });
        gp.AddBox({ 0.0f, 1.15f, 0.0f }, 1.5f, 2.3f, 1.0f);
        gp.SetColor(Color{ 255, 224, 102, 255 });
        gp.AddBox({ 0.0f, 2.35f, 0.0f }, 1.7f, 0.25f, 1.2f);
        propPumpModel_ = gp.BuildModel();

        ArenaMeshBuilder tr;
        tr.SetColor(Color{ 76, 84, 98, 255 });
        tr.AddBox({ 0.0f, 1.1f, 0.0f }, 1.8f, 2.2f, 1.8f);
        tr.SetColor(Color{ 255, 128, 28, 255 });
        tr.AddBox({ 0.0f, 2.35f, 0.0f }, 1.1f, 0.35f, 1.1f);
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
        auto p = [&](int i, int j) {
            const float a = 2.0f * PI * static_cast<float>(i) / 16.0f, e = PI * (static_cast<float>(j) / 10.0f - 0.5f);
            return Vector3{ std::cos(a) * std::cos(e) * R, std::sin(e) * R, std::sin(a) * std::cos(e) * R };
        };
        for (int j = 0; j < 10; ++j) for (int i = 0; i < 16; ++i) {
            m.SetColor(j == 4 || j == 5 ? (((i / 2) & 1) ? Color{ 240, 186, 40, 255 } : Color{ 36, 36, 40, 255 }) : Color{ 78, 82, 92, 255 }); // Warning band
            m.AddQuadOut(p(i, j), p(i + 1, j), p(i + 1, j + 1), p(i, j + 1), { 0, 0, 0 });
        }
        m.SetColor(Color{ 50, 52, 58, 255 });
        m.AddBox({ 0.0f, R + 0.15f, 0.0f }, 0.8f, 0.6f, 0.8f);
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
        lm.AddBox({ 0.0f, 3.2f, 0.0f }, 0.24f, 6.4f, 0.24f);
        lm.AddBox({ 0.7f, 6.3f, 0.0f }, 1.6f, 0.22f, 0.32f);
        lampModel_ = lm.BuildModel();

        ArenaMeshBuilder bm;
        bm.SetColor(Color{ 64, 72, 92, 255 });
        bm.AddCylinder({ 0.0f, 0.0f, 0.0f }, 0.28f, 1.1f, 6);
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
}

const Model& CityArena::GetStreetPropModel(CityLightPropKind k) const {
    if (k == CityLightPropKind::StreetLamp)  return lampModel_;
    if (k == CityLightPropKind::NeonBollard) return bollardModel_;
    if (k == CityLightPropKind::RoadSign)    return signModel_;
    return decorModels_[static_cast<int>(k) - kFirstDecorKind];
}

const Model& CityArena::GetPropModel(ExplosivePropKind k) const {
    if (k == ExplosivePropKind::GasPump)     return propPumpModel_;
    if (k == ExplosivePropKind::Transformer) return propTransModel_;
    return propTankerModel_;
}

void CityArena::ApplyShader(Shader lightingShader) const {
    if (!gpuReady_ || lightingShader.id == 0) return;
    auto setS = [&](const Model& m) {
        for (int i = 0; i < m.materialCount; ++i) m.materials[i].shader = lightingShader;
    };
    setS(groundModel_);
    setS(waterModel_);
    for (const auto& m : bldgBody_) setS(m);
    for (const auto& m : bldgBodyFar_) setS(m);
    for (const auto& m : decorModels_) setS(m);
    setS(skyCarModel_);
    setS(rubbleModel_);
    for (const auto& m : craneModels_) setS(m);
    setS(ballModel_);
    setS(tankerTruckModel_);
    setS(propTankerModel_);
    setS(propPumpModel_);
    setS(propTransModel_);
    setS(lampModel_);
    setS(bollardModel_);
    setS(signModel_);
}

void CityArena::Unload() {
    if (!gpuReady_) return;
    auto ul = [](Model& m) {
        if (m.meshCount > 0) { UnloadModel(m); m = Model{}; }
    };
    ul(groundModel_);
    ul(groundNeonModel_);
    ul(waterModel_);
    for (auto& m : bldgBody_) ul(m);
    for (auto& m : bldgNeon_) ul(m);
    for (auto& m : bldgBodyFar_) ul(m);
    for (auto& m : bldgNeonFar_) ul(m);
    bldgBody_.clear();
    bldgNeon_.clear();
    bldgBodyFar_.clear();
    bldgNeonFar_.clear();
    screens_.clear();
    for (auto& m : decorModels_) ul(m);
    ul(skyCarModel_);
    ul(rubbleModel_);
    for (auto& m : craneModels_) ul(m);
    craneModels_.clear();
    ul(ballModel_);
    ul(tankerTruckModel_);
    ul(propTankerModel_);
    ul(propPumpModel_);
    ul(propTransModel_);
    ul(lampModel_);
    ul(bollardModel_);
    ul(signModel_);
    gpuReady_ = false;
}

} // namespace game
