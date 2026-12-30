#include "screen_blood.h"
#include "deathmatch.h"
#include "gfx.h"
#include "loading.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

constexpr size_t kMaxDrops = 26;

const char* kVS = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;
uniform mat4 mvp;
out vec2 uv;
out vec4 tint;
void main() { uv = vertexTexCoord; tint = vertexColor; gl_Position = mvp * vec4(vertexPosition, 1.0); }
)";

// One quad per drop. uv: x across (-1..1 = twice the radius), y down from the centre of the drop, in the same unit
const char* kFS = R"(#version 330
in vec2 uv;
in vec4 tint;
uniform vec4 uDrop;   // seed, length of the trail (in radii), dried part 0..1, pixels per radius
out vec4 finalColor;
float hash(float n) { return fract(sin(n) * 43758.5453); }
float noise(float x) { float i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f); return mix(hash(i), hash(i + 1.0), f) * 2.0 - 1.0; }
float shape(vec2 p) {
    float a = atan(p.x, p.y);
    float edge = 1.0 + 0.075 * sin(a * 3.0 + uDrop.x * 6.0) + 0.05 * sin(a * 5.0 + uDrop.x * 17.0);
    float heavy = 1.0 - 0.10 * p.y;                              // Heavier at the bottom
    float d = length(p * vec2(heavy, 0.94)) - edge * 0.78;
    if (uDrop.y > 0.05) {                                        // The trail gets thinner towards the place where the drop landed
        float t = clamp(-p.y / uDrop.y, 0.0, 1.0);
        float side = 0.10 * noise(p.y * 0.55 + uDrop.x * 31.0) * smoothstep(0.0, 1.5, -p.y);
        float w = mix(0.46, 0.13, sqrt(t)) * (1.0 - uDrop.z * 0.85 * t) * (1.0 + 0.16 * noise(p.y * 1.4 + uDrop.x * 9.0));
        float s = max(abs(p.x - side) - w, max(p.y, -p.y - uDrop.y));
        float k = 0.42, h = clamp(0.5 + 0.5 * (s - d) / k, 0.0, 1.0);
        d = mix(s, d, h) - k * h * (1.0 - h);
    }
    return d;
}
void main() {
    float d = shape(uv), aa = 1.4 / uDrop.w;
    float cover = smoothstep(aa, -aa, d);
    if (cover < 0.004) discard;
    float e = 0.05;
    vec2 g = vec2(shape(uv + vec2(e, 0.0)) - d, shape(uv + vec2(0.0, e)) - d) / e;
    float thick = smoothstep(0.0, 0.62, -d);                     // Rounded surface of a liquid
    vec3 n = normalize(vec3(g * (1.0 - thick), 0.35 + thick));
    float glint = pow(max(dot(n, normalize(vec3(-0.45, -0.62, 0.62))), 0.0), 42.0);
    float under = pow(max(dot(n, normalize(vec3(0.40, 0.70, 0.45))), 0.0), 7.0);
    vec3 c = mix(vec3(0.42, 0.010, 0.012), vec3(0.17, 0.000, 0.004), thick) + vec3(0.40, 0.03, 0.02) * under * 0.55;
    c += vec3(1.0, 0.86, 0.82) * glint * 0.62;
    float a = cover * mix(0.66, 0.90, thick) * tint.a;
    finalColor = vec4(c, a);
}
)";

float Rnd(float a, float b) { return a + (b - a) * static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f; }

} // namespace

void ScreenBlood::Init() {
    shader_ = gfx::LoadShader(kVS, kFS);
    bg::OnMain([&] {
        if (shader_.id == rlGetShaderIdDefault()) shader_ = Shader{};
        if (shader_.id) locDrop_ = GetShaderLocation(shader_, "uDrop");
    });
}

void ScreenBlood::Shutdown() {
    if (shader_.id) UnloadShader(shader_);
    shader_ = Shader{};
    drops_.clear();
}

void ScreenBlood::Splash(float power) {
    const int n = 4 + static_cast<int>(std::round(4.0f * power)), specks = 5 + static_cast<int>(6.0f * power);
    const float side = Rnd(-0.45f, 0.45f); // Each hit sprays one side a little more than the other
    for (int i = 0; i < n + specks; ++i) {
        const bool speck = i >= n;
        Drop d{};
        for (int tries = 0; tries < 12; ++tries) { // The road ahead stays clear
            d.x = Rnd(-0.86f, 0.86f) + side * 0.35f;
            d.y = Rnd(-0.44f, 0.30f);
            if ((d.x * d.x) / (0.34f * 0.34f) + (d.y * d.y) / (0.26f * 0.26f) > 1.0f) break;
        }
        d.r      = speck ? Rnd(0.0035f, 0.0085f) : Rnd(0.013f, 0.027f) * (0.85f + 0.35f * power);
        d.life   = speck ? Rnd(1.2f, 2.2f) : Rnd(2.2f, 3.6f);
        d.delay  = Rnd(0.0f, 0.10f);
        d.wobble = Rnd(0.0f, 6.28f);
        d.seed   = Rnd(0.0f, 1.0f);
        d.push   = speck ? 0.0f : Rnd(0.35f, 1.0f);
        drops_.push_back(d);
    }
    // Never a red screen: the oldest ones make room, they are already fading
    if (drops_.size() > kMaxDrops) drops_.erase(drops_.begin(), drops_.end() - static_cast<long>(kMaxDrops));
}

