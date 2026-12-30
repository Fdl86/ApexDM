#include "bc7decomp.h"
#include "realism.h"
#include "gfx.h"
#include "loading.h"

#include "raymath.h"
#include "rlgl.h"
#include "external/glad.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <cstdint>
#include <future>
#include <string>
#include <thread>
#include <vector>

namespace game {

namespace {

constexpr float kNearRadius = 48.0f, kFarRadius = 330.0f, kShadowDepth = 420.0f;
constexpr int   kEnvW = 512, kEnvH = 256, kMatSize = 512, kMatLayers = 8;

const char* kFullVS = R"(
#version 330
out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Ambient occlusion and light scattered by the air, at half resolution
const char* kGatherFS = R"(
#version 330
in vec2 vUv;
uniform sampler2D uDepth;
uniform sampler2DShadow uShNear;
uniform sampler2DShadow uShFar;
uniform mat4 uShVP0;
uniform mat4 uShVP1;
uniform vec3 uCam;
uniform vec3 uFwd;
uniform vec3 uRight;
uniform vec3 uUp;
uniform vec4 uClip;       // near, far, height in pixels / tan(fov / 2), ao strength
uniform vec3 uLight;
uniform vec3 uSunCol;
uniform vec4 uAir;        // haze density, time, lamp power, sun power
uniform vec3 uHeadPos;
uniform vec4 uHeadDir;    // w = power
uniform vec4 uLamps[16];
uniform vec4 uFlashPos[4];
uniform vec3 uFlashCol[4];
out vec4 finalColor;

float linZ(vec2 uv) {
    float d = texture(uDepth, uv).r * 2.0 - 1.0;
    return 2.0 * uClip.x * uClip.y / (uClip.y + uClip.x - d * (uClip.y - uClip.x));
}
vec3 posAt(vec2 uv, float z) {
    vec2 n = uv * 2.0 - 1.0;
    return (uFwd + uRight * n.x + uUp * n.y) * z; // Relative to the camera
}
float ign(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
float sunAt(vec3 P) {
    vec3 c = (uShVP0 * vec4(P, 1.0)).xyz * 0.5 + 0.5;
    if (max(abs(c.x - 0.5), abs(c.y - 0.5)) < 0.49) return texture(uShNear, c);
    c = (uShVP1 * vec4(P, 1.0)).xyz * 0.5 + 0.5;
    if (max(abs(c.x - 0.5), abs(c.y - 0.5)) < 0.49) return texture(uShFar, c);
    return 1.0;
}

void main() {
    // Everything is read at the centre of a depth pixel: otherwise the rounding flips from row to row and draws dark lines
    vec2  size = vec2(textureSize(uDepth, 0)), px = 1.0 / size;
    vec2  sUv = (floor(vUv * size - 0.25) + 0.5) * px;
    float z = linZ(sUv);
    // 4 x 4 ordered pattern: the blur averages exactly whole tiles of it, so nothing is left on the screen
    ivec2 t4 = ivec2(gl_FragCoord.xy) & 3;
    int   b4 = ((t4.x ^ t4.y) & 1) * 8 + (t4.y & 1) * 4 + (((t4.x ^ t4.y) >> 1) & 1) * 2 + ((t4.y >> 1) & 1);
    float jit = (float(b4) + 0.5) / 16.0;
    vec3  P = posAt(sUv, z);
    float ao = 1.0;
    if (z < 170.0 && uClip.w > 0.01) {
        // Normal from the closest neighbours, so that edges stay clean
        float zl = linZ(sUv - vec2(px.x, 0.0)), zr = linZ(sUv + vec2(px.x, 0.0));
        float zd = linZ(sUv - vec2(0.0, px.y)), zu = linZ(sUv + vec2(0.0, px.y));
        vec3 dx = (abs(zl - z) < abs(zr - z)) ? P - posAt(sUv - vec2(px.x, 0.0), zl) : posAt(sUv + vec2(px.x, 0.0), zr) - P;
        vec3 dy = (abs(zd - z) < abs(zu - z)) ? P - posAt(sUv - vec2(0.0, px.y), zd) : posAt(sUv + vec2(0.0, px.y), zu) - P;
        vec3 n = normalize(cross(dx, dy));
        float sum = 0.0;
        for (int s = 0; s < 2; ++s) {
            float R = (s == 0) ? 0.55 : 2.6;                       // Small gaps, then the foot of the buildings
            float rp = clamp(R * uClip.z / z, 3.0, 190.0);
            float acc = 0.0;
            for (int i = 0; i < 9; ++i) {
                float a = (float(i) + jit) * 2.3999632 + float(s);
                float r = sqrt((float(i) + 0.5) / 9.0) * rp;
                vec2  uv = (floor((sUv + vec2(cos(a), sin(a)) * r * px) * size) + 0.5) * px;
                vec3  v = posAt(uv, linZ(uv)) - P;
                float vv = dot(v, v), vn = dot(v, n) - 0.012 - 0.0012 * z;
                acc += max(0.0, vn) / (vv + 0.02 * R) * smoothstep(R * R * 2.2, R * R * 0.5, vv);
            }
            sum += acc * R / 9.0 * ((s == 0) ? 1.5 : 1.9);
        }
        ao = mix(1.0, clamp(1.0 - sum, 0.0, 1.0), uClip.w * (1.0 - smoothstep(110.0, 170.0, z)));
    }

    // Light scattered towards the camera by haze and rain
    vec3  ray = P / z;
    float len = length(ray);
    vec3  rd = ray / len;
    float tEnd = min(z * len, 230.0);
    vec3  vol = vec3(0.0);
    if (uAir.w > 0.001) {
        float mu = dot(rd, uLight), g = 0.70;
        float phase = 0.10 + 0.9 * (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5) * 0.25;
        const int N = 20;
        float sum = 0.0;
        for (int i = 0; i < N; ++i) {
            float a = (float(i) + jit) / float(N), t = tEnd * a * a;
            float w = tEnd * 2.0 * a / float(N);
            vec3  p = uCam + rd * t;
            sum += sunAt(p) * w * exp(-t * uAir.x * 1.5) * exp(-max(p.y, 0.0) * 0.018);
        }
        vol += uSunCol * sum * uAir.x * phase * uAir.w;
    }
    // Lamps and flashes: exact integral of a point light along the ray
    for (int i = 0; i < 16; ++i) {
        if (uLamps[i].w < 0.005) break;
        vec3  q = uLamps[i].xyz - uCam;
        float b = dot(q, rd), h = sqrt(max(dot(q, q) - b * b, 0.05));
        float I = (atan((tEnd - b) / h) + atan(b / h)) / h;
        float tc = clamp(b, 0.0, tEnd);
        vec3  c = uCam + rd * tc - uLamps[i].xyz;
        float down = -c.y / max(length(c), 0.05);                  // The lamp only shines downwards
        vol += vec3(1.0, 0.80, 0.56) * I * uLamps[i].w * uAir.z * uAir.x * smoothstep(0.25, 0.90, down) * 1.7;
        vol += vec3(1.0, 0.80, 0.56) * I * I * uLamps[i].w * uAir.z * uAir.x * 0.05;
    }
    for (int i = 0; i < 4; ++i) {
        if (uFlashPos[i].w < 0.1) break;
        vec3  q = uFlashPos[i].xyz - uCam;
        float b = dot(q, rd), h = sqrt(max(dot(q, q) - b * b, 0.6));
        vol += uFlashCol[i] * (atan((tEnd - b) / h) + atan(b / h)) / h * uAir.x * uFlashPos[i].w * 0.05;
    }
    if (uHeadDir.w > 0.01) {
        float sum = 0.0;
        for (int i = 0; i < 14; ++i) {
            float t = min(tEnd, 60.0) * (float(i) + jit) / 14.0;
            vec3  p = uCam + rd * t - uHeadPos;
            float dz = dot(p, uHeadDir.xyz);
            if (dz < 0.2) continue;
            vec3 lat = p - uHeadDir.xyz * dz;
            float w = 0.45 + dz * 0.20;
            sum += exp(-dot(lat, lat) / (w * w)) * exp(-dz * 0.05) / (1.0 + dz * 0.16);
        }
        vol += vec3(0.92, 0.96, 1.0) * sum * min(tEnd, 60.0) / 14.0 * uAir.x * uHeadDir.w;
    }
    finalColor = vec4(min(vol, vec3(2.0)), ao);
}
)";

// Ambient occlusion multiplied into the opaque scene, before the smoke and the fire are drawn
const char* kAoFS = R"(
#version 330
in vec2 vUv;
uniform sampler2D uSrc;
out vec4 finalColor;
void main() { finalColor = vec4(pow(vec3(texture(uSrc, vUv).a), vec3(1.0, 0.96, 0.90)), 1.0); }
)";

// Blur that respects the edges of the scene
// Steady picture: every pixel is blended with where it was on the previous frames, so thin lines stop crawling
const char* kSteadyFS = R"(
#version 330
in vec2 vUv;
out vec4 finalColor;
uniform sampler2D uSrc;    // Scene of this frame
uniform sampler2D uHist;   // Result of the previous one
uniform sampler2D uDepth;
uniform vec4 uClip;        // near, far, blend, unused
uniform vec3 uCam, uFwd, uRight, uUp;       // Axes already scaled by the field of view
uniform vec3 uCam0, uFwd0, uRight0, uUp0;   // Same, previous frame (right and up divided by their squared length)
uniform mat4 uCarInv, uCar0;
vec3 toY(vec3 c) { c = c / (1.0 + 0.3 * max(c.r, max(c.g, c.b))); return vec3(dot(c, vec3(0.25, 0.5, 0.25)), dot(c, vec3(0.5, 0.0, -0.5)), dot(c, vec3(-0.25, 0.5, -0.25))); }
vec3 toC(vec3 y) { vec3 c = max(vec3(y.x + y.y - y.z, y.x + y.z, y.x - y.y - y.z), vec3(0.0)); return c / max(1.0 - 0.3 * max(c.r, max(c.g, c.b)), 0.002); }
void main() {
    vec2 px = 1.0 / vec2(textureSize(uSrc, 0));
    vec3 now = toY(textureLod(uSrc, vUv, 0.0).rgb), m1 = vec3(0.0), m2 = vec3(0.0);
    float dz = 1.0;
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
        vec2 q = vUv + vec2(x, y) * px;
        vec3 c = toY(textureLod(uSrc, q, 0.0).rgb);
        m1 += c; m2 += c * c;
        dz = min(dz, textureLod(uDepth, q, 0.0).r); // The closest surface decides: outlines move with their object
    }
    m1 /= 9.0;
    vec3 sg = sqrt(max(m2 / 9.0 - m1 * m1, vec3(0.0))) * 1.25 + 0.002;
    float z = 2.0 * uClip.x * uClip.y / (uClip.y + uClip.x - (2.0 * dz - 1.0) * (uClip.y - uClip.x));
    vec2  nd = vUv * 2.0 - 1.0;
    vec3  wp = uCam + (uFwd + uRight * nd.x + uUp * nd.y) * z;
    vec3  lp = (uCarInv * vec4(wp, 1.0)).xyz;
    if (abs(lp.x) < 1.6 && lp.y > -0.10 && lp.y < 2.6 && abs(lp.z) < 3.1) wp = (uCar0 * vec4(lp, 1.0)).xyz;
    vec3  d = wp - uCam0;
    float z0 = dot(d, uFwd0);
    vec2  uv0 = vec2(dot(d, uRight0), dot(d, uUp0)) / max(z0, 1e-3) * 0.5 + 0.5;
    if (z0 < uClip.x || any(lessThan(uv0, vec2(0.0))) || any(greaterThan(uv0, vec2(1.0)))) { finalColor = vec4(toC(now), 1.0); return; }
    // Sharp reading of the history (Catmull-Rom in five taps)
    vec2 sz = 1.0 / px, sp = uv0 * sz, tc = floor(sp - 0.5) + 0.5, f = sp - tc;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w12 = w1 + w2;
    vec2 t0 = (tc - 1.0) * px, t3 = (tc + 2.0) * px, t12 = (tc + w2 / w12) * px;
    vec4 h = vec4(textureLod(uHist, vec2(t12.x, t0.y), 0.0).rgb, 1.0) * w12.x * w0.y + vec4(textureLod(uHist, vec2(t0.x, t12.y), 0.0).rgb, 1.0) * w0.x * w12.y
           + vec4(textureLod(uHist, t12, 0.0).rgb, 1.0) * w12.x * w12.y + vec4(textureLod(uHist, vec2(t3.x, t12.y), 0.0).rgb, 1.0) * w3.x * w12.y
           + vec4(textureLod(uHist, vec2(t12.x, t3.y), 0.0).rgb, 1.0) * w12.x * w3.y;
    vec3 old = toY(max(h.rgb / h.a, vec3(0.0)));
    vec3 dv = (old - m1) / sg;
    float k = max(abs(dv.x), max(abs(dv.y), abs(dv.z)));
    if (k > 1.0) old = m1 + (old - m1) / k;
    float mv = length((uv0 - vUv) * sz); // Fast motion: trust the current frame more, nothing trails
    float a = clamp(uClip.z + smoothstep(18.0, 90.0, mv) * 0.35 + smoothstep(1.5, 6.0, k) * 0.15, 0.0, 1.0);
    finalColor = vec4(toC(mix(old, now, a)), 1.0);
}
)";

