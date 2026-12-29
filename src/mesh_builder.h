#pragma once

#include "raylib.h"
#include "raymath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace game {

// Symmetric 10-vertex faceted automotive cross-section at longitudinal coordinate z
struct BodySlice {
    float z;
    float wBot, yBot;   // Flat undertray width & ground clearance
    float wLow, yLow;   // Lower sill / rocker edge
    float wMid, yMid;   // Max fender / beltline width
    float wTop, yTop;   // Upper hood / shoulder edge
    float yCrown;       // Centerline crown height (x = 0)
};

// Flat-shaded procedural 3D mesh builder with per-vertex RGBA colors & guaranteed outward normals
struct LowPolyBuilder {
    std::vector<float>         verts;
    std::vector<float>         norms;
    std::vector<float>         uvs;
    std::vector<unsigned char> cols;
    Color                      curCol{ 255, 255, 255, 255 };

    void SetColor(Color c) { curCol = c; }

    void AddTri(Vector3 a, Vector3 b, Vector3 c) {
        Vector3 ab = Vector3Subtract(b, a);
        Vector3 ac = Vector3Subtract(c, a);
        Vector3 cross = Vector3CrossProduct(ab, ac);
        float lenSq = Vector3LengthSqr(cross);
        if (lenSq < 1e-10f) return;
        Vector3 n = Vector3Scale(cross, 1.0f / std::sqrt(lenSq));

        auto push = [&](Vector3 p) {
            verts.push_back(p.x); verts.push_back(p.y); verts.push_back(p.z);
            norms.push_back(n.x); norms.push_back(n.y); norms.push_back(n.z);
            uvs.push_back(0.5f);  uvs.push_back(0.5f);
            cols.push_back(curCol.r);
            cols.push_back(curCol.g);
            cols.push_back(curCol.b);
            cols.push_back(curCol.a);
        };
        push(a); push(b); push(c);
    }

    // Quad wound CCW matching desired outward direction hint
    void AddQuadOutward(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 outwardHint) {
        Vector3 n1 = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
        Vector3 n2 = Vector3CrossProduct(Vector3Subtract(c, a), Vector3Subtract(d, a));
        Vector3 nSum = Vector3Add(n1, n2);
        if (Vector3DotProduct(nSum, outwardHint) < 0.0f) {
            std::swap(b, d);
        }
        AddTri(a, b, c);
        AddTri(a, c, d);
    }

    void AddTriOutward(Vector3 a, Vector3 b, Vector3 c, Vector3 outwardHint) {
        Vector3 n = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
        if (Vector3DotProduct(n, outwardHint) < 0.0f) {
            std::swap(b, c);
        }
        AddTri(a, b, c);
    }

    // Arbitrary 8-corner hexahedron (b* at rear z0, f* at front z1)
    void AddHexahedron(Vector3 bBL, Vector3 bBR, Vector3 bTR, Vector3 bTL,
                       Vector3 fBL, Vector3 fBR, Vector3 fTR, Vector3 fTL) {
        Vector3 center{
            (bBL.x + bBR.x + bTR.x + bTL.x + fBL.x + fBR.x + fTR.x + fTL.x) * 0.125f,
            (bBL.y + bBR.y + bTR.y + bTL.y + fBL.y + fBR.y + fTR.y + fTL.y) * 0.125f,
            (bBL.z + bBR.z + bTR.z + bTL.z + fBL.z + fBR.z + fTR.z + fTL.z) * 0.125f
        };
        auto face = [&](Vector3 p0, Vector3 p1, Vector3 p2, Vector3 p3) {
            Vector3 mid{
                (p0.x + p1.x + p2.x + p3.x) * 0.25f,
                (p0.y + p1.y + p2.y + p3.y) * 0.25f,
                (p0.z + p1.z + p2.z + p3.z) * 0.25f
            };
            AddQuadOutward(p0, p1, p2, p3, Vector3Subtract(mid, center));
        };
        face(bTL, fTL, fTR, bTR); // Top
        face(bBR, fBR, fBL, bBL); // Bottom
        face(fBL, fBR, fTR, fTL); // Front
        face(bBR, bBL, bTL, bTR); // Back
        face(bBL, fBL, fTL, bTL); // Left (+X)
        face(fBR, bBR, bTR, fTR); // Right (-X)
    }

