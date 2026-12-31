#include "gfx.h"
#include "loading.h"

#include "raymath.h"
#include "rlgl.h"
#include "external/glad.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <unordered_map>

namespace game::gfx {

// ============================================================================
// Meshes
// ============================================================================

namespace {

uint32_t PackNormal(float x, float y, float z) {
    auto q = [](float v) { v = std::clamp(v, -1.0f, 1.0f) * 511.0f; return static_cast<uint32_t>(static_cast<int32_t>(v + (v < 0.0f ? -0.5f : 0.5f))) & 1023u; };
    return q(x) | (q(y) << 10) | (q(z) << 20);
}

// Finds identical records among the recent ones: what is shared (corners of a wall, rows of windows) is built together
template <size_t Words>
struct Welder {
    static constexpr uint32_t kSize = 1u << 13;
    std::vector<uint32_t> table = std::vector<uint32_t>(kSize, 0xFFFFFFFFu);
    template <typename Get>
    uint32_t Find(const uint32_t* key, uint32_t next, Get get) { // next is returned, and stored, when the record is new
        uint32_t h = 2166136261u;
        for (size_t k = 0; k < Words; ++k) h = (h ^ key[k]) * 0x9E3779B1u, h ^= h >> 15;
        uint32_t* way = &table[(h >> 4) & (kSize - 2)];
        for (int w = 0; w < 2; ++w) if (way[w] != 0xFFFFFFFFu && std::memcmp(get(way[w]), key, Words * 4) == 0) { const uint32_t id = way[w]; if (w) std::swap(way[0], way[1]); return id; }
        way[1] = way[0]; way[0] = next;
        return next;
    }
};

void Grow(Vector3& lo, Vector3& hi, const Vertex& v) {
    lo = { std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z) };
    hi = { std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z) };
}

void Attributes() {
    const int s = static_cast<int>(sizeof(Vertex));
    auto off = [](size_t o) { return reinterpret_cast<const void*>(o); };
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, s, off(0));
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, s, off(offsetof(Vertex, u)));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 4, GL_INT_2_10_10_10_REV, GL_TRUE, s, off(offsetof(Vertex, n)));
    glEnableVertexAttribArray(3); glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, s, off(offsetof(Vertex, c)));
}

constexpr Vector3 kHuge{ 1e30f, 1e30f, 1e30f };
constexpr size_t  kSlice = size_t(3) << 20; // Sent to the graphics card at once

} // namespace

Packed Pack(const std::vector<float>& pos, const std::vector<float>& nor, const std::vector<float>& uv, const std::vector<unsigned char>& col, Uv keep, float cell, bool sides) {
    static_assert(sizeof(Vertex) == 28);
    Packed out;
    const size_t tris = pos.size() / 9;
    if (tris == 0) return out;
    // 1. Which part each triangle belongs to
    std::vector<uint32_t> part(tris);
    std::unordered_map<int64_t, uint32_t> ids;
    std::vector<int64_t> keys;
    size_t kept = 0;
    for (size_t t = 0; t < tris; ++t) {
        const float* p = &pos[t * 9];
        const Vector3 a{ p[0], p[1], p[2] }, b{ p[3], p[4], p[5] }, c{ p[6], p[7], p[8] };
        if ((a.x == b.x && a.y == b.y && a.z == b.z) || (a.x == c.x && a.y == c.y && a.z == c.z) || (b.x == c.x && b.y == c.y && b.z == c.z)) { part[t] = 0xFFFFFFFFu; continue; } // Nothing to see
        int64_t key = 6;
        if (sides) {
            const Vector3 g = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
            auto flat = [](float u, float v, float w) { return u == v && u == w; };
            if (flat(a.x, b.x, c.x))      key = g.x > 0.0f ? 0 : 1;
            else if (flat(a.y, b.y, c.y)) key = g.y > 0.0f ? 2 : 3;
            else if (flat(a.z, b.z, c.z)) key = g.z > 0.0f ? 4 : 5;
        }
        if (cell > 0.0f) {
            const int64_t cx = static_cast<int64_t>(std::floor((a.x + b.x + c.x) / (3.0f * cell))) + 4096, cz = static_cast<int64_t>(std::floor((a.z + b.z + c.z) / (3.0f * cell))) + 4096;
            key += 16 * (cx * 8192 + cz);
        }
        const auto [it, fresh] = ids.try_emplace(key, static_cast<uint32_t>(keys.size()));
        if (fresh) keys.push_back(key);
        part[t] = it->second;
        ++kept;
    }
    // 2. Triangles in the order of the parts
    std::vector<uint32_t> order(keys.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<uint32_t>(i);
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return keys[a] < keys[b]; });
    out.parts.resize(keys.size());
    std::vector<uint32_t> rank(keys.size()), at(keys.size());
    for (size_t i = 0; i < order.size(); ++i) { rank[order[i]] = static_cast<uint32_t>(i); out.parts[i].dir = static_cast<int>(keys[order[i]] % 16) == 6 ? -1 : static_cast<int>(keys[order[i]] % 16); out.parts[i].lo = kHuge; out.parts[i].hi = Vector3Negate(kHuge); }
    for (size_t t = 0; t < tris; ++t) if (part[t] != 0xFFFFFFFFu) out.parts[rank[part[t]]].count += 3;
    uint32_t sum = 0;
    for (size_t i = 0; i < out.parts.size(); ++i) { out.parts[i].first = at[i] = sum; sum += out.parts[i].count; }
    std::vector<uint32_t> sorted(kept);
    for (size_t t = 0; t < tris; ++t) if (part[t] != 0xFFFFFFFFu) { uint32_t& k = at[rank[part[t]]]; sorted[k / 3] = static_cast<uint32_t>(t); k += 3; }
    // 3. Shared vertices
    out.idx.reserve(kept * 3); out.depthIdx.reserve(kept * 3); out.v.reserve(kept * 2);
    Welder<7> full;
    Welder<3> place;
    out.lo = kHuge; out.hi = Vector3Negate(kHuge);
    size_t pi = 0;
    for (size_t s = 0; s < sorted.size(); ++s) {
        while (s * 3 >= out.parts[pi].first + out.parts[pi].count) ++pi;
        for (size_t k = 0; k < 3; ++k) {
            const size_t q = static_cast<size_t>(sorted[s]) * 3 + k;
            Vertex v;
            v.x = pos[q * 3] + 0.0f; v.y = pos[q * 3 + 1] + 0.0f; v.z = pos[q * 3 + 2] + 0.0f; // + 0: no negative zero
            v.n = PackNormal(nor[q * 3], nor[q * 3 + 1], nor[q * 3 + 2]);
            const bool useful = keep == Uv::Keep || (keep == Uv::WallsOnly && col[q * 4 + 3] < 230);
            v.u = useful ? uv[q * 2] + 0.0f : 0.0f; v.v = useful ? uv[q * 2 + 1] + 0.0f : 0.0f;
            std::memcpy(v.c, &col[q * 4], 4);
            uint32_t key[7];
            std::memcpy(key, &v, sizeof(key));
            const uint32_t next = static_cast<uint32_t>(out.v.size()), id = full.Find(key, next, [&](uint32_t i) { return reinterpret_cast<const uint32_t*>(&out.v[i]); });
            if (id == next) out.v.push_back(v);
            out.idx.push_back(id);
            out.depthIdx.push_back(place.Find(key, id, [&](uint32_t i) { return reinterpret_cast<const uint32_t*>(&out.v[i]); }));
            Grow(out.parts[pi].lo, out.parts[pi].hi, v);
        }
    }
    for (const Part& p : out.parts) { out.lo = Vector3Min(out.lo, p.lo); out.hi = Vector3Max(out.hi, p.hi); }
    return out;
}