const char* kBlurFS = R"(
#version 330
in vec2 vUv;
uniform sampler2D uSrc;
uniform sampler2D uDepth;
uniform vec2 uDir;
uniform vec2 uClip;
out vec4 finalColor;
float linZ(vec2 uv) {
    vec2  size = vec2(textureSize(uDepth, 0));
    float d = texture(uDepth, (floor(uv * size - 0.25) + 0.5) / size).r * 2.0 - 1.0;
    return 2.0 * uClip.x * uClip.y / (uClip.y + uClip.x - d * (uClip.y - uClip.x));
}
void main() {
    float z = linZ(vUv), w = 0.0;
    vec4 acc = vec4(0.0);
    for (int i = -4; i < 4; ++i) { // 8 equal weights = two whole tiles of the sampling pattern
        vec2 uv = vUv + uDir * float(i);
        float k = max(0.0, 1.0 - abs(linZ(uv) - z) * 9.0 / (0.6 + z * 0.12)) + 1e-4;
        acc += texture(uSrc, uv) * k;
        w += k;
    }
    finalColor = acc / w;
}
)";

// ------------------------------------------------------------------ Relief textures (computed on the CPU at start-up)
float Hash(int x, int y, int s) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(s) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffffff) / 16777215.0f;
}
int   Wrap(int a, int n) { a %= n; return a < 0 ? a + n : a; }
float Smooth(float a, float b, float x) { x = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); }

// Value noise repeating every `per` cells; u, v in 0..1
float Noise(float u, float v, int per, int seed) {
    const float x = u * static_cast<float>(per), y = v * static_cast<float>(per);
    const int   ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float fx = x - static_cast<float>(ix), fy = y - static_cast<float>(iy);
    fx = fx * fx * (3.0f - 2.0f * fx); fy = fy * fy * (3.0f - 2.0f * fy);
    const int x0 = Wrap(ix, per), x1 = Wrap(ix + 1, per), y0 = Wrap(iy, per), y1 = Wrap(iy + 1, per);
    const float a = Hash(x0, y0, seed) + (Hash(x1, y0, seed) - Hash(x0, y0, seed)) * fx;
    const float b = Hash(x0, y1, seed) + (Hash(x1, y1, seed) - Hash(x0, y1, seed)) * fx;
    return a + (b - a) * fy;
}
float Fbm(float u, float v, int per, int oct, int seed) {
    float s = 0.0f, a = 0.5f, n = 0.0f;
    for (int i = 0; i < oct; ++i) { s += a * Noise(u, v, per, seed + i); n += a; a *= 0.55f; per *= 2; }
    return s / n;
}
// Distance to the closest and second closest pebble, and its random value
void Pebbles(float u, float v, int per, int seed, float& d1, float& d2, float& id) {
    const float x = u * static_cast<float>(per), y = v * static_cast<float>(per);
    const int   ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    d1 = d2 = 9.0f; id = 0.0f;
    for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
        const int cx = Wrap(ix + i, per), cy = Wrap(iy + j, per);
        const float px = static_cast<float>(ix + i) + Hash(cx, cy, seed) - x, py = static_cast<float>(iy + j) + Hash(cx, cy, seed + 7) - y;
        const float d = std::sqrt(px * px + py * py);
        if (d < d1) { d2 = d1; d1 = d; id = Hash(cx, cy, seed + 13); } else if (d < d2) d2 = d;
    }
}