    // Tapered frustum box along Z: back face at z0, front face at z1
    void AddTaperedBox(float x0L, float x0R, float y0B, float y0T, float z0,
                       float x1L, float x1R, float y1B, float y1T, float z1) {
        AddHexahedron(
            { x0L, y0B, z0 }, { x0R, y0B, z0 }, { x0R, y0T, z0 }, { x0L, y0T, z0 },
            { x1L, y1B, z1 }, { x1R, y1B, z1 }, { x1R, y1T, z1 }, { x1L, y1T, z1 });
    }

    void AddBox(float cx, float cy, float cz, float sx, float sy, float sz) {
        float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
        AddTaperedBox(cx + hx, cx - hx, cy - hy, cy + hy, cz - hz,
                      cx + hx, cx - hx, cy - hy, cy + hy, cz + hz);
    }

    void AddMirroredTaperedBox(float x0Outer, float x0Inner, float y0B, float y0T, float z0,
                               float x1Outer, float x1Inner, float y1B, float y1T, float z1) {
        AddTaperedBox( x0Outer,  x0Inner, y0B, y0T, z0,  x1Outer,  x1Inner, y1B, y1T, z1);
        AddTaperedBox(-x0Inner, -x0Outer, y0B, y0T, z0, -x1Inner, -x1Outer, y1B, y1T, z1);
    }

    void AddMirroredBox(float cxPos, float cy, float cz, float sx, float sy, float sz) {
        AddBox( cxPos, cy, cz, sx, sy, sz);
        AddBox(-cxPos, cy, cz, sx, sy, sz);
    }

    void AddMirroredQuadOutward(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 outwardHint) {
        AddQuadOutward(a, b, c, d, outwardHint);
        AddQuadOutward({ -a.x, a.y, a.z }, { -b.x, b.y, b.z },
                       { -c.x, c.y, c.z }, { -d.x, d.y, d.z },
                       { -outwardHint.x, outwardHint.y, outwardHint.z });
    }

    // Sculpted automotive body loft between a sequence of BodySlices ordered from rear (-Z) to front (+Z)
    void AddBodyLoft(const BodySlice* slices, int count, bool capRear = true, bool capFront = true) {
        if (count < 2) return;

        auto makeRing = [](const BodySlice& s) -> std::array<Vector3, 10> {
            return {{
                {  0.0f,  s.yBot,   s.z },
                {  s.wBot, s.yBot,  s.z },
                {  s.wLow, s.yLow,  s.z },
                {  s.wMid, s.yMid,  s.z },
                {  s.wTop, s.yTop,  s.z },
                {  0.0f,  s.yCrown, s.z },
                { -s.wTop, s.yTop,  s.z },
                { -s.wMid, s.yMid,  s.z },
                { -s.wLow, s.yLow,  s.z },
                { -s.wBot, s.yBot,  s.z }
            }};
        };

        for (int s = 0; s < count - 1; ++s) {
            auto r0 = makeRing(slices[s]);
            auto r1 = makeRing(slices[s + 1]);
            Vector3 cMid{
                0.0f,
                0.25f * (slices[s].yBot + slices[s].yCrown + slices[s + 1].yBot + slices[s + 1].yCrown),
                0.5f * (slices[s].z + slices[s + 1].z)
            };
            for (int k = 0; k < 10; ++k) {
                int kn = (k + 1) % 10;
                Vector3 qMid{
                    (r0[k].x + r0[kn].x + r1[kn].x + r1[k].x) * 0.25f,
                    (r0[k].y + r0[kn].y + r1[kn].y + r1[k].y) * 0.25f,
                    (r0[k].z + r0[kn].z + r1[kn].z + r1[k].z) * 0.25f
                };
                Vector3 hint = Vector3Subtract(qMid, cMid);
                if (k == 0 || k == 9) hint.y -= 0.5f;
                AddQuadOutward(r0[k], r0[kn], r1[kn], r1[k], hint);
            }
        }

        if (capRear) {
            auto r0 = makeRing(slices[0]);
            Vector3 c0{ 0.0f, 0.5f * (slices[0].yBot + slices[0].yCrown), slices[0].z };
            for (int k = 0; k < 10; ++k) {
                AddTriOutward(c0, r0[k], r0[(k + 1) % 10], { 0.0f, 0.0f, -1.0f });
            }
        }
        if (capFront) {
            auto rF = makeRing(slices[count - 1]);
            Vector3 cF{ 0.0f, 0.5f * (slices[count - 1].yBot + slices[count - 1].yCrown), slices[count - 1].z };
            for (int k = 0; k < 10; ++k) {
                AddTriOutward(cF, rF[k], rF[(k + 1) % 10], { 0.0f, 0.0f, 1.0f });
            }
        }
    }