namespace {
// Scratch target of a worker that has its own access to the graphics card
struct Scratch { unsigned int fbo = 0, color = 0, depth = 0, vao = 0, plain = 0, warm[3] = {}, rb[5] = {}, warmVao = 0, warmVbo = 0; };
thread_local Scratch tScratch;
std::function<void()> gBindAll;

bool UseScratch() {
    Scratch& s = tScratch;
    if (!s.fbo) {
        glGenVertexArrays(1, &s.vao); glGenFramebuffers(1, &s.fbo);
        glGenRenderbuffers(1, &s.color); glGenRenderbuffers(1, &s.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, s.color); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA16F, 8, 8);
        glBindRenderbuffer(GL_RENDERBUFFER, s.depth); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, 8, 8);
        glBindFramebuffer(GL_FRAMEBUFFER, s.fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s.color);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s.depth);
        const char* vs = "#version 330\nlayout(location=0) in vec3 p;\nvoid main() { gl_Position = vec4(p * 0.0, 1.0); }\n";
        const char* fs = "#version 330\nvoid main() {}\n";
        const unsigned int a = glCreateShader(GL_VERTEX_SHADER), b = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(a, 1, &vs, nullptr); glCompileShader(a);
        glShaderSource(b, 1, &fs, nullptr); glCompileShader(b);
        s.plain = glCreateProgram();
        glAttachShader(s.plain, a); glAttachShader(s.plain, b); glLinkProgram(s.plain);
        glDeleteShader(a); glDeleteShader(b);
        glEnable(GL_DEPTH_TEST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, s.fbo);
    glViewport(0, 0, 8, 8);
    glBindVertexArray(s.vao);
    return true;
}

// Many drivers only move a buffer to the memory of the card when something is drawn with it: done here, not in the first picture
void TouchBuffers(unsigned int vbo, unsigned int ibo, bool wide) {
    UseScratch();
    glUseProgram(tScratch.plain);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glDrawElements(GL_TRIANGLES, 3, wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, nullptr);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}
} // namespace

void SetBinder(std::function<void()> bind) { gBindAll = std::move(bind); }

// And many finish a shader the first time it draws
void WarmShader(unsigned int program, bool shadow) {
    if (!bg::HasContext() || !program) return;
    UseScratch();
    Scratch& s = tScratch;
    if (!s.warmVao) { // The three kinds of picture the game draws into: smoothed scene, plain one (mirror, garage), shadows
        glGenFramebuffers(3, s.warm); glGenRenderbuffers(5, s.rb);
        auto store = [&](int k, int samples, GLenum kind) {
            glBindRenderbuffer(GL_RENDERBUFFER, s.rb[k]);
            if (samples) glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, kind, 16, 16); else glRenderbufferStorage(GL_RENDERBUFFER, kind, 16, 16);
        };
        store(0, 4, GL_RGBA16F); store(1, 4, GL_DEPTH_COMPONENT24); store(2, 0, GL_RGBA8); store(3, 0, GL_DEPTH_COMPONENT24); store(4, 0, GL_DEPTH_COMPONENT24);
        const int color[3] = { 0, 2, -1 }, depth[3] = { 1, 3, 4 };
        for (int k = 0; k < 3; ++k) {
            glBindFramebuffer(GL_FRAMEBUFFER, s.warm[k]);
            if (color[k] >= 0) glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s.rb[color[k]]);
            else { glDrawBuffer(GL_NONE); glReadBuffer(GL_NONE); }
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s.rb[depth[k]]);
        }
        Vertex v[3]{};
        v[1].x = 1.0f; v[2].y = 1.0f;
        glGenVertexArrays(1, &s.warmVao); glGenBuffers(1, &s.warmVbo);
        glBindVertexArray(s.warmVao);
        glBindBuffer(GL_ARRAY_BUFFER, s.warmVbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
        Attributes();
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
    if (gBindAll) gBindAll();
    glBindVertexArray(s.warmVao);
    glUseProgram(program);
    glViewport(0, 0, 16, 16);
    glEnable(GL_CULL_FACE); glDepthFunc(GL_LEQUAL);
    for (int k = 0; k < 3; ++k) {
        if ((k == 2) != shadow) continue;
        glBindFramebuffer(GL_FRAMEBUFFER, s.warm[k]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glUseProgram(0);
    glBindVertexArray(0);
    while (glGetError() != GL_NO_ERROR) {} // A shader without its textures yet may refuse: no harm
}

void DropScratch() {
    Scratch& s = tScratch;
    if (!s.fbo) return;
    glDeleteFramebuffers(1, &s.fbo); glDeleteRenderbuffers(1, &s.color); glDeleteRenderbuffers(1, &s.depth);
    glDeleteVertexArrays(1, &s.vao); glDeleteProgram(s.plain);
    if (s.warmVao) { glDeleteFramebuffers(3, s.warm); glDeleteRenderbuffers(5, s.rb); glDeleteVertexArrays(1, &s.warmVao); glDeleteBuffers(1, &s.warmVbo); }
    s = Scratch{};
}

void Attach(CityMesh& m) {
    if (m.vao || !m.vbo) return;
    glGenVertexArrays(1, &m.vao);
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    Attributes();
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ibo);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

CityMesh Upload(const Packed& p, bool later) {
    CityMesh m;
    if (p.idx.empty()) return m;
    m.parts = p.parts; m.lo = p.lo; m.hi = p.hi;
    m.wide = p.v.size() > 65536;
    m.depthBase = static_cast<uint32_t>(p.idx.size());
    const size_t n = p.idx.size(), w = m.wide ? 4 : 2, vBytes = p.v.size() * sizeof(Vertex);
    std::vector<uint8_t> idx(2 * n * w);
    if (m.wide) { std::memcpy(idx.data(), p.idx.data(), n * 4); std::memcpy(idx.data() + n * 4, p.depthIdx.data(), n * 4); }
    else {
        uint16_t* s = reinterpret_cast<uint16_t*>(idx.data());
        for (size_t i = 0; i < n; ++i) { s[i] = static_cast<uint16_t>(p.idx[i]); s[n + i] = static_cast<uint16_t>(p.depthIdx[i]); }
    }
    const bool whole = bg::HasContext() || vBytes + idx.size() <= kSlice;
    bg::OnGpu([&] {
        glGenBuffers(1, &m.vbo); glGenBuffers(1, &m.ibo);
        glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vBytes), whole ? p.v.data() : nullptr, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, m.ibo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size()), whole ? idx.data() : nullptr, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        if (bg::HasContext()) TouchBuffers(m.vbo, m.ibo, m.wide);
    });
    if (!whole) { // A big one goes in several times
        auto send = [](unsigned int id, const void* data, size_t bytes) {
            for (size_t at = 0; at < bytes; at += kSlice) bg::OnMain([&] {
                glBindBuffer(GL_ARRAY_BUFFER, id);
                glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(at), static_cast<GLsizeiptr>(std::min(kSlice, bytes - at)), static_cast<const uint8_t*>(data) + at);
                glBindBuffer(GL_ARRAY_BUFFER, 0);
            });
        };
        send(m.vbo, p.v.data(), vBytes);
        send(m.ibo, idx.data(), idx.size());
    }
    if (!later) bg::OnMain([&] { Attach(m); });
    m.bytes = vBytes + idx.size();
    return m;
}