struct Texel { float h, albedo; };
Texel Material(int layer, float u, float v) {
    float d1, d2, id;
    switch (layer) {
        case 0: { // Asphalt: crushed stone in bitumen
            Pebbles(u, v, 92, 3, d1, d2, id);
            const float stone = Smooth(0.62f, 0.12f, d1) * (0.45f + 0.55f * id), big = Fbm(u, v, 6, 4, 20);
            const float crack = Smooth(0.022f, 0.0f, std::fabs(Fbm(u, v, 5, 5, 40) - 0.52f)) * Smooth(0.50f, 0.62f, Fbm(u, v, 3, 2, 60));
            return { 0.35f + 0.42f * stone + 0.16f * big - 0.45f * crack, (0.72f + 0.40f * stone * id + 0.30f * (big - 0.5f)) * (1.0f - 0.55f * crack) };
        }
        case 1: { // Paving: 4 x 8 stone slabs, staggered, each one slightly tilted
            const float row = std::floor(v * 8.0f), x = u * 4.0f + (static_cast<int>(row) & 1 ? 0.5f : 0.0f), col = std::floor(x);
            const float fx = x - col, fy = v * 8.0f - row;
            const int cx = Wrap(static_cast<int>(col), 4), cy = static_cast<int>(row);
            const float edge = std::min(std::min(fx, 1.0f - fx) * 2.0f, std::min(fy, 1.0f - fy)), joint = Smooth(0.012f, 0.055f, edge);
            const float t = Hash(cx, cy, 5), tilt = (fx - 0.5f) * (Hash(cx, cy, 6) - 0.5f) + (fy - 0.5f) * (Hash(cx, cy, 8) - 0.5f);
            const float pit = Fbm(u, v, 48, 3, 70), stain = Fbm(u, v, 4, 4, 75);
            return { joint * (0.72f + 0.14f * tilt + 0.05f * t) + 0.12f * pit, (0.42f + 0.58f * joint) * (0.86f + 0.26f * t) * (0.80f + 0.22f * pit + 0.24f * stain) };
        }
        case 2: { // Sand: wind ripples and footprints
            const float warp = Fbm(u, v, 4, 4, 90), rip = 0.5f + 0.5f * std::sin((v * 14.0f + warp * 5.0f) * 2.0f * PI);
            const float foot = Smooth(0.55f, 0.74f, Fbm(u, v, 14, 2, 95)), grain = Hash(static_cast<int>(u * 512.0f), static_cast<int>(v * 512.0f), 99);
            return { 0.35f + 0.24f * rip * (1.0f - foot) - 0.22f * foot + 0.30f * warp + 0.05f * grain, 0.86f + 0.10f * rip + 0.12f * grain - 0.10f * foot };
        }
        case 3: { // Lawn
            const float blade = Noise(u + 0.03f * Noise(u, v, 40, 110), v, 170, 111) * 0.6f + Noise(u, v + 0.03f * Noise(u, v, 30, 112), 120, 113) * 0.4f, clump = Fbm(u, v, 9, 3, 115);
            return { 0.65f * blade + 0.35f * clump, 0.45f + 0.70f * blade * (0.6f + 0.6f * clump) };
        }
        case 4: { // Cast concrete: formwork boards, bubbles, run-off
            const float board = std::floor(v * 6.0f), line = Smooth(0.0f, 0.03f, std::min(v * 6.0f - board, 1.0f - (v * 6.0f - board)));
            Pebbles(u, v, 26, 120, d1, d2, id);
            const float bubble = Smooth(0.10f, 0.03f, d1) * (id > 0.62f ? 1.0f : 0.0f), n = Fbm(u, v, 8, 5, 125);
            return { 0.55f + 0.10f * line + 0.25f * (n - 0.5f) - 0.35f * bubble + 0.05f * Hash(static_cast<int>(board), 1, 126), (0.80f + 0.36f * n) * (0.93f + 0.07f * line) * (1.0f - 0.35f * bubble) };
        }
        case 5: { // Rendered wall (Miami): fine trowelled plaster
            const float n = Fbm(u, v, 24, 4, 140), w = Fbm(u, v * 0.5f, 7, 3, 145);
            const float hair = Smooth(0.010f, 0.0f, std::fabs(Fbm(u, v, 4, 4, 150) - 0.50f)) * Smooth(0.55f, 0.66f, w);
            return { 0.5f + 0.40f * (n - 0.5f) + 0.22f * (w - 0.5f) - 0.25f * hair, (0.90f + 0.10f * n + 0.10f * w) * (1.0f - 0.22f * hair) };
        }
        case 6: { // Small ceramic tiles (Hong Kong)
            const float x = u * 40.0f, y = v * 40.0f, fx = x - std::floor(x), fy = y - std::floor(y);
            const float t = Hash(static_cast<int>(x), static_cast<int>(y), 160), joint = Smooth(0.03f, 0.13f, std::min(std::min(fx, 1.0f - fx), std::min(fy, 1.0f - fy)));
            const float grime = Fbm(u, v, 5, 4, 165), lost = (t > 0.985f) ? 0.55f : 1.0f;
            return { (0.40f + 0.45f * joint) * lost + 0.05f * t, (0.62f + 0.38f * joint) * (0.86f + 0.22f * t) * (0.76f + 0.42f * grime) * lost };
        }
        default: { // Panels with rivets and light scratches (Neon City, street furniture)
            const float x = u * 3.0f, y = v * 2.0f, fx = x - std::floor(x), fy = y - std::floor(y), e = std::min(std::min(fx, 1.0f - fx) / 3.0f, std::min(fy, 1.0f - fy) / 2.0f);
            const float joint = Smooth(0.002f, 0.007f, e), n = Fbm(u, v, 10, 4, 180), scratch = Noise(u, v, 256, 185) * Noise(u, v, 8, 186);
            const float rx = std::fabs(fx - 0.5f) - 0.44f, ry = std::fabs(std::fmod(fy * 6.0f, 1.0f) - 0.5f) / 6.0f, riv = Smooth(0.016f, 0.008f, std::sqrt(rx * rx + ry * ry * 1.8f));
            return { 0.45f * joint + 0.18f * riv + 0.10f * n + 0.05f * scratch, (0.60f + 0.40f * joint) * (0.84f + 0.24f * n + 0.10f * scratch) };
        }
    }
}

void FillLayer(int layer, uint8_t* out) {
    const int n = kMatSize;
    std::vector<Texel> t(static_cast<size_t>(n) * n);
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x)
        t[static_cast<size_t>(y) * n + x] = Material(layer, (static_cast<float>(x) + 0.5f) / n, (static_cast<float>(y) + 0.5f) / n);
    static const float kBump[kMatLayers] = { 3.2f, 5.0f, 5.5f, 4.0f, 4.5f, 5.0f, 3.2f, 5.0f };
    auto at = [&](int x, int y) { return t[static_cast<size_t>(Wrap(y, n)) * n + Wrap(x, n)].h; };
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const float dx = (at(x - 1, y) - at(x + 1, y)) * kBump[layer], dy = (at(x, y - 1) - at(x, y + 1)) * kBump[layer];
        const float l = 1.0f / std::sqrt(dx * dx + dy * dy + 1.0f);
        uint8_t* p = out + (static_cast<size_t>(y) * n + x) * 4;
        auto b = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
        p[0] = b(dx * l * 0.5f + 0.5f); p[1] = b(dy * l * 0.5f + 0.5f);
        p[2] = b(t[static_cast<size_t>(y) * n + x].albedo * 0.5f); p[3] = b(t[static_cast<size_t>(y) * n + x].h);
    }
}

void Uniform(Shader s, const char* name, const void* v, int type, int count = 1) {
    const int loc = GetShaderLocation(s, name);
    if (loc >= 0) SetShaderValueV(s, loc, v, type, count);
}
void Sampler(Shader s, const char* name, int unit) {
    const int loc = GetShaderLocation(s, name);
    if (loc >= 0) SetShaderValue(s, loc, &unit, SHADER_UNIFORM_INT);
}
void BindTex(int unit, unsigned int target, unsigned int id) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(target, id);
    glActiveTexture(GL_TEXTURE0);
}
void TexParams(int minF, int magF, int wrapS, int wrapT) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minF);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magF);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapS);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapT);
}
bool ColorTarget(unsigned int& tex, unsigned int& fbo, int w, int h, int minF, int wrapS) {
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    TexParams(minF, GL_LINEAR, wrapS, GL_CLAMP_TO_EDGE);
    if (minF != GL_LINEAR) glGenerateMipmap(GL_TEXTURE_2D);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void Replace(std::string& s, const std::string& a, const std::string& b) {
    const size_t i = s.find(a);
    if (i != std::string::npos) s.replace(i, a.size(), b);
    else TraceLog(LOG_WARNING, "[REALISM] Sky shader marker missing: %s", a.c_str());
}

} // namespace

void Realism::SaveTarget() {
    rlDrawRenderBatchActive();
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &savedFbo_);
    glGetIntegerv(GL_VIEWPORT, savedView_);
}

void Realism::RestoreTarget() const {
    rlDrawRenderBatchActive();
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<unsigned int>(savedFbo_));
    glViewport(savedView_[0], savedView_[1], savedView_[2], savedView_[3]);
}

