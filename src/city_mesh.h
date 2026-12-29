#pragma once

#include "raylib.h"
#include "raymath.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace game {

// Tiny deterministic generator and triangle soup builder used by the procedural city
inline uint32_t RngNext(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

inline float Rng01(uint32_t& s) {
    return static_cast<float>(RngNext(s) & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

inline float RngRange(uint32_t& s, float lo, float hi) {
    return lo + (hi - lo) * Rng01(s);
}

struct ArenaMeshBuilder {
    std::vector<float>         verts;
    std::vector<float>         norms;
    std::vector<float>         uvs;
    std::vector<unsigned char> cols;
    Color                      col{ 255, 255, 255, 255 };
    float                      kind = -1.0f; // Ground material and height, given to the shader in the texture coordinates

    void SetColor(Color c) { col = c; }

    void AddTri(Vector3 a, Vector3 b, Vector3 c) {
        Vector3 n = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
        float lenSq = Vector3LengthSqr(n);
        if (lenSq < 1e-8f) return;
        n = Vector3Scale(n, 1.0f / std::sqrt(lenSq));
        auto push = [&](Vector3 p, float u, float v) {
            verts.push_back(p.x); verts.push_back(p.y); verts.push_back(p.z);
            norms.push_back(n.x); norms.push_back(n.y); norms.push_back(n.z);
            uvs.push_back(kind < 0.0f ? u : kind); uvs.push_back(kind < 0.0f ? v : p.y);
            cols.push_back(col.r); cols.push_back(col.g); cols.push_back(col.b); cols.push_back(col.a);
        };
        push(a, 0.0f, 0.0f);
        push(b, 1.0f, 0.0f);
        push(c, 0.5f, 1.0f);
    }

    void AddQuad(Vector3 a, Vector3 b, Vector3 c, Vector3 d) {
        AddTri(a, b, c);
        AddTri(a, c, d);
    }

    // Quad (counter-clockwise seen from outside) with its own texture coordinates, used by the facades
    void AddTexturedQuad(const Vector3 (&p)[4], const Vector2 (&t)[4], Vector3 n) {
        for (int k : { 0, 1, 2, 0, 2, 3 }) {
            verts.push_back(p[k].x); verts.push_back(p[k].y); verts.push_back(p[k].z);
            norms.push_back(n.x);    norms.push_back(n.y);    norms.push_back(n.z);
            uvs.push_back(t[k].x);   uvs.push_back(t[k].y);
            cols.push_back(col.r); cols.push_back(col.g); cols.push_back(col.b); cols.push_back(col.a);
        }
    }

    void AddBox(Vector3 center, float sx, float sy, float sz) {
        float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
        Vector3 p000{ center.x - hx, center.y - hy, center.z - hz };
        Vector3 p100{ center.x + hx, center.y - hy, center.z - hz };
        Vector3 p101{ center.x + hx, center.y - hy, center.z + hz };
        Vector3 p001{ center.x - hx, center.y - hy, center.z + hz };
        Vector3 p010{ center.x - hx, center.y + hy, center.z - hz };
        Vector3 p110{ center.x + hx, center.y + hy, center.z - hz };
        Vector3 p111{ center.x + hx, center.y + hy, center.z + hz };
        Vector3 p011{ center.x - hx, center.y + hy, center.z + hz };
        AddQuad(p010, p011, p111, p110); // Top (+Y)
        AddQuad(p000, p100, p101, p001); // Bottom (-Y)
        AddQuad(p001, p101, p111, p011); // Front (+Z)
        AddQuad(p100, p000, p010, p110); // Back (-Z)
        AddQuad(p101, p100, p110, p111); // Right (+X)
        AddQuad(p000, p001, p011, p010); // Left (-X)
    }

    // Quad whose normal always points away from the given interior point
    void AddQuadOut(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 inside) {
        Vector3 n = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
        Vector3 m = Vector3Scale(Vector3Add(Vector3Add(a, b), Vector3Add(c, d)), 0.25f);
        if (Vector3DotProduct(n, Vector3Subtract(m, inside)) >= 0.0f) AddQuad(a, b, c, d);
        else                                                          AddQuad(d, c, b, a);
    }

    void AddQuadUp(Vector3 a, Vector3 b, Vector3 c, Vector3 d) {
        AddQuadOut(a, b, c, d, { a.x, a.y - 100.0f, a.z });
    }

    void AddOctahedron(Vector3 c, float r, float h) {
        const Vector3 top{ c.x, c.y + h, c.z }, bot{ c.x, c.y - h, c.z };
        for (int i = 0; i < 4; ++i) {
            float a0 = i * PI * 0.5f, a1 = (i + 1) * PI * 0.5f;
            Vector3 p0{ c.x + std::cos(a0) * r, c.y, c.z + std::sin(a0) * r };
            Vector3 p1{ c.x + std::cos(a1) * r, c.y, c.z + std::sin(a1) * r };
            AddTri(p0, top, p1);
            AddTri(p1, bot, p0);
        }
    }

    void AddSlabRamp(Vector3 start, Vector3 end, float halfW, float thick) {
        Vector3 dir = Vector3Subtract(end, start);
        float hLen = std::hypot(dir.x, dir.z);
        if (hLen < 0.1f) return;
        const Vector3 lat{ -dir.z / hLen * halfW, 0.0f, dir.x / hLen * halfW };
        const Vector3 off{ 0.0f, -thick, 0.0f };
        const Vector3 t[4] = { Vector3Add(start, lat), Vector3Subtract(start, lat),
                               Vector3Subtract(end, lat), Vector3Add(end, lat) };
        Vector3 b[4];
        for (int i = 0; i < 4; ++i) b[i] = Vector3Add(t[i], off);
        const Vector3 mid = Vector3Add(Vector3Scale(Vector3Add(start, end), 0.5f), Vector3Scale(off, 0.5f));
        AddQuadOut(t[0], t[1], t[2], t[3], mid);
        AddQuadOut(b[0], b[1], b[2], b[3], mid);
        for (int i = 0; i < 4; ++i) {
            int k = (i + 1) % 4;
            AddQuadOut(t[i], t[k], b[k], b[i], mid);
        }
    }

    void AddPyramid(Vector3 baseCenter, float halfW, float halfD, float height) {
        Vector3 b0{ baseCenter.x - halfW, baseCenter.y, baseCenter.z - halfD };
        Vector3 b1{ baseCenter.x + halfW, baseCenter.y, baseCenter.z - halfD };
        Vector3 b2{ baseCenter.x + halfW, baseCenter.y, baseCenter.z + halfD };
        Vector3 b3{ baseCenter.x - halfW, baseCenter.y, baseCenter.z + halfD };
        Vector3 top{ baseCenter.x, baseCenter.y + height, baseCenter.z };
        AddTri(b0, b3, top);
        AddTri(b3, b2, top);
        AddTri(b2, b1, top);
        AddTri(b1, b0, top);
    }

    void AddCylinder(Vector3 baseCenter, float radius, float height, int segs) {
        float y0 = baseCenter.y;
        float y1 = baseCenter.y + height;
        for (int i = 0; i < segs; ++i) {
            float a0 = (static_cast<float>(i) / segs) * 2.0f * PI;
            float a1 = (static_cast<float>(i + 1) / segs) * 2.0f * PI;
            Vector3 p00{ baseCenter.x + std::cos(a0) * radius, y0, baseCenter.z + std::sin(a0) * radius };
            Vector3 p10{ baseCenter.x + std::cos(a1) * radius, y0, baseCenter.z + std::sin(a1) * radius };
            Vector3 p11{ p10.x, y1, p10.z };
            Vector3 p01{ p00.x, y1, p00.z };
            AddQuad(p00, p01, p11, p10);
            AddTri({ baseCenter.x, y1, baseCenter.z }, p11, p01);
        }
    }

    Model BuildModel() {
        Mesh m{};
        int vCount = static_cast<int>(verts.size() / 3);
        if (vCount <= 0) return Model{};
        m.vertexCount   = vCount;
        m.triangleCount = vCount / 3;
        m.vertices  = static_cast<float*>(MemAlloc(static_cast<unsigned int>(verts.size() * sizeof(float))));
        m.normals   = static_cast<float*>(MemAlloc(static_cast<unsigned int>(norms.size() * sizeof(float))));
        m.texcoords = static_cast<float*>(MemAlloc(static_cast<unsigned int>(uvs.size() * sizeof(float))));
        m.colors    = static_cast<unsigned char*>(MemAlloc(static_cast<unsigned int>(cols.size())));
        std::copy(verts.begin(), verts.end(), m.vertices);
        std::copy(norms.begin(), norms.end(), m.normals);
        std::copy(uvs.begin(),   uvs.end(),   m.texcoords);
        std::copy(cols.begin(),  cols.end(),  m.colors);
        UploadMesh(&m, false);
        return LoadModelFromMesh(m);
    }
};

} // namespace game