void Free(CityMesh& m) {
    if (m.vao) glDeleteVertexArrays(1, &m.vao);
    if (m.vbo) { glDeleteBuffers(1, &m.vbo); glDeleteBuffers(1, &m.ibo); }
    m = CityMesh{};
}

Model BuildModel(const std::vector<float>& pos, const std::vector<float>& nor, const std::vector<float>& uv, const std::vector<unsigned char>& col, bool leafUvOnly) {
    if (pos.empty()) return Model{};
    std::vector<float> uv2;
    if (leafUvOnly) { uv2 = uv; for (size_t i = 0; i + 1 < uv2.size(); i += 2) if (uv2[i] < 9.0f) uv2[i] = uv2[i + 1] = 0.0f; }
    const Packed p = Pack(pos, nor, leafUvOnly ? uv2 : uv, col, Uv::Keep, 0.0f, false);
    if (p.idx.empty()) return Model{};
    // 16-bit indices: a big object is cut into several meshes
    Model model{};
    model.transform = MatrixIdentity();
    std::vector<Mesh> meshes;
    size_t t = 0;
    while (t < p.idx.size()) {
        std::vector<Vertex> v;
        std::vector<uint16_t> idx;
        std::unordered_map<uint32_t, uint16_t> local;
        const bool whole = p.v.size() <= 65535;
        if (whole) { v = p.v; idx.assign(p.idx.begin(), p.idx.end()); t = p.idx.size(); }
        else for (; t < p.idx.size() && v.size() < 65500; t += 3) for (size_t k = 0; k < 3; ++k) {
            const auto [it, fresh] = local.try_emplace(p.idx[t + k], static_cast<uint16_t>(v.size()));
            if (fresh) v.push_back(p.v[p.idx[t + k]]);
            idx.push_back(it->second);
        }
        Mesh m{};
        m.vertexCount = static_cast<int>(v.size()); m.triangleCount = static_cast<int>(idx.size() / 3);
        m.vboId   = static_cast<unsigned int*>(MemAlloc(16 * sizeof(unsigned int)));
        m.indices = static_cast<unsigned short*>(MemAlloc(sizeof(unsigned short))); // Only tells raylib that there are indices
        bg::OnGpu([&] {
        glGenBuffers(1, &m.vboId[0]); glGenBuffers(1, &m.vboId[1]);
        glBindBuffer(GL_ARRAY_BUFFER, m.vboId[0]);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(Vertex)), v.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, m.vboId[1]);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * 2), idx.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        if (bg::HasContext()) TouchBuffers(m.vboId[0], m.vboId[1], false);
        });
        bg::OnMain([&] {
        glGenVertexArrays(1, &m.vaoId);
        glBindVertexArray(m.vaoId);
        glBindBuffer(GL_ARRAY_BUFFER, m.vboId[0]);
        Attributes();
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.vboId[1]);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        });
        m.tangents = static_cast<float*>(MemAlloc(6 * sizeof(float))); // Not used by the shaders: holds the box, with room for dents and wind
        const float pad = 0.6f, box[6] = { p.lo.x - pad, p.lo.y - pad, p.lo.z - pad, p.hi.x + pad, p.hi.y + pad, p.hi.z + pad };
        std::memcpy(m.tangents, box, sizeof(box));
        meshes.push_back(m);
    }
    model.meshCount = static_cast<int>(meshes.size());
    model.meshes    = static_cast<Mesh*>(MemAlloc(static_cast<unsigned int>(meshes.size() * sizeof(Mesh))));
    std::copy(meshes.begin(), meshes.end(), model.meshes);
    model.materialCount = 1;
    model.materials     = static_cast<Material*>(MemAlloc(sizeof(Material)));
    model.materials[0]  = LoadMaterialDefault();
    model.meshMaterial  = static_cast<int*>(MemAlloc(static_cast<unsigned int>(meshes.size() * sizeof(int))));
    return model;
}

// ============================================================================
// Shaders
// ============================================================================