    // Curved wheel-arch fender flare wrapping cleanly OVER a wheel at (wheelZ, wheelY) with zero tire intersection!
    void AddMirroredWheelArch(float wheelZ, float wheelY, float innerR, float outerR,
                              float xInner, float xOuter, float yMinClamp,
                              int segs = 6, float startDeg = -12.0f, float endDeg = 192.0f) {
        auto archRing = [&](float angDeg, float& zIn, float& yIn, float& zOut, float& yOut) {
            float rad = angDeg * DEG2RAD;
            float c = std::cos(rad);
            float s = std::sin(rad);
            zIn  = wheelZ + c * innerR;
            yIn  = std::max(yMinClamp, wheelY + s * innerR);
            zOut = wheelZ + c * outerR;
            yOut = std::max(yMinClamp, wheelY + s * outerR);
        };

        for (int i = 0; i < segs; ++i) {
            float a0 = startDeg + (endDeg - startDeg) * (static_cast<float>(i) / segs);
            float a1 = startDeg + (endDeg - startDeg) * (static_cast<float>(i + 1) / segs);
            float z0i, y0i, z0o, y0o;
            float z1i, y1i, z1o, y1o;
            archRing(a0, z0i, y0i, z0o, y0o);
            archRing(a1, z1i, y1i, z1o, y1o);

            float midRad = 0.5f * (a0 + a1) * DEG2RAD;
            Vector3 radOut{ 0.0f, std::sin(midRad), std::cos(midRad) };

            // Outer curved lip (sloping slightly inward at top for automotive shoulder tumblehome)
            float xTopO = xOuter - 0.045f * std::max(0.0f, std::sin(midRad));
            Vector3 p0iO{ xOuter, y0i, z0i }, p1iO{ xOuter, y1i, z1i };
            Vector3 p0oO{ xTopO,  y0o, z0o }, p1oO{ xTopO,  y1o, z1o };
            Vector3 p0iI{ xInner, y0i, z0i }, p1iI{ xInner, y1i, z1i };
            Vector3 p0oI{ xInner, y0o, z0o }, p1oI{ xInner, y1o, z1o };

            // Outer face (+X)
            AddMirroredQuadOutward(p0iO, p1iO, p1oO, p0oO, { 1.0f, 0.15f, 0.0f });
            // Inner face (-X toward hood/centerline): closes solid arch volume so cockpit view never sees through!
            AddMirroredQuadOutward(p0iI, p0oI, p1oI, p1iI, { -1.0f, 0.10f, 0.0f });
            // Top/outer arch crown
            AddMirroredQuadOutward(p0oO, p1oO, p1oI, p0oI, Vector3Add(radOut, Vector3{ 0.15f, 0.5f, 0.0f }));
            // Inner wheel-well lip facing down toward tire
            AddMirroredQuadOutward(p0iI, p1iI, p1iO, p0iO, Vector3Negate(radOut));
            // End caps on first & last segment
            if (i == 0) {
                AddMirroredQuadOutward(p0iI, p0iO, p0oO, p0oI, { 0.0f, -0.5f, 1.0f });
            }
            if (i == segs - 1) {
                AddMirroredQuadOutward(p1iO, p1iI, p1oI, p1oO, { 0.0f, -0.5f, -1.0f });
            }
        }
    }