namespace {
struct MaterialPixels {
    std::vector<uint8_t> px, height, col;
    int  n = 0;
    bool any = false;
    std::vector<std::vector<uint8_t>> packed; // One file per surface, already compressed for the graphics card
};
constexpr size_t kTexHeader = 16;

// Sizes in a .tex file, for each level: normal (BC5), height (BC4), colour (BC7)
size_t LevelBytes(int size, int part) { const size_t b = static_cast<size_t>((size + 3) / 4); return b * b * (part == 1 ? 8 : 16); }

// <layer>.tex: made by outils/totex.cpp. Empty when a file is missing or damaged
std::vector<std::vector<uint8_t>> ReadPacked(const std::string& dir, int& size) {
    std::vector<std::vector<uint8_t>> all(kMatLayers);
    std::vector<std::thread> jobs;
    for (int i = 0; i < kMatLayers; ++i) jobs.emplace_back([&, i]() {
        FILE* f = std::fopen((dir + std::to_string(i) + ".tex").c_str(), "rb");
        if (!f) return;
        std::fseek(f, 0, SEEK_END);
        const long len = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        std::vector<uint8_t>& d = all[static_cast<size_t>(i)];
        if (len > static_cast<long>(kTexHeader)) { d.resize(static_cast<size_t>(len)); if (std::fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
        std::fclose(f);
        if (d.empty()) return;
        uint32_t h[4]; std::memcpy(h, d.data(), sizeof(h));
        size_t want = kTexHeader;
        if (h[0] == 0x31544D41u && h[1] >= 4 && h[1] <= 8192) for (int s = static_cast<int>(h[1]); s > 0; s >>= 1) for (int p = 0; p < 3; ++p) want += LevelBytes(s, p);
        if (want != d.size()) d.clear();
    });
    for (auto& j : jobs) j.join();
    size = 0;
    for (const auto& d : all) {
        uint32_t s = 0;
        if (!d.empty()) std::memcpy(&s, d.data() + 4, 4);
        if (s == 0 || (size != 0 && static_cast<int>(s) != size)) return {};
        size = static_cast<int>(s);
    }
    return all;
}

void UnpackBC4(const uint8_t* b, uint8_t* out, size_t stride, size_t step) {
    int v[8] = { b[0], b[1] };
    if (b[0] > b[1]) for (int i = 1; i < 7; ++i) v[i + 1] = ((7 - i) * b[0] + i * b[1]) / 7;
    else { for (int i = 1; i < 5; ++i) v[i + 1] = ((5 - i) * b[0] + i * b[1]) / 5; v[6] = 0; v[7] = 255; }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
    for (size_t i = 0; i < 16; ++i) out[(i / 4) * stride + (i % 4) * step] = static_cast<uint8_t>(v[(bits >> (3 * i)) & 7u]);
}

// Old graphics cards that cannot read these formats: back to plain pixels
void Unpack(MaterialPixels& m) {
    const size_t n = static_cast<size_t>(m.n), layer = n * n * 4;
    m.px.assign(layer * kMatLayers, 128); m.height.assign(n * n * kMatLayers, 0); m.col.assign(layer * kMatLayers, 0);
    std::vector<std::thread> jobs;
    for (size_t i = 0; i < static_cast<size_t>(kMatLayers); ++i) jobs.emplace_back([&, i]() {
        const uint8_t* a = m.packed[i].data() + kTexHeader;
        const uint8_t* h = a + LevelBytes(m.n, 0);
        const uint8_t* c = h + LevelBytes(m.n, 1);
        for (size_t y = 0; y < n; y += 4) for (size_t x = 0; x < n; x += 4, a += 16, h += 8, c += 16) {
            uint8_t* o = &m.px[layer * i + (y * n + x) * 4];
            UnpackBC4(a, o, n * 4, 4); UnpackBC4(a + 8, o + 1, n * 4, 4);
            UnpackBC4(h, &m.height[n * n * i + y * n + x], n, 1);
            bc7decomp::color_rgba px[16];
            bc7decomp::unpack_bc7(c, px);
            for (size_t r = 0; r < 4; ++r) std::memcpy(&m.col[layer * i + ((y + r) * n + x) * 4], &px[r * 4], 16);
        }
    });
    for (auto& j : jobs) j.join();
    m.packed.clear();
}

bool ReadsPacked() {
    int major = 0, minor = 0, n = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major); glGetIntegerv(GL_MINOR_VERSION, &minor); glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    if (major * 10 + minor >= 42) return true;
    for (int i = 0; i < n; ++i) {
        const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<unsigned int>(i)));
        if (e && std::strcmp(e, "GL_ARB_texture_compression_bptc") == 0) return true;
    }
    return false;
}

std::future<MaterialPixels> gMaterials;

// Read and computed away from the main thread, which keeps drawing the loading screen
MaterialPixels ReadMaterials(std::string dir) {
    MaterialPixels packed;
    packed.packed = ReadPacked(dir, packed.n);
    if (!packed.packed.empty()) { packed.any = true; return packed; }
    // Photographed surfaces (CC0, folder "textures" next to the game): <layer>_n.png = normal + height, <layer>_c.png = colour + roughness.
    // A missing file keeps the computed material
    bool photo[kMatLayers]{}, any = false;
    for (int i = 0; i < kMatLayers; ++i) {
        photo[i] = FileExists((dir + std::to_string(i) + "_n.png").c_str()) && FileExists((dir + std::to_string(i) + "_c.png").c_str());
        any = any || photo[i];
    }
    const int    n = any ? 2048 : kMatSize, k = n / kMatSize;
    const size_t layerBytes = static_cast<size_t>(n) * n * 4;
    std::vector<uint8_t> px(layerBytes * kMatLayers), col(any ? layerBytes * kMatLayers : 4 * kMatLayers, 0);
    std::vector<std::thread> jobs;
    for (int i = 0; i < kMatLayers; ++i) jobs.emplace_back([&, i]() {
        uint8_t* out = px.data() + layerBytes * static_cast<size_t>(i);
        if (photo[i]) {
            bool ok = true;
            for (int m = 0; m < 2; ++m) {
                Image im = LoadImage((dir + std::to_string(i) + (m ? "_c.png" : "_n.png")).c_str());
                if (im.data && im.width == n && im.height == n && im.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)
                    std::copy_n(static_cast<uint8_t*>(im.data), layerBytes, m ? col.data() + layerBytes * static_cast<size_t>(i) : out);
                else ok = false;
                UnloadImage(im);
            }
            if (ok) return;
            std::fill_n(col.data() + layerBytes * static_cast<size_t>(i), layerBytes, uint8_t{ 0 });
        }
        if (k == 1) { FillLayer(i, out); return; }
        std::vector<uint8_t> small(static_cast<size_t>(kMatSize) * kMatSize * 4);
        FillLayer(i, small.data());
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) for (int c = 0; c < 4; ++c)
            out[(static_cast<size_t>(y) * n + x) * 4 + c] = small[(static_cast<size_t>(y / k) * kMatSize + x / k) * 4 + c];
    });
    for (auto& j : jobs) j.join();
    MaterialPixels out;
    out.height.resize(static_cast<size_t>(n) * n * kMatLayers);
    for (size_t i = 0; i < out.height.size(); ++i) out.height[i] = px[i * 4 + 3];
    out.px = std::move(px); out.col = std::move(col); out.n = n; out.any = any;
    return out;
}
} // namespace

void Realism::PrepareMaterials() {
    if (!gMaterials.valid()) gMaterials = std::async(std::launch::async, ReadMaterials, std::string(GetApplicationDirectory()) + "textures/");
}

bool Realism::MaterialsPrepared() {
    return gMaterials.valid() && gMaterials.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

void Realism::BuildMaterials() {
    PrepareMaterials();
    MaterialPixels mat = gMaterials.get();
    bool reads = true;
    bg::OnGpu([&] { reads = ReadsPacked(); });
    if (!mat.packed.empty() && !reads) Unpack(mat);
    const int  n = mat.n;
    const bool any = mat.any;

    float maxAniso = 0.0f;
    bool  aniso = false;
    bg::OnGpu([&] { glGetFloatv(0x84FF, &maxAniso); aniso = glGetError() == GL_NO_ERROR && maxAniso > 1.0f; }); // GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
    auto settle = [&]() {
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
        if (aniso) glTexParameterf(GL_TEXTURE_2D_ARRAY, 0x84FE, std::min(8.0f, maxAniso));
    };
    unsigned int* ids[3] = { &materials_, &heights_, &photos_ };
    size_t bytes = 0;
    if (!mat.packed.empty()) {
        const GLenum kind[3] = { GL_COMPRESSED_RG_RGTC2, GL_COMPRESSED_RED_RGTC1, 0x8E8C }; // The last one: BC7
        for (int p = 0; p < 3; ++p) {
            bg::OnGpu([&] { glGenTextures(1, ids[p]); });
            int level = 0;
            size_t at = kTexHeader;
            for (int s = n; s > 0; s >>= 1, ++level) {
                for (int q = 0; q < p; ++q) at += LevelBytes(s, q);
                const size_t len = LevelBytes(s, p);
                bg::OnGpu([&] {
                    glBindTexture(GL_TEXTURE_2D_ARRAY, *ids[p]);
                    glCompressedTexImage3D(GL_TEXTURE_2D_ARRAY, level, kind[p], s, s, kMatLayers, 0, static_cast<GLsizei>(len * kMatLayers), nullptr);
                    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
                });
                for (int i = 0; i < kMatLayers; ++i) bg::OnGpu([&] { // One picture at a time
                    glBindTexture(GL_TEXTURE_2D_ARRAY, *ids[p]);
                    glCompressedTexSubImage3D(GL_TEXTURE_2D_ARRAY, level, 0, 0, i, s, s, 1, kind[p], static_cast<GLsizei>(len), mat.packed[static_cast<size_t>(i)].data() + at);
                    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
                });
                for (int q = p; q < 3; ++q) at += LevelBytes(s, q);
                bytes += len * kMatLayers;
            }
            bg::OnGpu([&] { glBindTexture(GL_TEXTURE_2D_ARRAY, *ids[p]); settle(); glBindTexture(GL_TEXTURE_2D_ARRAY, 0); });
        }
    } else {
        const uint8_t* data[3] = { mat.px.data(), mat.height.data(), mat.col.data() };
        for (int p = 0; p < 3; ++p) {
            const int s = p == 2 && !any ? 1 : n;
            bg::OnGpu([&] {
            glGenTextures(1, ids[p]);
            glBindTexture(GL_TEXTURE_2D_ARRAY, *ids[p]);
            glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, p == 1 ? GL_R8 : GL_RGBA8, s, s, kMatLayers, 0, p == 1 ? GL_RED : GL_RGBA, GL_UNSIGNED_BYTE, data[p]);
            glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
            settle();
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
            });
            bytes += static_cast<size_t>(s) * static_cast<size_t>(s) * kMatLayers * (p == 1 ? 1 : 4) * 4 / 3;
        }
    }
    TraceLog(LOG_INFO, "[LOAD] textures : %.0f Mo%s", static_cast<double>(bytes) / 1048576.0, mat.packed.empty() ? "" : ", compressees");
    allPhotos_ = !mat.packed.empty();
}