namespace {

enum Prog { kBase = 0, kGround, kFacade, kFacadeHurt, kFacadeMirror, kProp, kWater, kPaint, kCarPart, kFamily, // Then the same ones for the standard rendering, then for the realistic one with cel-shading
            kDepth = 3 * kFamily, kDepthCut, kGlowing, kProgCount };

struct Slot { std::string name; int type = 0, count = 0; bool matrix = false; std::vector<uint8_t> data; uint32_t version = 0; };
struct Program {
    unsigned int id = 0, vs = 0, fs = 0;
    bool checked = false, broken = false;
    int  mvp = -1, model = -1, normal = -1, diffuse = -1;
    std::vector<int>      loc;
    std::vector<uint32_t> seen;
    uint32_t              all = 0;
};

Program                   gProg[kProgCount];
std::atomic<bool>         gBusy[3] = {}; // This family of shaders is being prepared by a worker
std::vector<Slot>         gSlots;
std::vector<int>          gSlotOf;      // Location in the main shader -> slot
uint32_t                  gVersion = 1;
std::string               gVS, gFS;
std::function<void(Shader)> gSamplers;
bool                      gAdvanced = false, gCel = false, gPhotos = false, gDamaged = false;
Pass                      gPass = Pass::Main;
float                     gMode = 0.0f, gRetro = 0.0f;

void Replace(std::string& s, const std::string& a, const std::string& b) {
    for (size_t i = s.find(a); i != std::string::npos; i = s.find(a, i + b.size())) s.replace(i, a.size(), b);
}

const char* kDepthVS = "#version 330\nin vec3 vertexPosition;\nuniform mat4 mvp;\nvoid main() { gl_Position = mvp * vec4(vertexPosition, 1.0); }\n";
const char* kDepthFS = "#version 330\nvoid main() {}\n";
const char* kGlowVS  = "#version 330\nin vec3 vertexPosition;\nin vec4 vertexColor;\nuniform mat4 mvp;\nuniform vec4 colDiffuse;\nout vec4 col;\n"
                       "void main() { col = vertexColor * colDiffuse; gl_Position = mvp * vec4(vertexPosition, 1.0); }\n";
const char* kGlowFS  = "#version 330\nin vec4 col;\nout vec4 finalColor;\nvoid main() { finalColor = col; }\n";

// What a material never uses becomes a constant: the driver removes the code that depends on it
std::string Specialise(int prog) {
    const bool adv = prog / kFamily != 1, cel = prog / kFamily == 2; // kDepthCut counts as advanced
    const int  k   = prog % kFamily;
    std::vector<std::pair<std::string, std::string>> r;
    auto is = [&](const char* a, const char* b) { r.emplace_back(a, b); };
    is("texture(texture0, fragTexCoord)", "vec4(1.0)");
    is("uSnow.x", "0.0"); is("uSnow.y", "0.0"); is("uWeatherExtra.z", "0.0");
    if (prog == kDepthCut) is("uShadow.x", "1.0");
    else {
        is("uShadow.x", "0.0");
        is("uReal.x", adv ? "1.0" : "0.0");
        if (adv) { is("(uRenderFlags.x > 0.5)", "true"); is("uStyle.x", cel ? "1.0" : "0.0"); }
        if (adv && gPhotos) is("textureLod(uPhoto, vec3(0.5, 0.5, layer), 9.0).a > 0.02", "true");
        if (k != kFacadeHurt) {
            for (const char* u : { "uSlice.z", "uBite.w", "uFacade.x" }) is(u, "0.0");
            is("uHoleN", "0");
        }
        const bool city = k == kGround || k == kFacade || k == kFacadeHurt || k == kFacadeMirror || k == kWater;
        if (city) {
            for (const char* u : { "uCarDamage.x", "uCarDamage.y", "uCarDamage.z", "uCarDamage.w", "uCarDamageFx.x", "uRenderFlags.y" }) is(u, "0.0");
            if (k != kWater) is("if (base.a < 0.05) discard;", "");
        }
        if (k == kFacade || k == kFacadeHurt || k == kFacadeMirror) { is("uRenderFlags.w", "0.0"); is("uWeatherExtra.y", "0.0"); is("uRenderFlags.z", "8.0"); }
        if (k == kFacadeMirror) { is("uReal.w", "1.0"); is("uReal.y", "0.0"); is("uShadow.y", "0.0"); is("uOccN", "0"); }
        else if (city) is("uReal.w", "0.0");
        if (k == kGround) is("uRenderFlags.z", "7.0");
        if (k == kWater)  is("uRenderFlags.z", "3.0");
        if (k == kProp)   { is("uRenderFlags.z", "0.0"); is("uWeatherExtra.y", "0.0"); }
        if (k == kPaint)  { is("uRenderFlags.z", "9.0"); is("uWeatherExtra.y", "0.0"); }
        if (k == kCarPart) { is("(matMode > 6.5 && matMode < 7.5)", "false"); is("(matMode > 7.5 && matMode < 8.5)", "false"); is("uWeatherExtra.y", "0.0"); is("(uRenderFlags.z < 0.5 && uRenderFlags.w > 0.2 && uRenderFlags.w < 0.5 && fragTexCoord.x > 9.5)", "false"); }
    }
    std::string out;
    size_t at = 0;
    while (at < gFS.size()) { // Declarations stay as they are
        size_t end = gFS.find('\n', at);
        if (end == std::string::npos) end = gFS.size() - 1;
        std::string line = gFS.substr(at, end - at + 1);
        if (line.compare(0, 8, "uniform ") != 0) for (const auto& [a, b] : r) Replace(line, a, b);
        out += line;
        at = end + 1;
    }
    return out;
}

const char* SkipBlank(const char* s) { while (*s == '\n' || *s == ' ') ++s; return s; }

struct Pending { unsigned int id = 0, vs = 0, fs = 0; };
std::unordered_map<std::string, Pending> gPending; // Only touched where OnGpu runs

// Can the driver say "not finished yet" instead of making everybody wait?
bool SaysWhenDone() {
    static const bool yes = [] {
        int n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (int i = 0; i < n; ++i) {
            const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<unsigned int>(i)));
            if (e && (std::strcmp(e, "GL_KHR_parallel_shader_compile") == 0 || std::strcmp(e, "GL_ARB_parallel_shader_compile") == 0)) return true;
        }
        return false;
    }();
    return yes;
}