    // Contour-following racing stripe strictly proud (+yLift) of a BodySlice loft (0 z-fighting, tapers cleanly with wTop!)
    // fracInner & fracOuter are fractions in [0..0.95] of each slice's wTop; automatically mirrored across x=0 so it follows the yCrown ridge!
    void AddLoftStripe(const BodySlice* slices, int startIdx, int endIdx,
                       float fracInner, float fracOuter, float yLift) {
        auto evalY = [](const BodySlice& s, float frac) -> float {
            float t = std::clamp(frac, 0.0f, 1.0f);
            return s.yCrown + (s.yTop - s.yCrown) * t;
        };
        for (int i = startIdx; i < endIdx; ++i) {
            const BodySlice& s0 = slices[i];
            const BodySlice& s1 = slices[i + 1];
            float x0In  = s0.wTop * fracInner;
            float x0Out = s0.wTop * fracOuter;
            float x1In  = s1.wTop * fracInner;
            float x1Out = s1.wTop * fracOuter;
            float y0In  = evalY(s0, fracInner) + yLift;
            float y0Out = evalY(s0, fracOuter) + yLift;
            float y1In  = evalY(s1, fracInner) + yLift;
            float y1Out = evalY(s1, fracOuter) + yLift;
            Vector3 p00{ x0In,  y0In,  s0.z };
            Vector3 p01{ x0Out, y0Out, s0.z };
            Vector3 p11{ x1Out, y1Out, s1.z };
            Vector3 p10{ x1In,  y1In,  s1.z };
            AddMirroredQuadOutward(p00, p01, p11, p10, { 0.0f, 1.0f, 0.0f });
        }
    }

    // 3D tube / strut / spotlight / exhaust / roll-cage bar between p0 and p1
    void AddTube(Vector3 p0, Vector3 p1, float r0, float r1, int sides = 8, bool capStart = false, bool capEnd = false) {
        Vector3 d = Vector3Subtract(p1, p0);
        float len = Vector3Length(d);
        if (len < 1e-5f) return;
        Vector3 axis = Vector3Scale(d, 1.0f / len);
        Vector3 ref  = (std::fabs(axis.y) < 0.92f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f };
        Vector3 u    = Vector3Normalize(Vector3CrossProduct(ref, axis));
        Vector3 v    = Vector3CrossProduct(axis, u);

        for (int i = 0; i < sides; ++i) {
            float a0 = (static_cast<float>(i) / sides) * 2.0f * PI;
            float a1 = (static_cast<float>(i + 1) / sides) * 2.0f * PI;
            Vector3 dir0 = Vector3Add(Vector3Scale(u, std::cos(a0)), Vector3Scale(v, std::sin(a0)));
            Vector3 dir1 = Vector3Add(Vector3Scale(u, std::cos(a1)), Vector3Scale(v, std::sin(a1)));

            Vector3 q00 = Vector3Add(p0, Vector3Scale(dir0, r0));
            Vector3 q01 = Vector3Add(p0, Vector3Scale(dir1, r0));
            Vector3 q11 = Vector3Add(p1, Vector3Scale(dir1, r1));
            Vector3 q10 = Vector3Add(p1, Vector3Scale(dir0, r1));

            AddQuadOutward(q00, q01, q11, q10, Vector3Add(dir0, dir1));
            if (capStart && r0 > 1e-5f) {
                AddTriOutward(p0, q00, q01, Vector3Negate(axis));
            }
            if (capEnd && r1 > 1e-5f) {
                AddTriOutward(p1, q10, q11, axis);
            }
        }
    }

    void AddMirroredTube(Vector3 p0Left, Vector3 p1Left, float r0, float r1, int sides = 6, bool capStart = false, bool capEnd = false) {
        AddTube(p0Left, p1Left, r0, r1, sides, capStart, capEnd);
        AddTube({ -p0Left.x, p0Left.y, p0Left.z }, { -p1Left.x, p1Left.y, p1Left.z }, r0, r1, sides, capStart, capEnd);
    }

    // Faceted driver helmet sphere (slightly elongated aerodynamically along Z)
    void AddHelmet(float cx, float cy, float cz, float r) {
        const int rings = 6;
        const int segs  = 10;
        for (int j = 0; j < rings; ++j) {
            float phi0 = -PI * 0.45f + PI * 0.95f * (static_cast<float>(j) / rings);
            float phi1 = -PI * 0.45f + PI * 0.95f * (static_cast<float>(j + 1) / rings);
            for (int i = 0; i < segs; ++i) {
                float t0 = (static_cast<float>(i) / segs) * 2.0f * PI;
                float t1 = (static_cast<float>(i + 1) / segs) * 2.0f * PI;
                auto pt = [&](float phi, float th) {
                    return Vector3{
                        cx + r * 0.94f * std::cos(phi) * std::cos(th),
                        cy + r * std::sin(phi),
                        cz + r * 1.08f * std::cos(phi) * std::sin(th)
                    };
                };
                Vector3 p00 = pt(phi0, t0), p10 = pt(phi0, t1);
                Vector3 p01 = pt(phi1, t0), p11 = pt(phi1, t1);
                Vector3 center{ cx, cy, cz };
                if (j > 0)         AddTriOutward(p00, p10, p11, Vector3Subtract(p00, center));
                if (j < rings - 1) AddTriOutward(p00, p11, p01, Vector3Subtract(p01, center));
            }
        }
    }