void ScreenBlood::Update(float dt, const DeathmatchWorld& dm, bool enabled) {
    dt = std::min(dt, 0.05f);
    wait_ = std::max(0.0f, wait_ - dt);
    const int hits = dm.GetPlayerPedHits();
    if (hits < seenHits_) { seenHits_ = hits; drops_.clear(); } // Another match
    if (hits > seenHits_) {
        seenHits_ = hits;
        if (enabled && wait_ <= 0.0f) { Splash(dm.GetPlayerPedHitPower()); wait_ = 0.22f; }
    }
    if (!enabled) { drops_.clear(); return; }
    const float speed = std::clamp(std::fabs(dm.GetPlayer().forwardSpeed) / 60.0f, 0.0f, 1.0f);
    for (Drop& d : drops_) {
        d.age += dt;
        const float t = d.age - d.delay;
        if (t < 0.0f || d.push <= 0.0f) continue;
        // Sticks for a moment, then runs down: faster when it is big, by fits and starts, slower as it empties itself
        const float hold = 0.20f + 0.45f * (1.0f - d.push), grip = 0.55f + 0.45f * std::sin(t * 3.1f + d.wobble);
        const float want = t < hold ? 0.0f : d.push * (d.r / 0.022f) * (0.07f + 0.11f * grip) * std::max(0.15f, 1.0f - t / d.life);
        d.vy    += (want - d.vy) * (1.0f - std::exp(-dt * 5.0f));
        const float dy = d.vy * dt;
        d.y     += dy;
        d.trail += dy;
        d.x     += (std::copysign(0.018f, d.x) * speed * d.push + 0.004f * std::sin(t * 2.3f + d.wobble)) * dt; // The wind spreads them a little
        d.r     *= std::exp(-dy * 1.5f);
    }
    drops_.erase(std::remove_if(drops_.begin(), drops_.end(), [](const Drop& d) { return d.age - d.delay >= d.life; }), drops_.end());
}

void ScreenBlood::Draw(float strength) const {
    if (!shader_.id || drops_.empty() || strength <= 0.0f) return;
    const float H = static_cast<float>(GetScreenHeight()), W = static_cast<float>(GetScreenWidth());
    rlDrawRenderBatchActive();
    BeginShaderMode(shader_);
    for (const Drop& d : drops_) {
        const float t = d.age - d.delay;
        if (t < 0.0f) continue;
        const float u = t / d.life, in = std::clamp(t / 0.07f, 0.0f, 1.0f);
        const float fade = u < 0.55f ? 1.0f : 0.5f + 0.5f * std::cos(PI * (u - 0.55f) / 0.45f); // Leaves without a visible end
        const float r = d.r * H * (1.0f + 0.55f * (1.0f - in) * (1.0f - in)) * (0.80f + 0.20f * fade);
        const float cx = W * 0.5f + d.x * H * std::min(1.0f, W / (H * 1.78f)), cy = H * 0.5f + d.y * H, trail = d.trail * H / r;
        const float v[4] = { d.seed, trail, u, r };
        rlDrawRenderBatchActive();
        SetShaderValue(shader_, locDrop_, v, SHADER_UNIFORM_VEC4);
        const float x0 = cx - 1.5f * r, x1 = cx + 1.5f * r, y0 = cy - (trail + 1.5f) * r, y1 = cy + 1.5f * r;
        rlSetTexture(rlGetTextureIdDefault());
        rlBegin(RL_QUADS);
        rlColor4ub(255, 255, 255, static_cast<unsigned char>(255.0f * std::clamp(fade * std::min(1.0f, in * 1.6f) * strength, 0.0f, 1.0f)));
        rlTexCoord2f(-1.5f, -(trail + 1.5f)); rlVertex2f(x0, y0);
        rlTexCoord2f(-1.5f, 1.5f);            rlVertex2f(x0, y1);
        rlTexCoord2f(1.5f, 1.5f);             rlVertex2f(x1, y1);
        rlTexCoord2f(1.5f, -(trail + 1.5f));  rlVertex2f(x1, y0);
        rlEnd();
        rlSetTexture(0);
    }
    EndShaderMode();
}

} // namespace game