// From a worker: comes back once the driver has linked these programs
void AwaitLink(const std::vector<unsigned int>& ids) {
    if (!bg::InWorker() || bg::HasContext()) return; // Its own access: only this worker waits
    while (true) {
        bool done = true;
        bg::OnGpu([&] {
            if (!SaysWhenDone()) return;
            for (unsigned int id : ids) { int ok = 1; glGetProgramiv(id, 0x91B1, &ok); done = done && ok; } // GL_COMPLETION_STATUS_KHR
        });
        if (done) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
}

// Asks for the compilation without waiting for it: drivers work on several shaders at once
void Start(int k) {
    Program& p = gProg[k];
    if (p.id || p.broken || k % kFamily == kBase) { if (k != kDepth || p.id || p.broken) return; }
    std::string vs, fs;
    if (k == kDepth)        { vs = kDepthVS; fs = kDepthFS; }
    else if (k == kGlowing) { vs = kGlowVS;  fs = kGlowFS; }
    else                    { vs = gVS;      fs = Specialise(k); }
    p.vs = glCreateShader(GL_VERTEX_SHADER); p.fs = glCreateShader(GL_FRAGMENT_SHADER);
    const char* a = SkipBlank(vs.c_str()); const char* b = SkipBlank(fs.c_str());
    glShaderSource(p.vs, 1, &a, nullptr); glCompileShader(p.vs);
    glShaderSource(p.fs, 1, &b, nullptr); glCompileShader(p.fs);
    p.id = glCreateProgram();
    glAttachShader(p.id, p.vs); glAttachShader(p.id, p.fs);
    glBindAttribLocation(p.id, 0, "vertexPosition"); glBindAttribLocation(p.id, 1, "vertexTexCoord");
    glBindAttribLocation(p.id, 2, "vertexNormal");   glBindAttribLocation(p.id, 3, "vertexColor");
    glLinkProgram(p.id);
}

void Locate(Program& p) {
    p.mvp = glGetUniformLocation(p.id, "mvp");          p.model = glGetUniformLocation(p.id, "matModel");
    p.normal = glGetUniformLocation(p.id, "matNormal"); p.diffuse = glGetUniformLocation(p.id, "colDiffuse");
    p.loc.resize(gSlots.size()); p.seen.assign(gSlots.size(), 0); p.all = 0;
    for (size_t i = 0; i < gSlots.size(); ++i) p.loc[i] = glGetUniformLocation(p.id, gSlots[i].name.c_str());
    p.checked = true;
}

bool Check(int k) {
    Program& p = gProg[k];
    if (p.checked) return !p.broken;
    if (!p.id) Start(k);
    int ok = 0;
    if (p.id) glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[600] = {};
        if (p.fs) glGetShaderInfoLog(p.fs, sizeof(log) - 1, nullptr, log);
        TraceLog(LOG_WARNING, "[GFX] Shader %d refused, the general one is used instead: %s", k, log);
    }
    if (p.vs) { glDeleteShader(p.vs); glDeleteShader(p.fs); p.vs = p.fs = 0; }
    p.checked = true; p.broken = !ok;
    if (!ok) { if (p.id) glDeleteProgram(p.id); p.id = 0; return false; }
    Locate(p);
    if (k != kDepth && k != kGlowing && gSamplers) { Shader s{}; s.id = p.id; gSamplers(s); }
    WarmShader(p.id, false);
    if (k == kDepth || k == kDepthCut) WarmShader(p.id, true);
    return true;
}

void Send(int loc, const Slot& s) {
    const float* f = reinterpret_cast<const float*>(s.data.data());
    if (s.matrix) { glUniformMatrix4fv(loc, s.count, GL_FALSE, f); return; }
    switch (s.type) {
    case SHADER_UNIFORM_FLOAT: glUniform1fv(loc, s.count, f); break;
    case SHADER_UNIFORM_VEC2:  glUniform2fv(loc, s.count, f); break;
    case SHADER_UNIFORM_VEC3:  glUniform3fv(loc, s.count, f); break;
    case SHADER_UNIFORM_VEC4:  glUniform4fv(loc, s.count, f); break;
    default:                   glUniform1iv(loc, s.count, reinterpret_cast<const int*>(s.data.data())); break;
    }
}

// The program in use, with every value up to date
void Use(Program& p) {
    glUseProgram(p.id);
    if (p.all == gVersion) return;
    for (size_t i = 0; i < gSlots.size(); ++i) {
        const Slot& s = gSlots[i];
        if (s.version == p.seen[i]) continue;
        p.seen[i] = s.version;
        if (p.loc[i] >= 0) Send(p.loc[i], s);
    }
    p.all = gVersion;
}

// The standard shaders do both with and without cel-shading
int Choose() {
    if (gPass == Pass::Shadow) return gDamaged || (gMode < 0.5f && gRetro > 0.2f && gRetro < 0.5f) ? kDepthCut : kDepth;
    int k = kBase;
    if (gMode < 0.5f)      k = kProp;
    else if (gMode < 2.5f) k = kBase; // Glowing garlands: few pixels
    else if (gMode < 3.5f) k = kWater;
    else if (gMode < 6.5f) k = kCarPart;
    else if (gMode < 7.5f) k = kGround;
    else if (gMode < 8.5f) k = gDamaged ? kFacadeHurt : (gPass == Pass::Mirror ? kFacadeMirror : kFacade);
    else                   k = kPaint;
    if (gPass == Pass::Mirror && gDamaged && gMode > 7.5f && gMode < 8.5f) k = kBase;
    return k == kBase ? kBase : k + FamilyOf(gAdvanced, gCel) * static_cast<int>(kFamily);
}

Program& Current() {
    const int k = Choose();
    if (k != kBase && !(k < kDepth && gBusy[k / kFamily]) && Check(k)) return gProg[k]; // Still being prepared: the general one does it all
    return gProg[kBase];
}

void BindWhite(const Program& p) { // Only the general shader still reads a texture
    if (&p != &gProg[kBase]) return;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, rlGetTextureIdDefault());
}

void Transform(const Program& p, const Matrix& model, Color tint, Matrix* outMvp = nullptr) {
    const Matrix mvp = MatrixMultiply(MatrixMultiply(model, rlGetMatrixModelview()), rlGetMatrixProjection());
    if (outMvp) *outMvp = mvp;
    if (p.mvp >= 0)     glUniformMatrix4fv(p.mvp, 1, GL_FALSE, MatrixToFloat(mvp));
    if (p.model >= 0)   glUniformMatrix4fv(p.model, 1, GL_FALSE, MatrixToFloat(model));
    if (p.normal >= 0)  glUniformMatrix4fv(p.normal, 1, GL_FALSE, MatrixToFloat(MatrixTranspose(MatrixInvert(model))));
    if (p.diffuse >= 0) glUniform4f(p.diffuse, tint.r / 255.0f, tint.g / 255.0f, tint.b / 255.0f, tint.a / 255.0f);
}

} // namespace

std::string CardName() {
    const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER)); const char* v = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    return std::string(r ? r : "?") + ", " + (v ? v : "?");
}

void StartShader(const char* vs, const char* fs) {
    if (!bg::InWorker()) return;
    bg::OnGpu([&] {
        Pending p;
        p.vs = glCreateShader(GL_VERTEX_SHADER); p.fs = glCreateShader(GL_FRAGMENT_SHADER);
        const char* a = SkipBlank(vs); const char* b = SkipBlank(fs);
        glShaderSource(p.vs, 1, &a, nullptr); glCompileShader(p.vs);
        glShaderSource(p.fs, 1, &b, nullptr); glCompileShader(p.fs);
        p.id = glCreateProgram();
        glAttachShader(p.id, p.vs); glAttachShader(p.id, p.fs);
        const char* names[6] = { "vertexPosition", "vertexTexCoord", "vertexNormal", "vertexColor", "vertexTangent", "vertexTexCoord2" }; // Same places as raylib
        for (unsigned int k = 0; k < 6; ++k) glBindAttribLocation(p.id, k, names[k]);
        glLinkProgram(p.id);
        gPending[std::string(vs) + '\1' + fs] = p;
    });
}