    // Curved wrap-around helmet visor band on front (+Z) of helmet
    void AddHelmetVisor(float cx, float cy, float cz, float r) {
        const int segs = 6;
        for (int i = 0; i < segs; ++i) {
            float t0 = PI * (0.16f + 0.68f * (static_cast<float>(i) / segs));
            float t1 = PI * (0.16f + 0.68f * (static_cast<float>(i + 1) / segs));
            auto vpt = [&](float phi, float th) {
                float rr = r * 1.045f;
                return Vector3{
                    cx + rr * 0.94f * std::cos(phi) * std::cos(th),
                    cy + rr * std::sin(phi),
                    cz + rr * 1.08f * std::cos(phi) * std::sin(th)
                };
            };
            Vector3 b0 = vpt(-0.12f, t0), b1 = vpt(-0.12f, t1);
            Vector3 u1 = vpt( 0.24f, t1), u0 = vpt( 0.24f, t0);
            Vector3 hint = Vector3Subtract(b0, Vector3{ cx, cy, cz });
            AddQuadOutward(b0, b1, u1, u0, hint);
        }
    }

    // Rounds the shading between faces meeting at less than creaseDeg, keeps every sharper edge crisp
    void SmoothNormals(float creaseDeg) {
        const size_t n = verts.size() / 3;
        const float  cosC = std::cos(creaseDeg * DEG2RAD);
        std::unordered_map<uint64_t, std::vector<uint32_t>> at;
        at.reserve(n);
        auto key = [&](size_t v) {
            auto q = [&](size_t c) { return static_cast<uint64_t>(static_cast<int64_t>(std::lround(verts[v * 3 + c] * 1500.0f)) & 0x1FFFFF); };
            return (q(0) << 42) | (q(1) << 21) | q(2);
        };
        for (size_t v = 0; v < n; ++v) at[key(v)].push_back(static_cast<uint32_t>(v));
        const std::vector<float> flat = norms;
        for (const auto& group : at) {
            for (uint32_t v : group.second) {
                const float nx = flat[v * 3], ny = flat[v * 3 + 1], nz = flat[v * 3 + 2];
                float x = 0.0f, y = 0.0f, z = 0.0f;
                for (uint32_t o : group.second) {
                    const float ox = flat[o * 3], oy = flat[o * 3 + 1], oz = flat[o * 3 + 2];
                    if (nx * ox + ny * oy + nz * oz < cosC) continue;
                    x += ox; y += oy; z += oz;
                }
                const float l = std::sqrt(x * x + y * y + z * z);
                if (l < 1e-5f) continue;
                norms[v * 3] = x / l; norms[v * 3 + 1] = y / l; norms[v * 3 + 2] = z / l;
            }
        }
    }

    Model BuildModel() const {
        if (verts.empty()) return Model{};
        Mesh m{};
        int vCount = static_cast<int>(verts.size() / 3);
        m.vertexCount   = vCount;
        m.triangleCount = vCount / 3;
        m.vertices  = static_cast<float*>(MemAlloc(sizeof(float) * verts.size()));
        m.normals   = static_cast<float*>(MemAlloc(sizeof(float) * norms.size()));
        m.texcoords = static_cast<float*>(MemAlloc(sizeof(float) * uvs.size()));
        m.colors    = static_cast<unsigned char*>(MemAlloc(sizeof(unsigned char) * cols.size()));
        std::memcpy(m.vertices,  verts.data(), sizeof(float) * verts.size());
        std::memcpy(m.normals,   norms.data(), sizeof(float) * norms.size());
        std::memcpy(m.texcoords, uvs.data(),   sizeof(float) * uvs.size());
        std::memcpy(m.colors,    cols.data(),  sizeof(unsigned char) * cols.size());
        UploadMesh(&m, false);
        return LoadModelFromMesh(m);
    }
};

} // namespace game