void Realism::Init(const char* skyVS, const char* skyFS, bool photosNow) {
    (void)skyVS;
    const double t0 = GetTime();
    bool ok = true;
    bg::OnMain([&] {
    while (glGetError() != GL_NO_ERROR) {}
    SaveTarget();
    glGenVertexArrays(1, &emptyVao_);

    for (int i = 0; i < 2; ++i) {
        glGenTextures(1, &shadowTex_[i]);
        glBindTexture(GL_TEXTURE_2D, shadowTex_[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kShadowSize, kShadowSize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
        TexParams(GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_BORDER, GL_CLAMP_TO_BORDER);
        const float one[4] = { 1, 1, 1, 1 };
        glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, one);
        glGenFramebuffers(1, &shadowFbo_[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex_[i], 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        ok = ok && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glClear(GL_DEPTH_BUFFER_BIT);
        shadowVP_[i] = MatrixIdentity();
    }
    glGenSamplers(1, &cmpSampler_);
    glSamplerParameteri(cmpSampler_, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glSamplerParameteri(cmpSampler_, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glSamplerParameteri(cmpSampler_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(cmpSampler_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(cmpSampler_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(cmpSampler_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    ok = ok && ColorTarget(envTex_, envFbo_, kEnvW, kEnvH, GL_LINEAR_MIPMAP_LINEAR, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    RestoreTarget();
    });
    for (const char* f : { kGatherFS, kBlurFS, kAoFS, kSteadyFS }) gfx::StartShader(kFullVS, f);
    if (photosNow) { BuildMaterials(); photosIn_ = true; }
    else { // The shaders already know what will come
        allPhotos_ = true;
        for (int i = 0; i < kMatLayers; ++i) allPhotos_ = allPhotos_ && FileExists((std::string(GetApplicationDirectory()) + "textures/" + std::to_string(i) + ".tex").c_str());
    }

    // The sky map uses the very same code as the visible sky, unrolled into a panorama
    std::string fs = skyFS;
    Replace(fs, "in vec3 localDir;", "in vec2 vUv;\nuniform vec3 uGroundCol;");
    Replace(fs, "vec3 d = normalize(localDir);",
            "float azm = (vUv.x * 2.0 - 1.0) * 3.14159265, elv = (vUv.y - 0.5) * 3.14159265;\n"
            "    vec3 full = vec3(cos(elv) * sin(azm), sin(elv), cos(elv) * cos(azm));\n"
            "    vec3 d = normalize(vec3(full.x, max(full.y, 0.004), full.z));");
    // Below the horizon: the streets. Just above it: a skyline, so that cars and windows reflect a city
    Replace(fs, "finalColor = vec4(sky, 1.0);",
            "float cz = floor(azm * 9.0), blockH = 0.05 + 0.16 * hash21(vec2(cz, 3.0)) * hash21(vec2(floor(azm * 3.1), 8.0));\n"
            "    vec3 wall = mix(uGroundCol * (0.8 + 0.7 * hash21(vec2(cz, 5.0))), uFogColor, 0.35);\n"
            "    vec2 wc = vec2(azm * 90.0, full.y * 70.0);\n"
            "    wall = mix(wall, vec3(1.0, 0.75, 0.45) * 0.9, step(0.72, hash21(floor(wc))) * uDayNight.w * step(0.3, fract(wc.x)) * step(0.4, fract(wc.y)));\n"
            "    sky = mix(sky, wall, smoothstep(blockH + 0.006, blockH - 0.006, full.y) * 0.9);\n"
            "    sky = mix(sky, uGroundCol, smoothstep(0.01, -0.06, full.y));\n"
            "    finalColor = vec4(sky, 1.0);");
    envShader_    = gfx::LoadShader(kFullVS, fs.c_str());
    gatherShader_ = gfx::LoadShader(kFullVS, kGatherFS);
    blurShader_   = gfx::LoadShader(kFullVS, kBlurFS);
    aoShader_     = gfx::LoadShader(kFullVS, kAoFS);
    steadyShader_ = gfx::LoadShader(kFullVS, kSteadyFS);
    bg::OnGpu([&] {
    const unsigned int def = rlGetShaderIdDefault();
    ok = ok && envShader_.id != def && gatherShader_.id != def && blurShader_.id != def && envShader_.id && gatherShader_.id && blurShader_.id && aoShader_.id && aoShader_.id != def;
    if (ok) {
        Sampler(gatherShader_, "uDepth", kUnitDepth);
        Sampler(gatherShader_, "uShNear", kUnitShadowNear);
        Sampler(gatherShader_, "uShFar", kUnitShadowFar);
        Sampler(blurShader_, "uDepth", kUnitDepth);
        Sampler(blurShader_, "uSrc", kUnitAux);
        Sampler(aoShader_, "uSrc", kUnitAux);
    }
    if (steadyShader_.id && steadyShader_.id != def) {
        Sampler(steadyShader_, "uSrc", kUnitAux);
        Sampler(steadyShader_, "uHist", kUnitPhoto);
        Sampler(steadyShader_, "uDepth", kUnitDepth);
    }
    });
    ready_ = ok;
    // Photographed leaves; without the file the shader draws its own
    const std::string leafFile = std::string(GetApplicationDirectory()) + "textures/leaves.png";
    if (ok && FileExists(leafFile.c_str())) {
        Image im = LoadImage(leafFile.c_str());
        bg::OnGpu([&] {
        leaves_ = LoadTextureFromImage(im);
        GenTextureMipmaps(&leaves_);
        SetTextureFilter(leaves_, TEXTURE_FILTER_TRILINEAR);
        SetTextureFilter(leaves_, TEXTURE_FILTER_ANISOTROPIC_4X);
        SetTextureWrap(leaves_, TEXTURE_WRAP_CLAMP);
        });
        UnloadImage(im);
    }
    if (ok) TraceLog(LOG_INFO, "[REALISM] Shadow maps %d, sky map %dx%d, %d relief textures ready in %.0f ms", kShadowSize, kEnvW, kEnvH, kMatLayers, (GetTime() - t0) * 1000.0);
    else    TraceLog(LOG_WARNING, "[REALISM] Advanced rendering unavailable on this graphics card");
}

void Realism::NeedPhotos() {
    if (photosIn_ || !ready_ || photoThread_.joinable()) return;
    if (!loadBehind) { BuildMaterials(); photosIn_ = true; return; }
    PrepareMaterials();
    photoThread_ = std::thread([this]() { bg::Enter(); BuildMaterials(); photosIn_ = true; TraceLog(LOG_INFO, "[LOAD] textures lues a la demande"); });
}

void Realism::Shutdown() {
    if (photoThread_.joinable()) { while (!photosIn_) bg::Pump(0.05); photoThread_.join(); }
    photosIn_ = false;
    auto tex = [](unsigned int& t) { if (t) { glDeleteTextures(1, &t); t = 0; } };
    auto fbo = [](unsigned int& f) { if (f) { glDeleteFramebuffers(1, &f); f = 0; } };
    for (int i = 0; i < 2; ++i) { tex(shadowTex_[i]); fbo(shadowFbo_[i]); tex(auxTex_[i]); fbo(auxFbo_[i]); tex(histTex_[i]); fbo(histFbo_[i]); tex(kept_[i].tex); fbo(kept_[i].fbo); kept_[i] = KeptShadow{}; }
    histW_ = histH_ = 0; histOk_ = false;
    tex(materials_); tex(heights_); tex(photos_); tex(envTex_); fbo(envFbo_); tex(reflTex_); fbo(reflFbo_); tex(depthTex_); fbo(depthFbo_);
    if (cmpSampler_) { glDeleteSamplers(1, &cmpSampler_); cmpSampler_ = 0; }
    if (emptyVao_)   { glDeleteVertexArrays(1, &emptyVao_); emptyVao_ = 0; }
    for (Shader* s : { &envShader_, &gatherShader_, &blurShader_, &aoShader_, &steadyShader_ }) if (s->id > 0) { UnloadShader(*s); *s = Shader{}; }
    if (leaves_.id) { UnloadTexture(leaves_); leaves_ = Texture2D{}; }
    ready_ = auxReady_ = false;
    w_ = h_ = reflW_ = reflH_ = 0;
    if (reflRb_) { glDeleteRenderbuffers(1, &reflRb_); reflRb_ = 0; }
}

void Realism::SetupLightingShader(Shader s) {
    Sampler(s, "uEnvMap", kUnitEnv);
    Sampler(s, "uMatTex", kUnitMaterials);
    Sampler(s, "uMatH", kUnitHeights);
    Sampler(s, "uPhoto", kUnitPhoto);
    Sampler(s, "uGlow", kUnitGlow);
    Sampler(s, "uLeaves", kUnitLeaves);
    Sampler(s, "uShNear", kUnitShadowNear);
    Sampler(s, "uShFar", kUnitShadowFar);
    Sampler(s, "uShRaw", kUnitShadowRaw);
    Sampler(s, "uRefl", kUnitReflection);
}

void Realism::BindForLighting() const {
    if (!ready_) return;
    BindTex(kUnitEnv, GL_TEXTURE_2D, envTex_);
    BindTex(kUnitMaterials, GL_TEXTURE_2D_ARRAY, materials_);
    BindTex(kUnitHeights, GL_TEXTURE_2D_ARRAY, heights_);
    BindTex(kUnitPhoto, GL_TEXTURE_2D_ARRAY, photos_);
    BindTex(kUnitGlow, GL_TEXTURE_2D, glow_);
    BindTex(kUnitLeaves, GL_TEXTURE_2D, leaves_.id);
    BindTex(kUnitShadowNear, GL_TEXTURE_2D, shadowTex_[0]);
    BindTex(kUnitShadowFar, GL_TEXTURE_2D, shadowTex_[1]);
    BindTex(kUnitShadowRaw, GL_TEXTURE_2D, shadowTex_[0]);
    BindTex(kUnitReflection, GL_TEXTURE_2D, reflTex_);
    glBindSampler(kUnitShadowNear, cmpSampler_);
    glBindSampler(kUnitShadowFar, cmpSampler_);
}

void Realism::UnbindShadows() const {
    for (int u : { kUnitShadowNear, kUnitShadowFar, kUnitShadowRaw, kUnitReflection }) BindTex(u, GL_TEXTURE_2D, 0);
}

bool Realism::InCascade(int c, Vector3 p, float radius) const {
    const float texel = 2.0f * (c == 0 ? kNearRadius : kFarRadius) / static_cast<float>(kShadowSize);
    const float r = (c == 0 ? kNearRadius : kFarRadius) + radius + (wide_ ? texel * kShadowMargin : 0.0f);
    const Vector3 d = Vector3Subtract(p, wide_ ? kept_[c].center : shadowCenter_[c]);
    // Tall objects can throw their shadow from outside the disc
    return d.x * d.x + d.z * d.z < (r + (c == 0 ? 70.0f : 60.0f)) * (r + (c == 0 ? 70.0f : 60.0f));
}

// Centre of a map in the axes of the light, snapped to the grid: the edges do not crawl when driving
Vector3 Realism::Aim(int c, const Camera3D& cam, Vector3 L, Matrix& view, Vector3& center) const {
    const float r = (c == 0) ? kNearRadius : kFarRadius;
    Vector3 fwd = Vector3Subtract(cam.target, cam.position);
    fwd.y = 0.0f;
    fwd = Vector3Normalize(fwd);
    center = Vector3Add(cam.position, Vector3Scale(fwd, r * 0.72f));
    view = MatrixLookAt(L, { 0, 0, 0 }, { 0, 1, 0 });
    Vector3 v = Vector3Transform(center, view);
    const float texel = 2.0f * r / static_cast<float>(kShadowSize);
    v.x = std::floor(v.x / texel) * texel;
    v.y = std::floor(v.y / texel) * texel;
    v.z = std::floor(v.z);
    return v;
}

void Realism::OpenShadow(const Camera3D& cam, const Matrix& view, const Matrix& proj, bool clear) {
    BeginMode3D(cam);
    rlSetMatrixProjection(proj);
    rlSetMatrixModelview(view);
    if (clear) glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.6f, 3.0f);
    glEnable(GL_DEPTH_CLAMP);
    rlDisableBackfaceCulling();
}

void Realism::BeginShadow(int c, const Camera3D& cam, Vector3 toLight) {
    SaveTarget();
    const float r = (c == 0) ? kNearRadius : kFarRadius;
    Matrix view;
    const Vector3 v = Aim(c, cam, Vector3Normalize(toLight), view, shadowCenter_[c]);
    const Matrix proj = MatrixOrtho(v.x - r, v.x + r, v.y - r, v.y + r, -v.z - kShadowDepth, -v.z + kShadowDepth);
    shadowVP_[c] = MatrixMultiply(view, proj);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_[c]);
    glViewport(0, 0, kShadowSize, kShadowSize);
    OpenShadow(cam, view, proj, true);
}

Realism::Fixed Realism::AskFixed(int c, const Camera3D& cam, Vector3 toLight, const std::function<uint32_t()>& key) {
    KeptShadow& k = kept_[c];
    const float texel = 2.0f * (c == 0 ? kNearRadius : kFarRadius) / static_cast<float>(kShadowSize);
    const Vector3 L = Vector3Normalize(toLight);
    Matrix view;
    Vector3 center;
    const Vector3 v = Aim(c, cam, L, view, center);
    const bool sameLight = k.light.x == L.x && k.light.y == L.y && k.light.z == L.z;
    const float reach = texel * (kShadowMargin - 1);
    if (k.age < 1000000) ++k.age;
    wide_ = true;
    if (k.ok && sameLight && std::fabs(v.x - k.spot.x) <= reach && std::fabs(v.y - k.spot.y) <= reach && key() == k.key) { wide_ = false; return Fixed::Ready; }
    if (!k.tex) {
        const int size = kShadowSize + 2 * kShadowMargin;
        SaveTarget();
        glGenTextures(1, &k.tex);
        glBindTexture(GL_TEXTURE_2D, k.tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
        TexParams(GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &k.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, k.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, k.tex, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        k.broken = glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE;
        RestoreTarget();
    }
    // The light turns, or something changes at every picture: keeping it would cost more than it saves
    const bool busy = (k.light.x != 0.0f || k.light.y != 0.0f) && (!sameLight || k.age < (k.ok ? 3 : 8));
    k.light = L;
    if (k.broken || busy) { if (k.ok || !sameLight) k.age = 0; k.ok = false; wide_ = false; return Fixed::Direct; }
    k.center = center; k.spot = v;
    k.key = key();
    k.ok = true; k.age = 0;
    wide_ = false;
    return Fixed::ToDraw;
}

void Realism::BeginFixed(int c, const Camera3D& cam) {
    SaveTarget();
    KeptShadow& k = kept_[c];
    const float base = (c == 0) ? kNearRadius : kFarRadius, r = base * static_cast<float>(kShadowSize + 2 * kShadowMargin) / static_cast<float>(kShadowSize);
    const Matrix view = MatrixLookAt(k.light, { 0, 0, 0 }, { 0, 1, 0 });
    const Matrix proj = MatrixOrtho(k.spot.x - r, k.spot.x + r, k.spot.y - r, k.spot.y + r, -k.spot.z - kShadowDepth, -k.spot.z + kShadowDepth);
    wide_ = true;
    glBindFramebuffer(GL_FRAMEBUFFER, k.fbo);
    glViewport(0, 0, kShadowSize + 2 * kShadowMargin, kShadowSize + 2 * kShadowMargin);
    OpenShadow(cam, view, proj, true);
}

void Realism::BeginShadowOver(int c, const Camera3D& cam, Vector3 toLight) {
    SaveTarget();
    const KeptShadow& k = kept_[c];
    const float r = (c == 0) ? kNearRadius : kFarRadius, texel = 2.0f * r / static_cast<float>(kShadowSize);
    Matrix view;
    const Vector3 v = Aim(c, cam, Vector3Normalize(toLight), view, shadowCenter_[c]);
    const int dx = static_cast<int>(std::lround((v.x - k.spot.x) / texel)), dy = static_cast<int>(std::lround((v.y - k.spot.y) / texel));
    // Same grid and same depths as the kept map: a plain copy, moved by whole texels
    const float cx = k.spot.x + static_cast<float>(dx) * texel, cy = k.spot.y + static_cast<float>(dy) * texel;
    const Matrix proj = MatrixOrtho(cx - r, cx + r, cy - r, cy + r, -k.spot.z - kShadowDepth, -k.spot.z + kShadowDepth);
    shadowVP_[c] = MatrixMultiply(view, proj);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, k.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, shadowFbo_[c]);
    glBlitFramebuffer(kShadowMargin + dx, kShadowMargin + dy, kShadowMargin + dx + kShadowSize, kShadowMargin + dy + kShadowSize, 0, 0, kShadowSize, kShadowSize, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_[c]);
    glViewport(0, 0, kShadowSize, kShadowSize);
    OpenShadow(cam, view, proj, false);
}

void Realism::EndShadow() {
    rlDrawRenderBatchActive();
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_DEPTH_CLAMP);
    rlEnableBackfaceCulling();
    EndMode3D();
    RestoreTarget();
    wide_ = false;
}

void Realism::DrawFullscreen() const {
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

void Realism::BakeSky(const SkyState& st) {
    if (!ready_ || (st.key == envKey_ && std::fabs(st.time - envTime_) < 0.5f)) return;
    envKey_  = st.key;
    envTime_ = st.time;
    SaveTarget();
    const float sunP[4]  = { 0.99955f, 0.99985f, 26.0f * st.sunFade, 0.55f * st.sunFade }, moonP[4] = { 0.9994f, 0.9997f, 3.0f, 0.12f }, extra[4] = { 0.86f, 0.51f, 0.05f, 0.9f }, zero[4] = {};
    Uniform(envShader_, "uLightDir",   &st.light,    SHADER_UNIFORM_VEC3);
    Uniform(envShader_, "uSunTrueDir", &st.sun,      SHADER_UNIFORM_VEC3);
    Uniform(envShader_, "uMoonDir",    &st.moon,     SHADER_UNIFORM_VEC3);
    Uniform(envShader_, "uFogColor",   &st.fog,      SHADER_UNIFORM_VEC3);
    Uniform(envShader_, "uWeather",    st.weather,   SHADER_UNIFORM_VEC4);
    Uniform(envShader_, "uDayNight",   st.dayNight,  SHADER_UNIFORM_VEC4);
    Uniform(envShader_, "uCelestial",  st.celestial, SHADER_UNIFORM_VEC4);
    Uniform(envShader_, "uSunParams",  sunP,         SHADER_UNIFORM_VEC4);
    Uniform(envShader_, "uMoonParams", moonP,        SHADER_UNIFORM_VEC4);
    Uniform(envShader_, "uSkyExtra",   extra,        SHADER_UNIFORM_VEC4);
    Uniform(envShader_, "uSnow",       zero,         SHADER_UNIFORM_VEC4);
    Uniform(envShader_, "uTime",       &st.time,     SHADER_UNIFORM_FLOAT);
    Uniform(envShader_, "uRealistic",  &st.realistic, SHADER_UNIFORM_FLOAT);
    Uniform(envShader_, "uGroundCol",  st.ground,    SHADER_UNIFORM_VEC3);
    BindTex(kUnitEnv, GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, envFbo_);
    glViewport(0, 0, kEnvW, kEnvH);
    rlDisableColorBlend(); rlDisableDepthTest(); rlDisableBackfaceCulling();
    rlEnableShader(envShader_.id);
    DrawFullscreen();
    rlDisableShader();
    rlEnableColorBlend(); rlEnableBackfaceCulling();
    BindTex(kUnitEnv, GL_TEXTURE_2D, envTex_);
    glActiveTexture(GL_TEXTURE0 + kUnitEnv);
    glGenerateMipmap(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    RestoreTarget();
}

bool Realism::BeginReflection(int sceneW, int sceneH, int divisor) {
    if (!ready_) return false;
    SaveTarget();
    const int w = std::max(64, sceneW / divisor), h = std::max(64, sceneH / divisor);
    if (w != reflW_ || h != reflH_) {
        if (reflTex_) glDeleteTextures(1, &reflTex_);
        if (reflFbo_) glDeleteFramebuffers(1, &reflFbo_);
        ColorTarget(reflTex_, reflFbo_, w, h, GL_LINEAR_MIPMAP_LINEAR, GL_CLAMP_TO_EDGE);
        // Kept as a member: deleting it while its target is bound would detach it, and the city would be drawn without depth
        if (!reflRb_) glGenRenderbuffers(1, &reflRb_);
        glBindRenderbuffer(GL_RENDERBUFFER, reflRb_);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, reflRb_);
        glBindTexture(GL_TEXTURE_2D, 0);
        reflW_ = w; reflH_ = h;
    }
    BindTex(kUnitReflection, GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, reflFbo_);
    glViewport(0, 0, w, h);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    return true;
}

void Realism::EndReflection() {
    rlDrawRenderBatchActive();
    BindTex(kUnitReflection, GL_TEXTURE_2D, reflTex_);
    glActiveTexture(GL_TEXTURE0 + kUnitReflection);
    glGenerateMipmap(GL_TEXTURE_2D); // Rough ground reads the blurred levels
    glActiveTexture(GL_TEXTURE0);
    RestoreTarget();
}

void Realism::EnsureTargets(int w, int h) {
    if (!ready_ || (w == w_ && h == h_)) return;
    int fbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    for (int i = 0; i < 2; ++i) {
        if (auxTex_[i]) glDeleteTextures(1, &auxTex_[i]);
        if (auxFbo_[i]) glDeleteFramebuffers(1, &auxFbo_[i]);
    }
    if (depthTex_) glDeleteTextures(1, &depthTex_);
    if (depthFbo_) glDeleteFramebuffers(1, &depthFbo_);
    glGenTextures(1, &depthTex_);
    glBindTexture(GL_TEXTURE_2D, depthTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    TexParams(GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &depthFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, depthFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTex_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    auxW_ = std::max(32, w / 2);
    auxH_ = std::max(32, h / 2);
    for (int i = 0; i < 2; ++i) ok = ColorTarget(auxTex_[i], auxFbo_[i], auxW_, auxH_, GL_LINEAR, GL_CLAMP_TO_EDGE) && ok;
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<unsigned int>(fbo));
    w_ = w; h_ = h;
    auxReady_ = ok;
}

void Realism::CopyDepth(int w, int h) {
    if (!auxReady_ || w != w_ || h != h_) return;
    rlDrawRenderBatchActive();
    int fbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    BindTex(kUnitDepth, GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<unsigned int>(fbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, depthFbo_);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<unsigned int>(fbo));
    BindTex(kUnitDepth, GL_TEXTURE_2D, depthTex_);
}

void Realism::Gather(const Camera3D& cam, const GatherParams& p) {
    if (!auxReady_) return;
    SaveTarget();
    const float tv = std::tan(cam.fovy * 0.5f * DEG2RAD), th = tv * static_cast<float>(w_) / static_cast<float>(h_);
    const Vector3 f = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    const Vector3 rgt = Vector3Normalize(Vector3CrossProduct(f, cam.up)), up = Vector3CrossProduct(rgt, f);
    const Vector3 r1 = Vector3Scale(rgt, th), u1 = Vector3Scale(up, tv);
    const float n = static_cast<float>(rlGetCullDistanceNear()), fr = static_cast<float>(rlGetCullDistanceFar());
    const float clip[4] = { n, fr, 0.5f * static_cast<float>(h_) / tv, p.ao }, air[4] = { p.haze, p.time, p.lampPower, p.sunPower };
    const float head[4] = { p.headDir.x, p.headDir.y, p.headDir.z, p.headPower };
    Uniform(gatherShader_, "uCam",   &cam.position, SHADER_UNIFORM_VEC3);
    Uniform(gatherShader_, "uFwd",   &f,  SHADER_UNIFORM_VEC3);
    Uniform(gatherShader_, "uRight", &r1, SHADER_UNIFORM_VEC3);
    Uniform(gatherShader_, "uUp",    &u1, SHADER_UNIFORM_VEC3);
    Uniform(gatherShader_, "uClip",  clip, SHADER_UNIFORM_VEC4);
    Uniform(gatherShader_, "uAir",   air,  SHADER_UNIFORM_VEC4);
    Uniform(gatherShader_, "uLight",  &p.light,    SHADER_UNIFORM_VEC3);
    Uniform(gatherShader_, "uSunCol", &p.sunColor, SHADER_UNIFORM_VEC3);
    Uniform(gatherShader_, "uHeadPos", &p.headPos, SHADER_UNIFORM_VEC3);
    Uniform(gatherShader_, "uHeadDir", head,       SHADER_UNIFORM_VEC4);
    Uniform(gatherShader_, "uLamps",    p.lamps,    SHADER_UNIFORM_VEC4, 16);
    Uniform(gatherShader_, "uFlashPos", p.flashPos, SHADER_UNIFORM_VEC4, 4);
    Uniform(gatherShader_, "uFlashCol", p.flashCol, SHADER_UNIFORM_VEC3, 4);
    SetShaderValueMatrix(gatherShader_, GetShaderLocation(gatherShader_, "uShVP0"), shadowVP_[0]);
    SetShaderValueMatrix(gatherShader_, GetShaderLocation(gatherShader_, "uShVP1"), shadowVP_[1]);
    BindForLighting();
    BindTex(kUnitDepth, GL_TEXTURE_2D, depthTex_);
    BindTex(kUnitAux, GL_TEXTURE_2D, 0);
    rlDisableColorBlend(); rlDisableDepthTest(); rlDisableBackfaceCulling();
    glViewport(0, 0, auxW_, auxH_);
    glBindFramebuffer(GL_FRAMEBUFFER, auxFbo_[0]);
    rlEnableShader(gatherShader_.id);
    DrawFullscreen();
    const float bclip[2] = { n, fr };
    Uniform(blurShader_, "uClip", bclip, SHADER_UNIFORM_VEC2);
    for (int i = 0; i < 2; ++i) {
        const float dir[2] = { i == 0 ? 1.0f / static_cast<float>(auxW_) : 0.0f, i == 1 ? 1.0f / static_cast<float>(auxH_) : 0.0f };
        Uniform(blurShader_, "uDir", dir, SHADER_UNIFORM_VEC2);
        BindTex(kUnitAux, GL_TEXTURE_2D, auxTex_[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, auxFbo_[1 - i]);
        rlEnableShader(blurShader_.id);
        DrawFullscreen();
        BindTex(kUnitAux, GL_TEXTURE_2D, 0);
    }
    rlDisableShader();
    rlEnableColorBlend(); rlEnableBackfaceCulling();
    RestoreTarget();
}

// The camera moves by less than a pixel from one frame to the next: together they draw smooth edges
void Realism::Jitter(float& x, float& y) {
    auto halton = [](int i, int b) { float f = 1.0f, r = 0.0f; for (; i > 0; i /= b) { f /= static_cast<float>(b); r += f * static_cast<float>(i % b); } return r - 0.5f; };
    step_ = step_ % 8 + 1;
    x = 2.0f * halton(step_, 2) / static_cast<float>(std::max(1, w_));
    y = 2.0f * halton(step_, 3) / static_cast<float>(std::max(1, h_));
}

void Realism::Steady(unsigned int sceneTex, unsigned int sceneFbo, const Camera3D& cam, const Matrix& car, float dt) {
    if (!auxReady_ || !steadyShader_.id || steadyShader_.id == rlGetShaderIdDefault()) return;
    rlDrawRenderBatchActive();
    SaveTarget();
    if (savedFbo_ != static_cast<int>(sceneFbo)) { // Multisampled target: resolved first
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<unsigned int>(savedFbo_));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sceneFbo);
        glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    if (histW_ != w_ || histH_ != h_) {
        for (int i = 0; i < 2; ++i) {
            if (histTex_[i]) glDeleteTextures(1, &histTex_[i]);
            if (histFbo_[i]) glDeleteFramebuffers(1, &histFbo_[i]);
            ColorTarget(histTex_[i], histFbo_[i], w_, h_, GL_LINEAR, GL_CLAMP_TO_EDGE);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        histW_ = w_; histH_ = h_; histOk_ = false;
    }
    View v;
    const float tv = std::tan(cam.fovy * 0.5f * DEG2RAD), th = tv * static_cast<float>(w_) / static_cast<float>(h_);
    v.pos = cam.position;
    v.f = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    const Vector3 rgt = Vector3Normalize(Vector3CrossProduct(v.f, cam.up)), up = Vector3CrossProduct(rgt, v.f);
    v.car = car; v.tx = th; v.ty = tv; v.r = rgt; v.u = up;
    if (Vector3Distance(v.pos, last_.pos) > 9.0f || Vector3DotProduct(v.f, last_.f) < 0.55f) histOk_ = false; // Cut: nothing to keep
    if (!histOk_) last_ = v;
    const Vector3 r1 = Vector3Scale(v.r, v.tx), u1 = Vector3Scale(v.u, v.ty), r0 = Vector3Scale(last_.r, 1.0f / last_.tx), u0 = Vector3Scale(last_.u, 1.0f / last_.ty);
    const float clip[4] = { static_cast<float>(rlGetCullDistanceNear()), static_cast<float>(rlGetCullDistanceFar()), histOk_ ? std::clamp(1.0f - std::exp(-dt / 0.09f), 0.05f, 0.35f) : 1.0f, 0.0f };
    Uniform(steadyShader_, "uClip", clip, SHADER_UNIFORM_VEC4);
    Uniform(steadyShader_, "uCam", &v.pos, SHADER_UNIFORM_VEC3);       Uniform(steadyShader_, "uFwd", &v.f, SHADER_UNIFORM_VEC3);
    Uniform(steadyShader_, "uRight", &r1, SHADER_UNIFORM_VEC3);        Uniform(steadyShader_, "uUp", &u1, SHADER_UNIFORM_VEC3);
    Uniform(steadyShader_, "uCam0", &last_.pos, SHADER_UNIFORM_VEC3);  Uniform(steadyShader_, "uFwd0", &last_.f, SHADER_UNIFORM_VEC3);
    Uniform(steadyShader_, "uRight0", &r0, SHADER_UNIFORM_VEC3);       Uniform(steadyShader_, "uUp0", &u0, SHADER_UNIFORM_VEC3);
    SetShaderValueMatrix(steadyShader_, GetShaderLocation(steadyShader_, "uCarInv"), MatrixInvert(v.car));
    SetShaderValueMatrix(steadyShader_, GetShaderLocation(steadyShader_, "uCar0"), last_.car);
    BindTex(kUnitDepth, GL_TEXTURE_2D, depthTex_);
    BindTex(kUnitAux, GL_TEXTURE_2D, sceneTex);
    BindTex(kUnitPhoto, GL_TEXTURE_2D_ARRAY, 0);
    BindTex(kUnitPhoto, GL_TEXTURE_2D, histTex_[hist_]);
    rlDisableColorBlend(); rlDisableDepthTest(); rlDisableBackfaceCulling();
    glViewport(0, 0, w_, h_);
    hist_ = 1 - hist_;
    glBindFramebuffer(GL_FRAMEBUFFER, histFbo_[hist_]);
    rlEnableShader(steadyShader_.id);
    DrawFullscreen();
    rlDisableShader();
    BindTex(kUnitPhoto, GL_TEXTURE_2D, 0);
    BindTex(kUnitAux, GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, histFbo_[hist_]);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<unsigned int>(savedFbo_));
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    rlEnableColorBlend(); rlEnableBackfaceCulling(); rlEnableDepthTest();
    RestoreTarget();
    last_ = v; histOk_ = true;
}

void Realism::ApplyOcclusion() {
    if (!auxReady_) return;
    BindTex(kUnitAux, GL_TEXTURE_2D, auxTex_[0]);
    rlDisableDepthTest(); rlDisableDepthMask(); rlDisableBackfaceCulling();
    glBlendFunc(GL_DST_COLOR, GL_ZERO);
    rlEnableShader(aoShader_.id);
    DrawFullscreen();
    rlDisableShader();
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    rlEnableBackfaceCulling(); rlEnableDepthMask(); rlEnableDepthTest();
}

void Realism::BindAux() const {
    BindTex(kUnitAux, GL_TEXTURE_2D, auxTex_[0]);
    BindTex(kUnitDepth, GL_TEXTURE_2D, depthTex_);
}

bool SeenSurface::Begin() {
    if (!q_[0]) glGenQueries(3, q_);
    for (int k = 0; k < 3; ++k) {
        const int i = (at_ + k) % 3;
        if (!asked_[i]) continue;
        unsigned int ready = 0, any = 0;
        glGetQueryObjectuiv(q_[i], GL_QUERY_RESULT_AVAILABLE, &ready);
        if (!ready) continue;
        glGetQueryObjectuiv(q_[i], GL_QUERY_RESULT, &any);
        asked_[i] = false;
        idle_ = any ? 0 : std::min(idle_ + 1, 1000);
    }
    if (asked_[at_]) { idle_ = 0; return false; } // Too late: seen, to be safe
    glBeginQuery(GL_ANY_SAMPLES_PASSED, q_[at_]);
    return true;
}

void SeenSurface::End() {
    glEndQuery(GL_ANY_SAMPLES_PASSED);
    asked_[at_] = true;
    at_ = (at_ + 1) % 3;
}

void SeenSurface::Shutdown() { if (q_[0]) glDeleteQueries(3, q_); *this = SeenSurface{}; }

} // namespace game