Shader LoadShader(const char* vs, const char* fs) {
    if (!bg::InWorker()) return LoadShaderFromMemory(vs, fs);
    const std::string key = std::string(vs) + '\1' + fs;
    Pending p;
    auto take = [&] { bg::OnGpu([&] { const auto it = gPending.find(key); if (it != gPending.end()) { p = it->second; gPending.erase(it); } }); };
    take();
    if (!p.id) { StartShader(vs, fs); take(); }
    AwaitLink({ p.id });
    Shader out{};
    bg::OnGpu([&] {
        int ok = 0;
        glGetProgramiv(p.id, GL_LINK_STATUS, &ok);
        glDeleteShader(p.vs); glDeleteShader(p.fs);
        if (!ok) { glDeleteProgram(p.id); out = LoadShaderFromMemory(vs, fs); return; } // raylib says why
        out.id   = p.id;
        out.locs = static_cast<int*>(MemAlloc(RL_MAX_SHADER_LOCATIONS * sizeof(int)));
        for (int i = 0; i < RL_MAX_SHADER_LOCATIONS; ++i) out.locs[i] = -1;
        auto att = [&](int slot, const char* n) { out.locs[slot] = glGetAttribLocation(p.id, n); };
        auto uni = [&](int slot, const char* n) { out.locs[slot] = glGetUniformLocation(p.id, n); };
        att(SHADER_LOC_VERTEX_POSITION, "vertexPosition"); att(SHADER_LOC_VERTEX_TEXCOORD01, "vertexTexCoord"); att(SHADER_LOC_VERTEX_TEXCOORD02, "vertexTexCoord2");
        att(SHADER_LOC_VERTEX_NORMAL, "vertexNormal"); att(SHADER_LOC_VERTEX_TANGENT, "vertexTangent"); att(SHADER_LOC_VERTEX_COLOR, "vertexColor");
        uni(SHADER_LOC_MATRIX_MVP, "mvp"); uni(SHADER_LOC_MATRIX_VIEW, "matView"); uni(SHADER_LOC_MATRIX_PROJECTION, "matProjection");
        uni(SHADER_LOC_MATRIX_MODEL, "matModel"); uni(SHADER_LOC_MATRIX_NORMAL, "matNormal");
        uni(SHADER_LOC_COLOR_DIFFUSE, "colDiffuse"); uni(SHADER_LOC_MAP_DIFFUSE, "texture0"); uni(SHADER_LOC_MAP_SPECULAR, "texture1"); uni(SHADER_LOC_MAP_NORMAL, "texture2");
        WarmShader(out.id);
    });
    return out;
}

void InitLit(Shader base, const char* vs, const char* fs, std::function<void(Shader)> samplers) {
    gVS = vs; gFS = fs; gSamplers = std::move(samplers);
    gSlots.clear(); gSlotOf.clear();
    int n = 0;
    glGetProgramiv(base.id, GL_ACTIVE_UNIFORMS, &n);
    for (int i = 0; i < n; ++i) {
        char name[128] = {};
        int size = 0; unsigned int type = 0;
        glGetActiveUniform(base.id, static_cast<unsigned int>(i), sizeof(name) - 1, nullptr, &size, &type, name);
        const int loc = glGetUniformLocation(base.id, name);
        if (loc < 0) continue;
        if (static_cast<size_t>(loc) >= gSlotOf.size()) gSlotOf.resize(static_cast<size_t>(loc) + 1, -1);
        gSlotOf[static_cast<size_t>(loc)] = static_cast<int>(gSlots.size());
        Slot s; s.name = name;
        gSlots.push_back(s);
    }
    gProg[kBase].id = base.id;
    Locate(gProg[kBase]);
    Start(kDepth); Start(kDepthCut); Start(kGlowing);
}

void ShutdownLit() {
    for (int k = 0; k < kProgCount; ++k) {
        if (k != kBase && gProg[k].id) glDeleteProgram(gProg[k].id);
        gProg[k] = Program{};
    }
}

void SetLit(int loc, const void* value, int type, int count) {
    if (loc < 0 || static_cast<size_t>(loc) >= gSlotOf.size() || gSlotOf[static_cast<size_t>(loc)] < 0) return;
    Slot& s = gSlots[static_cast<size_t>(gSlotOf[static_cast<size_t>(loc)])];
    static const size_t kWords[4] = { 1, 2, 3, 4 };
    const size_t bytes = 4 * static_cast<size_t>(count) * (type <= SHADER_UNIFORM_VEC4 ? kWords[type] : 1);
    if (s.version && s.type == type && s.count == count && s.data.size() == bytes && std::memcmp(s.data.data(), value, bytes) == 0) return;
    s.type = type; s.count = count; s.matrix = false;
    s.data.assign(static_cast<const uint8_t*>(value), static_cast<const uint8_t*>(value) + bytes);
    s.version = ++gVersion;
}

void GetLit(int loc, void* value, int bytes) {
    if (loc < 0 || static_cast<size_t>(loc) >= gSlotOf.size() || gSlotOf[static_cast<size_t>(loc)] < 0) return;
    const Slot& s = gSlots[static_cast<size_t>(gSlotOf[static_cast<size_t>(loc)])];
    if (s.data.size() >= static_cast<size_t>(bytes)) std::memcpy(value, s.data.data(), static_cast<size_t>(bytes));
}

void SetLitMatrix(int loc, const Matrix& m) {
    if (loc < 0 || static_cast<size_t>(loc) >= gSlotOf.size() || gSlotOf[static_cast<size_t>(loc)] < 0) return;
    Slot& s = gSlots[static_cast<size_t>(gSlotOf[static_cast<size_t>(loc)])];
    const float16 f = MatrixToFloatV(m);
    if (s.version && s.matrix && s.data.size() == sizeof(f.v) && std::memcmp(s.data.data(), f.v, sizeof(f.v)) == 0) return;
    s.count = 1; s.matrix = true;
    s.data.assign(reinterpret_cast<const uint8_t*>(f.v), reinterpret_cast<const uint8_t*>(f.v) + sizeof(f.v));
    s.version = ++gVersion;
}

void FlushBase() { if (gProg[kBase].id) Use(gProg[kBase]); }

void PrepareLit(int family, bool photos) {
    gPhotos = photos;
    if (gFS.empty()) return;
    for (int k = kGround; k < kFamily; ++k) bg::OnGpu([&] { Start(k + family * static_cast<int>(kFamily)); });
}

void FinishLit() {
    if (gFS.empty()) return;
    int left = 0, done = 0;
    for (int k = kGround; k < kProgCount; ++k) left += (gProg[k].id && !gProg[k].checked) ? 1 : 0;
    for (int k = kGround; k < kProgCount; ++k) if (gProg[k].id && !gProg[k].checked) {
        LoadTick("Preparation de la lumiere", 0.80f + 0.19f * static_cast<float>(done++) / static_cast<float>(left));
        AwaitLink({ gProg[k].id });
        bg::OnGpu([&] { Check(k); });
    }
}

void PrepareOther(int f) {
    if (gFS.empty()) { gBusy[f] = false; return; }
    for (int k = kGround; k < kFamily && !bg::Leaving(); ++k) { // One at a time, between two pictures
        const int id = k + f * static_cast<int>(kFamily);
        bg::OnGpu([&] { Start(id); });
        if (gProg[id].id && !gProg[id].checked) AwaitLink({ gProg[id].id });
        bg::OnGpu([&] { Check(id); });
    }
    if (bg::HasContext()) glFinish();
    gBusy[f] = false;
}

bool OtherBusy() { return gBusy[0] || gBusy[1] || gBusy[2]; }

void ReserveOther(int family) { gBusy[family] = true; }

void SetFamily(bool advanced, bool cel) { gAdvanced = advanced; gCel = cel; }
void SetPass(Pass p) { gPass = p; }
void SetMaterial(float mode, float retro) { gMode = mode; gRetro = retro; }
void SetDamaged(bool cut) { gDamaged = cut; }

// ============================================================================
// Drawing
// ============================================================================

namespace {
void DrawAt(const Model& m, const Matrix& place, Color tint) {
    if (m.meshCount <= 0) return;
    const Matrix model = MatrixMultiply(MatrixMultiply(m.transform, place), rlGetMatrixTransform());
    const unsigned int shader = m.materials[0].shader.id;
    if (shader != gProg[kBase].id && shader != rlGetShaderIdDefault()) { // Ink, sky: raylib does it
        ::DrawModelEx(m, { 0, 0, 0 }, { 0, 1, 0 }, 0.0f, { 1, 1, 1 }, tint);
        return;
    }
    if (const float* b = m.meshes[0].tangents) {
        const Matrix mvp = MatrixMultiply(MatrixMultiply(model, rlGetMatrixModelview()), rlGetMatrixProjection());
        if (!BoxInView(mvp, { b[0], b[1], b[2] }, { b[3], b[4], b[5] }, gPass == Pass::Shadow)) return;
    }
    const bool glowing = shader != gProg[kBase].id && gPass != Pass::Shadow;
    if (glowing && !Check(kGlowing)) return;
    Program& p = glowing ? gProg[kGlowing] : Current();
    if (glowing) glUseProgram(p.id); else Use(p);
    BindWhite(p);
    Transform(p, model, tint);
    for (int i = 0; i < m.meshCount; ++i) {
        glBindVertexArray(m.meshes[i].vaoId);
        if (m.meshes[i].indices) glDrawElements(GL_TRIANGLES, m.meshes[i].triangleCount * 3, GL_UNSIGNED_SHORT, nullptr);
        else                     glDrawArrays(GL_TRIANGLES, 0, m.meshes[i].vertexCount);
    }
    glBindVertexArray(0);
}
} // namespace

void DrawModel(const Model& m, Vector3 pos, float scale, Color tint) {
    if (pos.x == 0.0f && pos.y == 0.0f && pos.z == 0.0f && scale == 1.0f) { DrawAt(m, MatrixIdentity(), tint); return; }
    DrawAt(m, MatrixMultiply(MatrixScale(scale, scale, scale), MatrixTranslate(pos.x, pos.y, pos.z)), tint);
}

void DrawModelEx(const Model& m, Vector3 pos, Vector3 axis, float angle, Vector3 scale, Color tint) {
    DrawAt(m, MatrixMultiply(MatrixMultiply(MatrixScale(scale.x, scale.y, scale.z), MatrixRotate(axis, angle * DEG2RAD)), MatrixTranslate(pos.x, pos.y, pos.z)), tint);
}

void DrawCity(const CityMesh& m, Color tint, bool glowing) {
    if (m.Empty()) return;
    const Matrix model = rlGetMatrixTransform();
    const Matrix mvp   = MatrixMultiply(MatrixMultiply(model, rlGetMatrixModelview()), rlGetMatrixProjection());
    const bool   shadow = gPass == Pass::Shadow;
    // Only the parts in the view, and the sides of the walls turned towards the camera
    static std::vector<GLsizei>     counts;
    static std::vector<const void*> starts;
    counts.clear(); starts.clear();
    const Matrix  inv = shadow ? MatrixIdentity() : MatrixInvert(MatrixMultiply(model, rlGetMatrixModelview()));
    const Vector3 eye{ inv.m12, inv.m13, inv.m14 };
    const size_t  w = m.wide ? 4 : 2;
    const uint32_t base = shadow ? m.depthBase : 0;
    uint32_t end = 0xFFFFFFFFu;
    for (const Part& p : m.parts) {
        if (!shadow && !gDamaged && p.dir >= 0) {
            bool back = false;
            switch (p.dir) {
            case 0: back = eye.x < p.lo.x; break; case 1: back = eye.x > p.hi.x; break;
            case 2: back = eye.y < p.lo.y; break; case 3: back = eye.y > p.hi.y; break;
            case 4: back = eye.z < p.lo.z; break; default: back = eye.z > p.hi.z; break;
            }
            if (back) continue;
        }
        if (!BoxInView(mvp, p.lo, p.hi, shadow)) continue;
        if (end == p.first) counts.back() += static_cast<GLsizei>(p.count);
        else { counts.push_back(static_cast<GLsizei>(p.count)); starts.push_back(reinterpret_cast<const void*>((static_cast<size_t>(base) + p.first) * w)); }
        end = p.first + p.count;
    }
    if (counts.empty()) return;
    if (glowing && !Check(kGlowing)) return;
    Program& p = glowing ? gProg[kGlowing] : Current();
    if (glowing) glUseProgram(p.id); else Use(p);
    BindWhite(p);
    Transform(p, model, tint);
    glBindVertexArray(m.vao);
    const GLenum type = m.wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
    if (counts.size() == 1) glDrawElements(GL_TRIANGLES, counts[0], type, starts[0]);
    else glMultiDrawElements(GL_TRIANGLES, counts.data(), type, starts.data(), static_cast<GLsizei>(counts.size()));
    glBindVertexArray(0);
}

// ============================================================================
// Visibility
// ============================================================================

Matrix ViewProjection() { return MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection()); }

void Frustum::Set(const Matrix& m) {
    const Vector4 x{ m.m0, m.m4, m.m8, m.m12 }, y{ m.m1, m.m5, m.m9, m.m13 }, z{ m.m2, m.m6, m.m10, m.m14 }, w{ m.m3, m.m7, m.m11, m.m15 };
    auto plane = [](Vector4 a, Vector4 b, float s) {
        Vector4 r{ a.x + s * b.x, a.y + s * b.y, a.z + s * b.z, a.w + s * b.w };
        const float l = 1.0f / std::max(1e-9f, std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z));
        return Vector4{ r.x * l, r.y * l, r.z * l, r.w * l };
    };
    p[0] = plane(w, x, 1.0f); p[1] = plane(w, x, -1.0f); p[2] = plane(w, y, 1.0f); p[3] = plane(w, y, -1.0f); p[4] = plane(w, z, 1.0f);
}

bool Frustum::Sphere(Vector3 c, float r) const {
    for (const Vector4& q : p) if (q.x * c.x + q.y * c.y + q.z * c.z + q.w < -r) return false;
    return true;
}

bool BoxInView(const Matrix& m, Vector3 lo, Vector3 hi, bool sidesOnly) {
    int out[5] = {};
    for (int k = 0; k < 8; ++k) {
        const float x = (k & 1) ? hi.x : lo.x, y = (k & 2) ? hi.y : lo.y, z = (k & 4) ? hi.z : lo.z;
        const float cx = m.m0 * x + m.m4 * y + m.m8 * z + m.m12, cy = m.m1 * x + m.m5 * y + m.m9 * z + m.m13, cw = m.m3 * x + m.m7 * y + m.m11 * z + m.m15;
        out[0] += cx < -cw; out[1] += cx > cw; out[2] += cy < -cw; out[3] += cy > cw;
        if (!sidesOnly) out[4] += m.m2 * x + m.m6 * y + m.m10 * z + m.m14 < -cw;
    }
    for (int o : out) if (o == 8) return false;
    return true;
}

void Occlusion::Begin(size_t count, Vector3 eye, bool cut) {
    ++frame_;
    float step = Vector3Distance(eye, eye_);
    if (step > 6.0f) { cut = true; step = 0.0f; } // Everything is drawn again: nothing to foresee
    eye_ = eye;
    margin_ = std::max(2.0f, margin_ * 0.9f);
    margin_ = std::max(margin_, 1.5f + step * static_cast<float>(kLag + 1)); // The answer is a few frames old: the boxes grow with the speed
    if (seen_.size() != count) { seen_.assign(count, 1); fresh_.assign(count, frame_); for (Slot& s : slots_) std::fill(s.asked.begin(), s.asked.end(), uint8_t{ 0 }); }
    if (cut) { std::fill(seen_.begin(), seen_.end(), uint8_t{ 1 }); std::fill(fresh_.begin(), fresh_.end(), frame_); }
    // Answers, from the oldest question to the newest one. Never waits
    for (uint32_t k = 0; k < kLag; ++k) {
        Slot& s = slots_[(frame_ + k) % kLag];
        const uint32_t when = frame_ + k - kLag;
        for (size_t i = 0; i < s.asked.size(); ++i) {
            if (!s.asked[i]) continue;
            unsigned int ready = 0, any = 1;
            glGetQueryObjectuiv(s.q[i], GL_QUERY_RESULT_AVAILABLE, &ready);
            if (!ready) { if (k == 0) { seen_[i] = 1; fresh_[i] = frame_; } continue; } // Too late: drawn, to be safe
            glGetQueryObjectuiv(s.q[i], GL_QUERY_RESULT, &any);
            s.asked[i] = 0;
            if (static_cast<int32_t>(when - fresh_[i]) >= 0) seen_[i] = any ? 1 : 0;
        }
    }
}

void Occlusion::Skip(size_t i) { if (i < seen_.size()) { seen_[i] = 1; fresh_[i] = frame_ + 1; } }

void Occlusion::BeginTests() {
    if (!vao_) {
        float v[24]; for (int k = 0; k < 8; ++k) { v[k * 3] = (k & 1) ? 1.0f : 0.0f; v[k * 3 + 1] = (k & 2) ? 1.0f : 0.0f; v[k * 3 + 2] = (k & 4) ? 1.0f : 0.0f; }
        const uint16_t e[36] = { 0,2,1, 1,2,3, 4,5,6, 5,7,6, 0,1,4, 1,5,4, 2,6,3, 3,6,7, 0,4,2, 2,4,6, 1,3,5, 3,7,5 };
        glGenVertexArrays(1, &vao_); glGenBuffers(1, &vbo_); glGenBuffers(1, &ibo_);
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_); glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(e), e, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
    Slot& s = slots_[frame_ % kLag];
    if (s.q.size() < seen_.size()) { const size_t a = s.q.size(); s.q.resize(seen_.size()); glGenQueries(static_cast<GLsizei>(s.q.size() - a), &s.q[a]); s.asked.resize(s.q.size(), 0); }
    std::fill(s.asked.begin(), s.asked.end(), uint8_t{ 0 });
    if (!Check(kDepth)) return;
    rlDrawRenderBatchActive();
    glUseProgram(gProg[kDepth].id);
    glBindVertexArray(vao_);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);
}

void Occlusion::Test(size_t i, const Matrix& mvp, Vector3 lo, Vector3 hi) {
    Slot& s = slots_[frame_ % kLag];
    if (i >= s.q.size() || gProg[kDepth].broken) return;
    if (seen_[i] && frame_ - fresh_[i] > 2 * kLag && (frame_ + i) % 8 != 0) return; // Drawn anyway: asked again from time to time
    const Matrix box = MatrixMultiply(MatrixMultiply(MatrixScale(hi.x - lo.x, hi.y - lo.y, hi.z - lo.z), MatrixTranslate(lo.x, lo.y, lo.z)), mvp);
    glUniformMatrix4fv(gProg[kDepth].mvp, 1, GL_FALSE, MatrixToFloat(box));
    glBeginQuery(GL_ANY_SAMPLES_PASSED, s.q[i]);
    glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_SHORT, nullptr);
    glEndQuery(GL_ANY_SAMPLES_PASSED);
    s.asked[i] = 1;
}

void Occlusion::EndTests() {
    glBindVertexArray(0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
}

void Occlusion::Shutdown() {
    for (Slot& s : slots_) { if (!s.q.empty()) glDeleteQueries(static_cast<GLsizei>(s.q.size()), s.q.data()); s = Slot{}; }
    if (vao_) { glDeleteVertexArrays(1, &vao_); glDeleteBuffers(1, &vbo_); glDeleteBuffers(1, &ibo_); vao_ = vbo_ = ibo_ = 0; }
    seen_.clear(); fresh_.clear();
}

} // namespace game::gfx
