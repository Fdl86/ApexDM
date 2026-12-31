#include "renderer.h"
#include "blackbox.h"
#include "loading.h"
#include "raymath.h"
#include "rlgl.h"
#include "external/glad.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace game {

namespace {

// Embedded GLSL 330 arcade directional sunlight + vibrant sky fill + horizon haze
const char* kArcadeVS = R"(
#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;

uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;

out vec2 fragTexCoord;
out vec4 fragColor;
out vec3 fragNormal;
out vec3 fragWorldPos;
out vec3 fragLocalPos;

void main() {
    fragTexCoord = vertexTexCoord;
    fragColor    = vertexColor;
    fragLocalPos = vertexPosition;
    vec4 wp      = matModel * vec4(vertexPosition, 1.0);
    fragWorldPos = wp.xyz;
    vec3 wn      = (matNormal * vec4(vertexNormal, 0.0)).xyz;
    float wnLen  = length(wn);
    fragNormal   = (wnLen > 1e-5) ? (wn / wnLen) : vec3(0.0, 1.0, 0.0);
    gl_Position  = mvp * vec4(vertexPosition, 1.0);
}
)";

const char* kArcadeFS = R"(
#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
in vec3 fragNormal;
in vec3 fragWorldPos;
in vec3 fragLocalPos;

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec3 uLightDir;
uniform vec3 uCamPos;
uniform vec3 uFogColor;
uniform vec4 uWeather;           // x=wetness, y=fogDensity, z=rainIntensity, w=overcast
uniform vec4 uWeatherExtra;      // x=worldTime, y=roadMask, z=isRally, w=lightsFactor
uniform vec4 uRenderFlags;       // x=realisticMode (0/1), y=carGloss (0..1), z=materialMode (0=std,1=bldg,2=emissive,3=water), w=retroReflect
uniform vec4 uDayNight;          // x=dayFactor, y=duskFactor, z=nightFactor, w=urbanGlow
uniform vec3 uHeadlightPos;
uniform vec3 uHeadlightDir;
uniform vec4 uHeadlightParams;   // x=roadRange, y=spillRange, z=roadDecay, w=spillDecay
uniform vec4 uHeadlightState;    // x=leftHeadOp (0..1), y=rightHeadOp (0..1), z=beamStrength (0..1), w=unused
uniform vec4 uPlayerTail;        // xyz=player rear light world pos, w=intensity
uniform vec4 uPlayerTailDir;     // xyz=player backward dir (-fwd), w=range (m)
uniform vec4 uAheadTail;         // xyz=nearest car ahead rear pos, w=intensity
uniform vec4 uStreetLights[16];  // xyz=world pos of nearest lamp heads, w=intensity (smoothly faded at boundary)
uniform vec4 uStreetLightColor;  // rgb=tint, w=range (m)
uniform vec4 uStyle;             // x=celShading (0/1), y=postProcess (0/1), z=halftone cell size (px), w=unused
uniform vec4 uSnow;              // x=snowIntensity, y=snowAccum, z=unused, w=unused
uniform vec4 uCarDamage;         // x=front, y=rear, z=left (+X), w=right (-X) in 0..1 (0 for non-car meshes)
uniform vec4 uCarPaint;          // x=pattern, y=seed, z=special paint, w=wear (car paint only, material mode 9)
uniform vec3 uCarColB;
uniform vec3 uCarColC;
uniform vec4 uCarLines;          // Panel gaps: door front z, door rear z, sill y, bonnet rear z
uniform vec4 uFlashPos[4];       // Explosions and muzzle flashes: xyz, range
uniform vec3 uFlashCol[4];
uniform vec4 uCarDamageFx;      // x=engineSoot (0..1), y=seed, z=brokenHeadMask (0..3: 1=L,2=R,3=both), w=rearLightDead (0/1)
uniform sampler2D       uEnvMap;    // Procedural HDR sky panorama, blurred levels = rough reflections and ambient light
uniform sampler2D uLeaves;         // Photographed leaves: two twigs, half a palm frond, blossom
uniform sampler2D uGlow;           // Light of the shops and signs over the city plan, height of the ground in alpha
uniform vec4      uGlowP;          // Half width, lowest ground, range of the heights, power
uniform sampler2DArray  uPhoto;     // Photographed surfaces: colour (0.5 = average), roughness (0 = no photo for this layer)
uniform sampler2DArray  uMatTex;    // Relief textures: normal xy, albedo
uniform sampler2DArray  uMatH;      // Their height
uniform sampler2DShadow uShNear;
uniform sampler2DShadow uShFar;
uniform sampler2D       uShRaw;
uniform sampler2D       uRefl;      // Mirrored city
uniform mat4 uShVP0;
uniform mat4 uShVP1;
uniform vec4 uShadow;               // x=depth pass, y=quality (0 off, 1 light, 2 full), z=cloud shadows, w=sun or moon switched off (0..1)
uniform vec4 uReal;                 // x=advanced rendering, y=planar reflection, z=city, w=mirrored pass
uniform vec4 uScreen;               // xy=1 / size of the target
uniform vec4 uOccC[8];              // Cars that hide the lamps: centre, w=half width
uniform vec4 uOccF[8];              // forward, w=half length
uniform vec4 uOccU[8];              // up, w=half height
uniform int  uOccN;
uniform vec4 uSlice;                // Falling building: x..y = height of the drawn section, z = active
uniform vec4 uBite;                 // Corner torn off: x, z = corner, y = lowest height, w = width (0 = none)
uniform vec4 uHoles[16];            // Holes in the walls: along the wall, height, side, radius
uniform int  uHoleN;
uniform vec4 uFacade;               // x = damage of the building 0..1
uniform vec4 uClip;                 // ...cut at the level of the street, so that it never shows in a tunnel

out vec4 finalColor;

vec3 acesToneMap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise2D(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Height above the street, 0 at the ground and 1 at 40 m
float fy01(float y) { return clamp(abs(y) / 40.0, 0.0, 1.0); }

float fbm2(vec2 p) {
    return noise2D(p) * 0.65 + noise2D(p * 2.13 + vec2(17.1, 31.7)) * 0.35;
}

// ---- Advanced rendering helpers
float ign(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
vec2  vogel(int i, float n, float rot) { float a = float(i) * 2.3999632 + rot; return vec2(cos(a), sin(a)) * sqrt((float(i) + 0.5) / n); }
vec3  toLin(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }
vec3  toDisp(vec3 c) { return pow(max(c, vec3(0.0)), vec3(1.0 / 2.2)); }

vec3 envMap(vec3 d, float rough) {
    vec2 uv = vec2(atan(d.x, d.z) / 6.2831853 + 0.5, asin(clamp(d.y, -1.0, 1.0)) / 3.14159265 + 0.5);
    return textureLod(uEnvMap, uv, rough * 7.0).rgb;
}

// Shadow of the sun or the moon. The edge gets wider with the distance between the object and its shadow
float skyShadow(vec3 P, vec3 Ng, float ndl) {
    if (uShadow.y < 0.5) return 1.0;
    float slope = 1.0 - clamp(ndl, 0.0, 1.0);
    vec3  c0 = (uShVP0 * vec4(P + Ng * (0.03 + 0.07 * slope), 1.0)).xyz * 0.5 + 0.5;
    float e0 = max(abs(c0.x - 0.5), abs(c0.y - 0.5));
    float wN = 1.0 - smoothstep(0.42, 0.485, e0);
    bool  few = uShadow.y > 2.5; // The other readings come with the next pictures, which are blended together: the decimals count them
    float rot = ign(gl_FragCoord.xy + (few ? 5.588238 * floor(fract(uShadow.y) * 128.0 + 0.5) : 0.0)) * 6.2831853;
    float sN = 1.0, sF = 1.0;
    if (wN > 0.0) {
        float rad = 0.0012;
        c0.z -= 0.00004;
        float nb = 0.0;
        if (uShadow.y > 1.5) {
            float zb = 0.0;
            int nB = few ? 6 : 12;
            for (int i = 0; i < nB; ++i) {
                float d = texture(uShRaw, c0.xy + vogel(i, float(nB), rot) * 0.013).r;
                if (d < c0.z - 0.0002) { zb += d; nb += 1.0; }
            }
            if (nb > 0.5) rad = clamp((c0.z - zb / nb) * 840.0 * 0.022 / 96.0, 0.00045, 0.013);
        }
        int n = few ? 8 : ((uShadow.y > 1.5) ? 20 : 6);
        // The outer ring first: when it is lit or dark all around, so is the middle
        float acc = 0.0, zr = c0.z - rad * 0.06 * (0.2 + slope), ring = few ? 4.0 : (uShadow.y > 1.5 ? 7.0 : 6.0);
        int i = n - 1;
        for (; i >= n - int(ring); --i) acc += texture(uShNear, vec3(c0.xy + vogel(i, float(n), rot) * rad, zr));
        if (i >= 0 && ((acc > ring - 0.001 && nb < 0.5) || (acc < 0.001 && nb > (few ? 5.5 : 11.5)))) sN = acc / ring;
        else {
            for (; i >= 0; --i) acc += texture(uShNear, vec3(c0.xy + vogel(i, float(n), rot) * rad, zr));
            sN = acc / float(n);
        }
    }
    if (wN < 1.0) {
        vec3 c1 = (uShVP1 * vec4(P + Ng * (0.20 + 0.50 * slope), 1.0)).xyz * 0.5 + 0.5;
        float e1 = max(abs(c1.x - 0.5), abs(c1.y - 0.5));
        if (e1 < 0.495) {
            float acc = 0.0;
            for (int i = 7; i >= 4; --i) acc += texture(uShFar, vec3(c1.xy + vogel(i, 8.0, rot) * 0.0011, c1.z - 0.0003));
            if (acc > 0.001 && acc < 3.999) for (int i = 3; i >= 0; --i) acc += texture(uShFar, vec3(c1.xy + vogel(i, 8.0, rot) * 0.0011, c1.z - 0.0003));
            else acc *= 2.0;
            sF = mix(acc / 8.0, 1.0, smoothstep(0.44, 0.495, e1));
        }
    }
    return mix(sF, sN, wN);
}

// Shadow thrown by the cars in front of a lamp, a headlight or an explosion: soft box between the point and the light
bool gNearCar = false; // Is one of them close enough to matter? Asked once per pixel, not once per lamp
float carShadow(vec3 P, vec3 lamp) {
    if (!gNearCar) return 1.0;
    float s = 1.0;
    for (int i = 0; i < uOccN; ++i) {
        vec3 rel = P - uOccC[i].xyz;
        if (dot(rel, rel) > 170.0) continue;
        vec3 F = uOccF[i].xyz, U = uOccU[i].xyz, R = cross(U, F);
        vec3 h = vec3(uOccC[i].w, uOccU[i].w, uOccF[i].w);
        vec3 ro = vec3(dot(rel, R), dot(rel, U), dot(rel, F));
        if (all(lessThan(abs(ro), h * vec3(1.12, 1.35, 1.10)))) continue; // The car itself
        vec3 rl = lamp - uOccC[i].xyz;
        vec3 rd = vec3(dot(rl, R), dot(rl, U), dot(rl, F)) - ro;
        rd += vec3(1e-4) * (step(vec3(0.0), rd) * 2.0 - 1.0);
        vec3 a = (-h - ro) / rd, b = (h - ro) / rd;
        vec3 t1 = min(a, b), t2 = max(a, b);
        float tn = max(max(t1.x, t1.y), t1.z), tf = min(min(t2.x, t2.y), t2.z);
        float soft = 0.015 + 0.10 * clamp(tn, 0.0, 1.0);
        s *= 1.0 - 0.94 * smoothstep(-soft, soft * 1.6, tf - max(tn, 0.0)) * step(0.0, tf) * (1.0 - smoothstep(0.9, 1.0, tn));
    }
    return s;
}

// Sky hidden by the cars standing on the road
float carOcclusion(vec3 P) {
    if (!gNearCar) return 1.0;
    float s = 1.0;
    for (int i = 0; i < uOccN; ++i) {
        vec3 rel = P - uOccC[i].xyz;
        if (dot(rel, rel) > 30.0) continue;
        vec3 F = uOccF[i].xyz, U = uOccU[i].xyz, R = cross(U, F);
        vec3 h = vec3(uOccC[i].w, uOccU[i].w, uOccF[i].w);
        vec3 ro = vec3(dot(rel, R), dot(rel, U), dot(rel, F));
        float gap = -h.y - ro.y;
        if (gap < 0.0) continue;
        float d = length(max(abs(ro.xz) - h.xz * 0.86, 0.0));
        // Only right under the car: around it, the real shadows do the work
        s *= 1.0 - 0.80 * exp(-d * d / (0.012 + 0.10 * gap * gap)) * clamp(1.15 - gap * 0.42, 0.0, 1.0);
    }
    return s;
}

float ggx(float ndh, float a) { float a2 = a * a, d = ndh * ndh * (a2 - 1.0) + 1.0; return a2 / (3.14159265 * d * d + 1e-6); }

// Analytical procedural sky environment lookup matching kSkyFS across Day / Dusk / Night & Weather
vec3 evalRealisticEnv(vec3 R, vec3 L, vec3 fogCol, float fogDens, float rainInt, float overcast, float wTime, vec4 dayNight) {
    if (uReal.x > 0.5) return min(envMap(R, 0.10), vec3(5.0));
    float ry = R.y;
    float h  = clamp(ry, 0.0, 1.0);
    float dayF   = dayNight.x;
    float duskF  = dayNight.y;
    float nightF = dayNight.z;
    float urbanG = dayNight.w;
    float mistT  = clamp(overcast * 0.75 + fogDens * 0.60, 0.0, 1.0);
    float stormT = clamp(rainInt * 1.08 + max(0.0, overcast - 0.78) * 1.25, 0.0, 1.0);

    vec3 clearZenith  = vec3(0.04, 0.24, 0.74);
    vec3 clearHoriz   = vec3(0.64, 0.84, 0.98);
    vec3 fogZenith    = vec3(0.46, 0.53, 0.62);
    vec3 fogHoriz     = vec3(0.72, 0.78, 0.84);
    vec3 rainZenith   = vec3(0.08, 0.11, 0.16);
    vec3 rainHoriz    = vec3(0.24, 0.30, 0.38);

    vec3 dayZen = mix(mix(clearZenith, fogZenith, mistT), rainZenith, stormT);
    vec3 dayHor = mix(mix(clearHoriz,  fogHoriz,  mistT), rainHoriz,  stormT);

    vec3 duskZen = mix(vec3(0.09, 0.12, 0.32), vec3(0.14, 0.14, 0.20), stormT);
    vec3 duskHor = mix(vec3(0.95, 0.44, 0.18), vec3(0.32, 0.22, 0.20), stormT);

    vec3 nightZen = vec3(0.015, 0.025, 0.068);
    vec3 nightHor = mix(vec3(0.045, 0.065, 0.135), vec3(0.16, 0.12, 0.15), urbanG * 0.75);

    vec3 zen = mix(nightZen, dayZen, dayF);
    vec3 hor = mix(nightHor, dayHor, dayF);
    zen = mix(zen, duskZen, duskF * 0.75);
    hor = mix(hor, duskHor, duskF * 0.85);

    vec3 env = mix(hor, zen, pow(h, 0.55));

    // Warm sunlit Mie scattering or cool moonlight specular glint in reflected sky
    float sunDot = max(dot(R, L), 0.0);
    float sunVis = clamp(1.0 - overcast * 0.72 - rainInt * 0.88, 0.0, 1.0);
    vec3 keyGlowCol = mix(vec3(0.55, 0.68, 0.96), mix(vec3(1.0, 0.90, 0.74), vec3(1.25, 0.56, 0.24), duskF), dayF + duskF * 0.6);
    float keyStrength = mix(0.32, 1.0, dayF + duskF * 0.65);
    env += keyGlowCol * pow(sunDot, 5.0) * 0.34 * sunVis * keyStrength * (1.0 - h * 0.5);
    env += keyGlowCol * pow(sunDot, 64.0) * 0.95 * sunVis * keyStrength;

    // Animated procedural cloud reflection bands
    if (ry > 0.01) {
        vec2 cuv = R.xz / (ry + 0.24) * 1.45 + vec2(wTime * (0.018 + rainInt * 0.03), wTime * 0.008);
        float cl = fbm2(cuv);
        float cMask = smoothstep(mix(0.56, 0.24, overcast), mix(0.84, 0.58, overcast), cl) * smoothstep(0.01, 0.18, ry);
        vec3 cColDay   = mix(vec3(0.98, 0.98, 1.0), mix(vec3(0.68, 0.74, 0.82), vec3(0.22, 0.26, 0.33), stormT), clamp(mistT + stormT * 0.5, 0.0, 1.0));
        vec3 cColDusk  = vec3(0.96, 0.52, 0.30);
        vec3 cColNight = mix(vec3(0.06, 0.08, 0.14), vec3(0.18, 0.15, 0.18), urbanG);
        vec3 cCol = mix(mix(cColNight, cColDay, dayF), cColDusk, duskF * (1.0 - stormT * 0.7));
        env = mix(env, cCol, cMask * mix(0.42, 0.80, overcast));
    } else {
        vec3 gndDay   = mix(vec3(0.14, 0.17, 0.20), fogCol * 0.52, clamp(mistT * 0.7 + rainInt * 0.3, 0.0, 1.0));
        vec3 gndNight = mix(vec3(0.02, 0.03, 0.06), vec3(0.10, 0.08, 0.09), urbanG);
        vec3 gnd = mix(gndNight, gndDay, dayF + duskF * 0.4);
        env = mix(hor * 0.88, gnd, smoothstep(0.02, -0.28, ry));
    }
    return mix(env, fogCol, (1.0 - smoothstep(-0.04, mix(0.08, 0.32, max(fogDens, rainInt)), abs(ry))) * 0.45);
}

// Cubic filtering of the mirrored city: no square pixels, even on its blurred levels
vec3 smoothRefl(vec2 uv, float lod) {
    float l0 = floor(lod);
    vec3 r[2];
    for (int k = 0; k < 2; ++k) {
        float l = l0 + float(k);
        vec2 sz = vec2(textureSize(uRefl, int(l))), p = uv * sz - 0.5, f = fract(p);
        p -= f;
        vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0, w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3;
        vec2 a = w0 + w1, b = w2 + w3, ua = (p - 0.5 + w1 / a) / sz, ub = (p + 1.5 + w3 / b) / sz;
        r[k] = (textureLod(uRefl, vec2(ua.x, ua.y), l).rgb * a.x + textureLod(uRefl, vec2(ub.x, ua.y), l).rgb * b.x) * a.y
             + (textureLod(uRefl, vec2(ua.x, ub.y), l).rgb * a.x + textureLod(uRefl, vec2(ub.x, ub.y), l).rgb * b.x) * b.y;
        if (k == 0 && lod - l0 < 0.02) return r[0];
    }
    return mix(r[0], r[1], lod - l0);
}

// Funny paints that draw the whole body: flag, disco ball, cow, watermelon, cheese, zebra. P in metres, nose = +Z, left = +X
vec3 flagColor(float c, vec2 uv, vec2 size) { // uv from the top left corner of the flag, size in metres
    vec2  q = vec2(uv.x - 0.5, 0.5 - uv.y) * size;
    float s = min(size.x, size.y);
    vec3  white = vec3(0.92), red = vec3(0.80, 0.04, 0.08), blue = vec3(0.02, 0.10, 0.48), yellow = vec3(0.98, 0.74, 0.04), black = vec3(0.03);
    if (c < 0.5)  return uv.x < 0.333 ? blue : (uv.x < 0.667 ? white : red);
    if (c < 1.5)  return uv.x < 0.333 ? black : (uv.x < 0.667 ? yellow : red);
    if (c < 2.5)  { vec2 a = abs(q) / s; return max(a.x, a.y) < 0.32 && min(a.x, a.y) < 0.10 ? white : red; }
    if (c < 3.5)  return uv.y < 0.333 ? black : (uv.y < 0.667 ? red : yellow);
    if (c < 4.5)  return uv.x < 0.333 ? vec3(0.0, 0.42, 0.18) : (uv.x < 0.667 ? white : red);
    if (c < 5.5)  return abs(uv.y - 0.5) < 0.25 ? yellow : red;
    if (c < 6.5)  {
        vec2  a = abs(uv * 2.0 - 1.0), m = abs(q) / s;
        float d = abs(a.x - a.y), h = min(m.x, m.y);
        return h < 0.10 ? red : (h < 0.17 ? white : (d < 0.075 ? red : (d < 0.22 ? white : blue)));
    }
    if (c < 7.5)  return min(abs(uv.x - 0.36) * size.x, abs(q.y)) < 0.10 * s ? yellow : vec3(0.0, 0.26, 0.56);
    if (c < 8.5)  {
        if (uv.x < 0.42 && uv.y < 0.54) {
            vec2 g = uv * vec2(6.0 / 0.42, 5.0 / 0.54), f = (fract(g) - 0.5) * size * vec2(0.42 / 6.0, 0.54 / 5.0);
            return length(f) < 0.030 * s ? white : vec3(0.04, 0.09, 0.34);
        }
        return mod(floor(uv.y * 13.0), 2.0) < 0.5 ? red : white;
    }
    if (c < 9.5)  {
        if (abs(uv.x - 0.5) > 0.27) return red;
        vec2 p = vec2(abs(q.x), q.y + 0.04 * s) / s; // Maple leaf: one lobe up, two on each side, a stem
        bool leaf = p.x < 0.016 && p.y < 0.0 && p.y > -0.30;
        for (int k = 0; k < 3; ++k) {
            float a = k == 0 ? 0.0 : (k == 1 ? 0.92 : 1.72), len = k == 0 ? 0.40 : (k == 1 ? 0.37 : 0.24);
            float along = (p.x * sin(a) + p.y * cos(a)) / len, off = abs(p.x * cos(a) - p.y * sin(a));
            leaf = leaf || (along > -0.1 && off < 0.115 * min(0.55 + 1.1 * along, 2.3 * (1.0 - along)));
        }
        return leaf ? red : white;
    }
    if (c < 10.5) {
        vec2 a = abs(uv - 0.5); float r = length(q) / s;
        if (r < 0.21) return abs(length(q / s - vec2(-0.05, -0.32)) - 0.36) < 0.022 ? white : blue;
        return a.x / 0.44 + a.y / 0.42 < 1.0 ? yellow : vec3(0.0, 0.42, 0.16);
    }
    return length(q) < 0.30 * s ? red : white;
}

vec3 funnyPaint(float fin, float land, vec2 tops, vec3 P, vec3 nl, vec3 N, vec3 V, float ps, float pw, float t, inout vec3 glow) {
    vec2 pq = nl.y > 0.6 ? P.zx : (nl.x > 0.5 ? P.zy : P.xy);
    if (fin < 8.5) {
        // Same left edge (+X) on the bonnet, roof, grille and tail: the colours carry on from one panel to the next.
        // Upright stripes (France, Belgium, Italy) go down the sides too, like a cloth laid over the car
        float u = 0.5 - P.x / 1.9, low = uCarLines.z - 0.12;
        if (land < 1.5 || (land > 3.5 && land < 4.5)) return flagColor(land, vec2(u, 0.5), vec2(1.9, 1.0));
        if (nl.y > 0.6) return P.z > 0.6 ? flagColor(land, vec2(u, (2.3 - P.z) / 1.7), vec2(1.9, 1.7)) : flagColor(land, vec2(u, (0.6 - P.z) / 2.9), vec2(1.9, 2.9));
        if (nl.x > 0.5) { float h = tops.x - low; return flagColor(land, vec2(0.5 - sign(P.x) * P.z / 4.6, (tops.x - P.y) / h), vec2(4.6, h)); }
        float top = P.z > 0.0 ? 1.15 : tops.y;
        return flagColor(land, vec2(u, (top - P.y) / (top - low)), vec2(1.9, top - low));
    }
    if (fin < 9.5) { // Disco ball: each tile is a small mirror turned its own way
        vec2  c = pq * 11.0, id = floor(c), f = abs(fract(c) - 0.5);
        float h = hash21(id + floor(ps)), h2 = hash21(id * 1.7 + 5.3);
        vec3  R = reflect(-V, normalize(N + 0.55 * (vec3(h, h2, hash21(id + 9.1)) - 0.5)));
        float far = smoothstep(0.03, 0.10, pw);
        float sky = smoothstep(-0.3, 0.9, R.y);
        vec3  lamp = 0.5 + 0.5 * cos(6.2832 * (h * 0.9 + t * 0.10 + 0.35 * R.x + vec3(0.0, 0.33, 0.67)));
        float spot = pow(max(0.0, sin(5.0 * R.x + 4.0 * R.z + t * 1.6 + h * 6.28)), 10.0);
        float tile = 1.0 - smoothstep(0.42, 0.47, max(f.x, f.y)) * (1.0 - far);
        glow = lamp * mix(spot * 1.55, 0.22, far) * tile;
        return mix(vec3(0.16, 0.17, 0.21), vec3(0.80, 0.84, 0.92), sky) * mix(vec3(1.0), 0.45 + lamp, 0.45) * mix(0.10, 1.0, tile);
    }
    if (fin < 10.5) { // Cow
        float n = fbm2(pq * 1.35 + ps + (nl.y > 0.6 ? 0.0 : 7.0));
        return mix(vec3(0.90, 0.89, 0.86), vec3(0.030, 0.026, 0.026), smoothstep(0.515 - pw, 0.525 + pw, n));
    }
    if (fin < 11.5) { // Watermelon: striped skin, red flesh and seeds at both ends
        if (nl.y < 0.6 && nl.x < 0.5) {
            vec2 c = P.xy * vec2(7.0, 6.0) + vec2(0.5 * mod(floor(P.y * 6.0), 2.0), 0.0), f = (fract(c) - 0.5) * vec2(1.0, 0.7);
            float seed = 1.0 - smoothstep(0.10, 0.13, length(f + 0.10 * (hash21(floor(c)) - 0.5)));
            return mix(vec3(0.80, 0.07, 0.10), vec3(0.04, 0.02, 0.02), seed);
        }
        float lane = (nl.y > 0.6 ? P.x : P.y * 1.15 + 3.0) * 2.7 + 0.42 * noise2D(vec2(P.z * 2.4 + ps, P.x + P.y)) + 0.16 * noise2D(vec2(P.z * 9.0, P.y * 3.0));
        float band = abs(fract(lane) - 0.5);
        return mix(vec3(0.020, 0.115, 0.030), vec3(0.24, 0.52, 0.12) * (0.85 + 0.3 * noise2D(pq * 13.0)), smoothstep(0.20, 0.28, band));
    }
    if (fin < 12.5) { // Cheese: round holes with their lit lower edge
        vec3 col = vec3(0.94, 0.66, 0.13) * (0.93 + 0.12 * noise2D(pq * 5.0));
        for (int k = 0; k < 2; ++k) {
            vec2  c = pq * (k == 0 ? 2.1 : 4.6) + ps + float(k) * 4.7, id = floor(c);
            float h = hash21(id + float(k) * 3.0), r = 0.16 + 0.20 * h;
            vec2  d = fract(c) - (0.38 + 0.24 * vec2(h, hash21(id + 8.2)));
            float in1 = (1.0 - smoothstep(r - 0.03, r, length(d))) * step(0.30, h);
            col = mix(col, mix(vec3(0.42, 0.21, 0.02), vec3(0.76, 0.46, 0.07), smoothstep(-r, r, -d.y)), in1);
        }
        return col;
    }
    float bend = noise2D(vec2(P.z * 1.1 + ps, P.y * 1.3 + abs(P.x))) * 1.9 + noise2D(pq * 3.1 + ps) * 0.55; // Zebra
    float w = sin((P.z * 1.55 + (nl.y > 0.6 ? abs(P.x) * 0.9 : (1.0 - P.y) * 0.45) + bend * 0.55) * 6.2832);
    return mix(vec3(0.90, 0.89, 0.86), vec3(0.028), smoothstep(-0.05 - pw * 6.0, 0.05 + pw * 6.0, w));
}
void main() {
    // Leaves cut out of their cards: twigs of a tree, or the leaflets of a palm frond
    bool leafCard = (uRenderFlags.z < 0.5 && uRenderFlags.w > 0.2 && uRenderFlags.w < 0.5 && fragTexCoord.x > 9.5);
    vec3 leafTint = vec3(1.0);
    if (leafCard && textureSize(uLeaves, 0).x > 8) {
        bool  frond = fragTexCoord.x > 19.5, pink = fragColor.r > fragColor.g * 1.35 && fragColor.b > fragColor.g * 1.10;
        float id = floor(fragTexCoord.x);
        vec2  q  = vec2(fract(fragTexCoord.x), clamp(fragTexCoord.y, 0.0, 1.0)), rq = frond ? vec2(fragTexCoord.x * 3.0, fragTexCoord.y) : fragTexCoord;
        vec2  cell = frond ? vec2(0.0, 1.0) : (pink ? vec2(1.0, 1.0) : vec2(mod(id, 2.0), 0.0));
        if (frond) q.x = fract(q.x * 3.0);
        q = vec2(q.x, 1.0 - q.y);
        vec4  lf  = textureGrad(uLeaves, (cell + clamp(q, 0.006, 0.994)) * 0.5, dFdx(rq) * 0.5, dFdy(rq) * vec2(0.5, -0.5));
        // The blurred levels lose the gaps: the cut follows, so that the crown keeps its density far away
        float lod = 0.5 * log2(max(max(dot(dFdx(rq), dFdx(rq)), dot(dFdy(rq), dFdy(rq))) * 262144.0, 1.0));
        if (lf.a < mix(0.45, 0.24, clamp(lod / 5.0, 0.0, 1.0))) discard;
        leafTint = lf.rgb * 2.0;
    } else if (leafCard) {
        if (fragTexCoord.x > 19.5) {
            float u = fragTexCoord.x - 20.0, v = fragTexCoord.y;
            float leaflet = abs(fract(u * 30.0 - v * 2.6) - 0.5);
            if (v > 0.05 && leaflet > 0.40 - 0.27 * v) discard;
        } else {
            vec2  q = fract(fragTexCoord) * 2.0 - 1.0;
            float id = floor(fragTexCoord.x), keep = 0.0;
            if (abs(q.x) < 0.035 && q.y < 0.5) keep = 1.0;             // Twig
            for (int i = 0; i < 7; ++i) {
                float a = float(i) * 0.9 + id * 1.7, side = (i & 1) == 0 ? 1.0 : -1.0;
                vec2  c = vec2(side * 0.42, -0.72 + float(i) * 0.24 + 0.05 * sin(a));
                float ang = side * (0.55 + 0.25 * sin(a * 2.3));
                vec2  p = q - c;
                p = vec2(cos(ang) * p.x + sin(ang) * p.y, -sin(ang) * p.x + cos(ang) * p.y);
                keep = max(keep, step(length(p * vec2(2.3, 5.0 + 1.5 * abs(p.x))), 1.0));
            }
            if (keep < 0.5) discard;
        }
    }
    if (uSlice.z > 0.5 && (fragLocalPos.y < uSlice.x || fragLocalPos.y > uSlice.y || dot(fragWorldPos, uClip.xyz) < uClip.w)) discard;
    float biteEdge = 0.0;
    if (uBite.w > 0.0) {
        vec2  bc = abs(fragLocalPos.xz - uBite.xz);
        float bn = 2.2 * noise2D(fragLocalPos.xz * 0.55 + fragLocalPos.y * 0.31) + 0.7 * noise2D(fragLocalPos.xy * 1.9 + fragLocalPos.z);
        float bd = min(uBite.w + 1.4 - bn - max(bc.x, bc.y), fragLocalPos.y - uBite.y - 1.4 + bn * 0.9);
        if (bd > 0.0) discard;
        biteEdge = smoothstep(-0.9, -0.1, bd);
    }
    if (uShadow.x > 0.5) { finalColor = vec4(1.0); return; } // Shadow map: only the depth matters
    for (int i = 0; i < uOccN; ++i) { vec3 rc = fragWorldPos - uOccC[i].xyz; if (dot(rc, rc) <= 170.0) { gNearCar = true; break; } }
    vec4 texel = texture(texture0, fragTexCoord);
    vec4 base  = texel * colDiffuse * fragColor;
    base.rgb *= leafTint;
    if (base.a < 0.05) discard;

    float wetness   = uWeather.x;
    float fogDens   = uWeather.y;
    float rainInt   = uWeather.z;
    float overcast  = uWeather.w;
    float snowInt   = uSnow.x;
    float snowAcc   = uSnow.y;
    float snowT     = clamp(snowInt * 0.90 + snowAcc * 0.40, 0.0, 1.0);
    float wTime     = uWeatherExtra.x;
    float roadMask  = uWeatherExtra.y;
    float isRally   = uWeatherExtra.z;
    float lightFac  = uWeatherExtra.w;
    bool  realMode  = (uRenderFlags.x > 0.5);
    float carGloss  = uRenderFlags.y;
    float matMode   = uRenderFlags.z; // 0=std, 1=buildings, 2=emissive, 3=water
    float retroRefl = uRenderFlags.w;
    // Painted road lines (white sideline / lane dashes) detected from the asphalt texel brightness
    float paintMask = 0.0;
    if (roadMask > 0.01) {
        float texMax = max(texel.r, max(texel.g, texel.b));
        paintMask = smoothstep(0.45, 0.72, texMax);
    }

    float dayF      = uDayNight.x;
    float duskF     = uDayNight.y;
    float nightF    = uDayNight.z;
    float urbanGlow = uDayNight.w;
    bool  wornMetal = (matMode < 0.5 && retroRefl > 0.52 && retroRefl < 0.62);
    if (wornMetal) { // Painted steel left outside: chips, rust running down, dust
        retroRefl = 0.0;
        vec3  wp = fragLocalPos;
        float n1 = fbm2(wp.xy * 3.1 + wp.z * 2.3), n2 = fbm2(wp.zy * vec2(9.0, 1.6) + wp.x * 6.0), n3 = noise2D(wp.xz * 26.0 + wp.y * 17.0);
        float rust = smoothstep(0.60, 0.74, n1 * 0.75 + n3 * 0.28), run = smoothstep(0.58, 0.80, n2) * 0.45;
        base.rgb *= 0.80 + 0.28 * n1;
        base.rgb = mix(base.rgb, vec3(0.27, 0.13, 0.07) * (0.6 + 0.7 * n3), max(rust * 0.85, run));
        base.rgb = mix(base.rgb, vec3(0.30, 0.27, 0.23), 0.22 * smoothstep(0.9, 0.0, wp.y));
        carGloss *= 1.0 - 0.85 * max(rust, run);
    }
    float artifOn   = clamp(nightF * 1.15 + duskF * 0.62, 0.0, 1.0);

    vec3 N = normalize(fragNormal);
    vec3 L = normalize(uLightDir);
    vec3 toCam = uCamPos - fragWorldPos;
    float dist = length(toCam);
    vec3 V = toCam / max(dist, 1e-4);

    // Deathmatch city: asphalt / paving (mode 7) and concrete facades (mode 8), textured by formula only
    bool cityGround = (matMode > 6.5 && matMode < 7.5);
    vec3  farLight = vec3(0.0); float farGlass = 0.0;
    bool cityFacade = (matMode > 7.5 && matMode < 8.5);
    bool  adv   = (uReal.x > 0.5);
    float rough = 0.62, relH = 0.5;
    vec3  Ng    = N;                    // Normal without relief
    bool  prop  = (matMode < 0.5 && retroRefl > 0.2 && retroRefl < 0.5);
    bool  wall  = cityFacade && abs(fragNormal.y) < 0.4;
    bool  paneArea = wall && fragColor.a < 0.9;
    if (adv && (cityGround || cityFacade || prop || (matMode < 0.5 && carGloss < 0.05)) && !paneArea && !leafCard) {
        // Relief textures: position on the surface, small parallax close to the camera, then normal and albedo
        float gK = cityGround ? min(floor(fragTexCoord.x + 0.5), 4.0) : 4.0;
        float layer, size = 3.0, depthP = 0.0, bump = 1.0;
        if (cityGround) {
            layer = gK; rough = 0.90;
            if (gK < 0.5)      { size = 3.2; depthP = 0.018; rough = 0.86; }
            else if (gK < 1.5) { size = 4.8; depthP = 0.030; rough = 0.74; }
            else if (gK < 2.5) { size = 5.0; depthP = 0.055; rough = 0.95; }
            else if (gK < 3.5) { size = 3.0; depthP = 0.050; rough = 0.92; }
            else               { size = 4.0; depthP = 0.012; rough = 0.82; }
        } else if (cityFacade) {
            layer = (uReal.z < 0.5) ? 7.0 : ((uReal.z < 1.5) ? 5.0 : 6.0);
            size  = (uReal.z < 0.5) ? 7.2 : ((uReal.z < 1.5) ? 3.4 : 4.0);
            rough = (uReal.z < 0.5) ? 0.48 : ((uReal.z < 1.5) ? 0.84 : 0.42);
            if (abs(fragNormal.y) > 0.6) { layer = 4.0; size = 4.0; rough = 0.88; }
        } else { layer = 4.0; size = 1.6; bump = 0.55; rough = 0.66; }
        vec3 T, B; vec2 uvM;
        if (abs(N.y) > 0.6) { T = vec3(1.0, 0.0, 0.0); B = vec3(0.0, 0.0, 1.0); uvM = cityFacade ? fragLocalPos.xz : fragWorldPos.xz; }
        else {
            T = normalize(cross(vec3(0.0, 1.0, 0.0), N)); B = vec3(0.0, 1.0, 0.0);
            uvM = cityFacade ? vec2((abs(fragNormal.x) > abs(fragNormal.z)) ? fragLocalPos.z : fragLocalPos.x, fragLocalPos.y) : vec2(dot(fragWorldPos, T), fragWorldPos.y);
        }
        bool photoL = textureLod(uPhoto, vec3(0.5, 0.5, layer), 9.0).a > 0.02;
        if (photoL) size = layer < 0.5 ? 4.6 : (layer < 1.5 ? 3.6 : (layer < 2.5 ? 3.0 : (layer < 3.5 ? 2.6 : (layer < 4.5 ? 2.6 : (layer < 5.5 ? 3.6 : (layer < 6.5 ? 2.2 : 4.8))))));
        uvM /= size;
        float nearF = 1.0 - smoothstep(18.0, 34.0, dist);
        if (depthP > 0.0 && nearF > 0.0 && realMode && uReal.w < 0.5) {
            vec3 vt = vec3(dot(V, T), dot(V, B), max(dot(V, N), 0.18));
            vec2 stepUv = -vt.xy / vt.z * depthP / size / 7.0 * nearF;
            float hr = 1.0;
            vec2 dxU = dFdx(uvM), dyU = dFdy(uvM);
            for (int i = 0; i < 7; ++i) {
                if (textureGrad(uMatH, vec3(uvM, layer), dxU, dyU).r >= hr) break;
                uvM += stepUv; hr -= 1.0 / 7.0;
            }
        }
        vec4 mt = vec4(texture(uMatTex, vec3(uvM, layer)).rgb, texture(uMatH, vec3(uvM, layer)).r);
        vec2 nT = mt.rg * 2.0 - 1.0;
        vec4 pht = vec4(0.5);
        if (photoL) {
            pht = texture(uPhoto, vec3(uvM, layer));
            if (layer < 0.5 || layer > 1.5) { // The same photo, turned and shifted, takes over by patches: no visible repetition
                vec2 uv2 = vec2(uvM.y, -uvM.x) * 0.83 + vec2(0.37, 0.61);
                float w = smoothstep(0.38, 0.62, noise2D(uvM * 0.55 + layer * 7.0));
                vec4 m2 = vec4(texture(uMatTex, vec3(uv2, layer)).rgb, texture(uMatH, vec3(uv2, layer)).r);
                nT = mix(nT, vec2(-(m2.g * 2.0 - 1.0), m2.r * 2.0 - 1.0), w);
                mt = mix(mt, m2, w);
                pht = mix(pht, texture(uPhoto, vec3(uv2, layer)), w);
            }
            bump *= 0.9;
        }
        relH = mt.a;
        vec2 nb = nT * bump * (cityGround ? (1.0 - 0.75 * uWeather.x) : 1.0);
        N = normalize(N * max(sqrt(1.0 - min(dot(nb, nb), 0.9)), 0.3) + T * nb.x + B * nb.y);
        float detail = cityGround ? 1.0 : (cityFacade ? 0.85 : 0.35);
        base.rgb *= mix(vec3(1.0), photoL ? pht.rgb * 2.0 : vec3(mt.b * 2.0), photoL ? max(detail, 0.7) : detail);
        if (photoL && cityGround) {
            // The light grey of the game was chosen for the computed textures: closer to the measured albedo of the photos
            if (layer < 0.5) base.rgb = mix(base.rgb, vec3(dot(base.rgb, vec3(0.333))) * vec3(1.03, 1.0, 0.95), 0.75 * (1.0 - smoothstep(0.45, 0.66, max(fragColor.r, max(fragColor.g, fragColor.b))))) * mix(1.0, 0.70, dayF * (1.0 - smoothstep(0.45, 0.66, max(fragColor.r, max(fragColor.g, fragColor.b)))));
            if (layer > 0.5 && layer < 1.5 && uReal.z != 1.0) base.rgb = mix(base.rgb, vec3(dot(base.rgb, vec3(0.333))) * vec3(1.04, 1.0, 0.95), 0.72); // Stone, not blue slabs
            if (layer > 0.5 && layer < 1.5) base.rgb *= mix(1.0, 0.74, dayF) * pow(max(pht.rgb * 2.0, vec3(0.05)), vec3(1.3));
            if (layer > 0.5 && layer < 1.5) { // Joints of the slabs, readable from the driving seat, and one shade per slab
                float row = floor(uvM.y * 6.0), sx = uvM.x * 3.0 + (mod(row, 2.0) < 0.5 ? 0.5 : 0.0);
                vec2  jd = vec2(0.5 - abs(fract(sx) - 0.5), 0.5 - abs(fract(uvM.y * 6.0) - 0.5)) * vec2(1.2, 0.6); // Metres
                float jw = max(0.007, 0.7 * max(fwidth(uvM.x), fwidth(uvM.y)) * size);
                float far1 = 1.0 - smoothstep(30.0, 80.0, dist);
                base.rgb *= 1.0 - 0.62 * far1 * min(1.0, 0.014 / jw) * (1.0 - smoothstep(jw * 0.5, jw * 1.3, min(jd.x, jd.y)));
                base.rgb *= mix(1.0, 0.86 + 0.24 * hash21(vec2(floor(sx), row) + 3.7), far1);
            }
        }
        if (cityFacade && uReal.z != 1.0 && abs(fragNormal.y) < 0.4) { // Rain streaks and soot of an old city
            float run  = noise2D(vec2(uvM.x * size * 2.3, uvM.y * size * 0.11)) * 0.6 + noise2D(vec2(uvM.x * size * 7.0, uvM.y * size * 0.25)) * 0.4;
            float soot = smoothstep(0.42, 0.85, run) * (uReal.z > 1.5 ? 0.62 : 0.45);
            base.rgb *= 1.0 - soot;
            base.rgb *= mix(0.72, 1.0, smoothstep(0.0, 7.0, fragLocalPos.y));
        }
        // Large scale variations hide the repetition
        base.rgb *= 0.88 + 0.24 * fbm2((abs(Ng.y) > 0.6 ? fragWorldPos.xz : vec2(fragWorldPos.x + fragWorldPos.z, fragWorldPos.y)) * 0.21);
        rough = photoL ? clamp(pht.a, 0.05, 1.0) : clamp(rough + (0.5 - relH) * 0.22, 0.05, 1.0);
        if (prop && base.g > base.r * 1.12 && base.g > base.b * 1.12) rough = 0.55;
    }
    if (cityGround) {
        // The texture coordinates carry the material (0 asphalt, 1 paving, 2 sand, 3 grass, 4 concrete) and the height above the street
        float gKind = floor(fragTexCoord.x + 0.5);
        paintMask = smoothstep(0.45, 0.66, max(fragColor.r, max(fragColor.g, fragColor.b))) * (1.0 - step(0.5, gKind));
        if (gKind > 1.5) roadMask = 0.0;
        if (gKind > 4.5) { // Distant buildings: floors, panes that mirror the sky, lights at night
            if (abs(fragNormal.y) < 0.4) {
                float uF = dot(fragWorldPos.xz, normalize(vec2(-fragNormal.z, fragNormal.x) + vec2(1e-5))), sty = hash21(floor(fragColor.rg * 255.0 + 0.5) + 3.0);
                vec2  cs = sty > 0.6 ? vec2(1.9, 3.5) : vec2(3.2, 3.2), fq = vec2(uF, fragTexCoord.y) / cs, ff = fract(fq), fwF = max(fwidth(fq), vec2(1e-4));
                vec4  op = sty > 0.6 ? vec4(0.05, 0.22, 0.95, 0.95) : vec4(0.22, 0.24, 0.78, 0.80);
                vec2  wF = smoothstep(op.xy - fwF, op.xy + fwF, ff) * (1.0 - smoothstep(op.zw - fwF, op.zw + fwF, ff));
                float lodF = smoothstep(0.35, 0.9, max(fwF.x, fwF.y)), wm = mix(wF.x * wF.y, (op.z - op.x) * (op.w - op.y), lodF);
                float litF = mix(step(0.62, hash21(floor(sty > 0.6 ? vec2(fq.x / 4.0, fq.y) : fq) + 1.3)), 0.38, lodF), hF = hash21(floor(fq) + 8.8);
                farGlass = wm;
                farLight = wm * litF * mix(vec3(1.0, 0.70, 0.40), hF > 0.7 ? vec3(0.62, 0.82, 1.0) : vec3(1.0, 0.86, 0.62), 1.0 - 0.5 * lodF) * (0.45 + 0.55 * hF) * 0.62 * artifOn * urbanGlow;
                base.rgb *= (0.86 + 0.18 * hash21(vec2(floor(fq.y / 4.0), sty))) * mix(1.0, 0.82, 1.0 - dayF);
                base.rgb = mix(base.rgb, vec3(0.05, 0.065, 0.085), wm);
                rough = mix(rough, 0.12, wm);
            } else base.rgb *= 0.6;
        }
        vec2 gp = fragWorldPos.xz;
        if (adv) {
            if (gKind > 1.5 && gKind < 2.5) {
                float wetS = smoothstep(-0.15, -0.75, fragTexCoord.y);
                base.rgb *= mix(vec3(1.0), vec3(0.56, 0.50, 0.44), wetS); rough = mix(rough, 0.25, wetS);
            } else if (gKind < 0.5 && fragNormal.y > 0.7) {
                float track = fbm2(gp * vec2(0.05, 0.05));
                base.rgb *= mix(1.30, 1.0, uDayNight.x) * (0.80 + 0.36 * track);
                if (hash21(floor(gp / vec2(9.0, 13.0))) > 0.88) { base.rgb *= 0.72; rough -= 0.10; }   // Tar repairs
                base.rgb *= mix(1.0, 0.42 + 0.62 * smoothstep(0.25, 0.62, relH + 0.25 * noise2D(gp * 1.3)), paintMask); // Paint worn down to the stones
                rough = mix(rough, 0.55, paintMask * 0.7);
                float gF = 1.0 - smoothstep(30.0, 60.0, dist);
                vec2  mc = floor(gp / vec2(19.0, 23.0)), mo = (mc + 0.25 + 0.5 * vec2(hash21(mc + 5.3), hash21(mc + 9.7))) * vec2(19.0, 23.0);
                if (gF > 0.01 && hash21(mc + 1.9) > 0.35) { // Manhole covers: cast iron, worn on the top of its pattern
                    vec2  md = gp - mo; float mr = length(md), aaM = max(fwidth(gp.x) + fwidth(gp.y), 0.004);
                    float iron = 1.0 - smoothstep(0.36 - aaM, 0.36 + aaM, mr), rimG = 1.0 - smoothstep(0.012, 0.012 + aaM * 1.5, abs(mr - 0.33));
                    vec2  mq = abs(fract(md * 11.0) - 0.5); float lug = smoothstep(0.34, 0.26, max(mq.x, mq.y)) * step(mr, 0.30) * (1.0 - smoothstep(0.02, 0.06, aaM));
                    float seat = (1.0 - smoothstep(0.47 - aaM, 0.47 + aaM, mr)) * (1.0 - iron);
                    base.rgb = mix(base.rgb, base.rgb * 0.62, seat * gF);
                    base.rgb = mix(base.rgb, vec3(0.105, 0.098, 0.092) * (0.75 + 0.9 * lug) * (1.0 - 0.7 * rimG) * (0.8 + 0.4 * noise2D(gp * 9.0)), iron * gF);
                    rough = mix(rough, 0.42, iron * gF); paintMask *= 1.0 - iron;
                    N = normalize(mix(N, normalize(Ng + vec3(sign(md.x) * mq.x, 0.0, sign(md.y) * mq.y) * 0.16 * step(mr, 0.30)), iron * gF * (1.0 - smoothstep(6.0, 14.0, dist))));
                }
            } else if (gKind < 1.5) base.rgb *= mix(1.30, 1.0, uDayNight.x);
        } else if (gKind > 1.5 && gKind < 2.5) {
            float dune = sin(gp.x * 1.9 + 3.0 * noise2D(gp * 0.35)) * 0.5 + 0.5;
            base.rgb *= (0.84 + 0.26 * fbm2(gp * 0.12)) * (0.94 + 0.08 * dune * (1.0 - smoothstep(30.0, 90.0, dist)));
            base.rgb *= mix(vec3(1.0), vec3(0.62, 0.58, 0.52), smoothstep(-0.15, -0.75, fragTexCoord.y)); // Wet sand
        } else if (gKind > 2.5 && gKind < 3.5) {
            float tuft = noise2D(gp * 5.0) * (1.0 - smoothstep(25.0, 80.0, dist));
            base.rgb *= (0.62 + 0.75 * fbm2(gp * 0.16)) * (0.80 + 0.40 * tuft);
        } else if (gKind > 3.5) {
            base.rgb *= 0.82 + 0.34 * fbm2(vec2(gp.x + gp.y, fragTexCoord.y * 0.5) * 0.30);
        } else if (fragNormal.y > 0.7) {
            float gFade = 1.0 - smoothstep(60.0, 170.0, dist);
            float worn  = fbm2(gp * 0.055);
            base.rgb *= (0.74 + 0.52 * worn) * mix(1.35, 1.0, uDayNight.x);
            if (gKind > 0.5) {
                vec2  tc    = abs(fract(gp / 3.0) - 0.5);
                float joint = smoothstep(0.474, 0.494, max(tc.x, tc.y));
                base.rgb *= mix(1.0, (0.86 + 0.28 * hash21(floor(gp / 3.0))) * (1.0 - 0.45 * joint), gFade);
            } else {
                float seamA = 1.0 - smoothstep(0.02, 0.05, abs(fract(gp.x / 9.0) - 0.5) * 0.9 + noise2D(gp * 1.7) * 0.03);
                base.rgb *= 1.0 - 0.22 * seamA * gFade * smoothstep(0.40, 0.60, worn);
                base.rgb *= mix(1.0, 0.88 + 0.24 * hash21(floor(gp * 14.0)), gFade * (1.0 - smoothstep(12.0, 34.0, dist))); // Gravel grain
                if (hash21(floor(gp / vec2(9.0, 13.0))) > 0.84) base.rgb *= 0.80;                     // Tar repairs
                base.rgb *= mix(1.0, 0.26 + 0.46 * noise2D(gp * 2.6) + 0.30 * uDayNight.x, paintMask); // Worn paint
            }
        }
    } else if (wall && !(adv && !paneArea)) {
        float fu = (abs(fragNormal.x) > abs(fragNormal.z)) ? fragWorldPos.z : fragWorldPos.x;
        float fy = abs(fragWorldPos.y);
        fu = (abs(fragNormal.x) > abs(fragNormal.z)) ? fragLocalPos.z : fragLocalPos.x;
        fy = abs(fragLocalPos.y);
        vec2  pc = vec2(fu / 4.2, fy / 3.6);
        vec2  pf = abs(fract(pc) - 0.5);
        float seam  = max(smoothstep(0.462, 0.490, pf.x), smoothstep(0.450, 0.485, pf.y));
        float fFade = 1.0 - smoothstep(50.0, 150.0, dist);
        base.rgb *= mix(1.0, (0.90 + 0.18 * hash21(floor(pc))) * (1.0 - 0.30 * seam), fFade);
        base.rgb *= 0.78 + 0.40 * noise2D(vec2(fu * 0.9, fy * 0.06));                                  // Rain streaks
    }

    // Car paint: pattern, panel gaps and dirt, all computed in the space of the car
    if (wall && adv) {
        // Run-off below the ledges and dust near the ground
        float fuS = (abs(fragNormal.x) > abs(fragNormal.z)) ? fragLocalPos.z : fragLocalPos.x;
        float streak = noise2D(vec2(fuS * 1.7, abs(fragLocalPos.y) * 0.05)) * noise2D(vec2(fuS * 6.3, abs(fragLocalPos.y) * 0.11));
        base.rgb *= 1.0 - mix(0.30, 0.13, dayF) * smoothstep(0.25, 0.70, streak);
        base.rgb *= mix(0.74, 1.0, smoothstep(0.0, 2.2, abs(fragLocalPos.y) + 0.8 * noise2D(vec2(fuS * 0.8, 1.0))));
    }
    // Damaged walls: soot, holes that show the broken masonry, cracks around them
    float holeIn = 0.0, paneOut = 0.0;
    if (cityFacade && (uHoleN > 0 || uFacade.x > 0.0)) {
        vec3  P  = fragLocalPos, fn = abs(cross(dFdx(P), dFdy(P)));
        bool  sx = fn.x > fn.z;
        float hu = sx ? P.z : P.x, side = sx ? (P.x > 0.0 ? 0.0 : 1.0) : (P.z > 0.0 ? 2.0 : 3.0);
        float edge = 0.0, crack = 0.0;
        if (wall) for (int i = 0; i < uHoleN; ++i) {
            vec4 h = uHoles[i];
            if (abs(h.z - side) > 0.5) continue;
            vec2  dq = vec2(hu, P.y) - h.xy;
            float d  = length(dq);
            if (d > h.w * 3.0 + 1.0) continue;
            float rn = h.w * (0.62 + 0.50 * noise2D(vec2(hu, P.y) * 1.7 / max(h.w, 0.6) + h.xy) + 0.22 * noise2D(vec2(hu, P.y) * 6.0));
            holeIn  = max(holeIn, 1.0 - smoothstep(rn - 0.07, rn, d));
            edge    = max(edge, 1.0 - smoothstep(rn, rn * 1.25 + 0.22, d));
            paneOut = max(paneOut, 1.0 - step(h.w * 1.5 + 0.7, d));
            float a = atan(dq.y, dq.x) * 2.5 + 1.3 * noise2D(dq * 1.6 + h.xy);
            crack = max(crack, (1.0 - smoothstep(0.0, 0.05 + 0.02 / max(d, 0.3), abs(fract(a) - 0.5))) * (1.0 - smoothstep(rn, h.w * 2.4 + 0.5, d)));
        }
        float soot = fbm2(vec2(hu * 0.16 + side * 7.0, P.y * 0.10));
        base.rgb *= 1.0 - uFacade.x * 0.72 * smoothstep(0.62 - 0.40 * uFacade.x, 0.80, soot);
        base.rgb *= 1.0 - 0.55 * crack;
        vec3 raw = vec3(0.40, 0.37, 0.34) * (0.65 + 0.6 * noise2D(vec2(hu, P.y) * 7.0));
        base.rgb = mix(base.rgb, raw, max(edge, biteEdge) * 0.85);
        // Inside: dark room, bricks and steel bars
        vec2  bq  = vec2(hu * 1.6 + 0.5 * mod(floor(P.y * 3.4), 2.0), P.y * 3.4);
        float bar = max(1.0 - smoothstep(0.03, 0.06, abs(fract(hu * 1.35) - 0.5)), 1.0 - smoothstep(0.03, 0.06, abs(fract(P.y * 1.1) - 0.5)));
        vec3  deepC = vec3(0.075, 0.055, 0.045) * (0.5 + 0.9 * hash21(floor(bq))) * (1.0 - 0.6 * step(0.86, max(fract(bq.x), fract(bq.y))));
        deepC = mix(deepC, vec3(0.20, 0.11, 0.07), bar * 0.8);
        base.rgb = mix(base.rgb, deepC, holeIn);
    }
    bool carPaint = (matMode > 8.5);
    vec3 paintGlow = vec3(0.0);
    if (carPaint) {
        vec3 P  = fragLocalPos;
        vec3 nl = abs(normalize(cross(dFdx(P), dFdy(P)) + vec3(1e-7)));
        float ps = uCarPaint.y, pat = uCarPaint.x;
        float ax = abs(P.x), aa = max(0.006, fwidth(P.z) + fwidth(P.y));
        float m2 = 0.0, m3 = 0.0;
        if (pat > 0.5 && pat < 1.5) {
            float top = 1.0 - smoothstep(0.72, 0.82, nl.x);
            m2 = smoothstep(0.09 - aa, 0.09 + aa, ax) * (1.0 - smoothstep(0.32 - aa, 0.32 + aa, ax)) * top;
            m3 = smoothstep(0.355 - aa, 0.355 + aa, ax) * (1.0 - smoothstep(0.385 - aa, 0.385 + aa, ax)) * top;
        } else if (pat > 1.5 && pat < 2.5) {
            float zig = abs(fract(P.z * 0.42 + ps) - 0.5) * 0.62;
            float s = P.y - 0.50 - zig;
            m2 = 1.0 - smoothstep(0.095 - aa, 0.095 + aa, abs(s));
            m3 = (1.0 - smoothstep(0.130 - aa, 0.130 + aa, abs(s))) - m2;
        } else if (pat > 2.5 && pat < 3.5) {
            float s = P.y - 0.70 - 0.07 * sin(P.z * 1.3 + ps);
            m2 = 1.0 - smoothstep(-aa, aa, s);
            m3 = 1.0 - smoothstep(0.022, 0.022 + aa, abs(s - 0.030));
        } else if (pat > 3.5 && pat < 4.5) {
            vec2 q = vec2(P.z * 1.25 + P.y * 0.7, P.x * 1.35 + P.y * 1.1) + ps;
            m2 = smoothstep(0.50, 0.50 + aa * 2.0, fbm2(q * 1.5));
            m3 = smoothstep(0.60, 0.60 + aa * 2.0, fbm2(q * 1.9 + 17.3));
        } else if (pat > 4.5 && pat < 5.5) {
            float lane = (nl.y > 0.6) ? P.x : P.y * 1.3 + 3.0;
            float tongue = noise2D(vec2(lane * 7.5 + ps, P.z * 0.55 + ps)) * 1.7 + noise2D(vec2(lane * 15.0, P.z * 1.4 + ps)) * 0.45;
            float s = P.z - 1.75 + tongue;
            m2 = smoothstep(-aa, aa, s);
            m3 = smoothstep(0.24 - aa, 0.24 + aa, s);
        } else if (pat > 5.5 && pat < 6.5) {
            float s = fract((P.z + ax * 0.9 - P.y * 0.55) * 1.05 + ps);
            float zone = max(smoothstep(0.55, 0.60, P.z), 1.0 - smoothstep(-1.15, -1.10, P.z));
            m2 = smoothstep(0.5 - aa, 0.5 + aa, s) * (1.0 - smoothstep(1.0 - aa, 1.0, s)) * zone;
        } else if (pat > 6.5 && pat < 7.5) {
            vec3 b = floor(P * 7.5) / 7.5;
            vec2 q = vec2(b.z * 1.1 + b.y * 0.8, b.x * 1.3 + b.y) + ps;
            m2 = step(0.51, fbm2(q * 1.6));
            m3 = step(0.62, fbm2(q * 2.1 + 9.7));
        } else if (pat > 7.5) {
            vec2 g = (nl.x > 0.6) ? P.zy : P.zx;
            float chk = mod(floor(g.x / 0.17) + floor(g.y / 0.17), 2.0);
            float zone = max(1.0 - smoothstep(-1.02, -1.00, P.z), smoothstep(1.98, 2.0, P.z + 0.25 * noise2D(P.xy * 3.0)));
            m2 = chk * zone;
        }
        base.rgb = mix(base.rgb, uCarColB * fragColor.rgb, clamp(m2, 0.0, 1.0));
        base.rgb = mix(base.rgb, uCarColC * fragColor.rgb, clamp(m3, 0.0, 1.0));
        float fin = mod(uCarPaint.z, 32.0), land = mod(floor(uCarPaint.z / 32.0), 16.0);
        vec2  tops = vec2(mod(floor(uCarPaint.z / 512.0), 64.0), floor(uCarPaint.z / 32768.0)) * 0.05; // Height of the flag on the sides, at the back
        if (fin > 0.5) { // Special paints: the pattern stays readable underneath
            m2 = clamp(m2, 0.0, 1.0); m3 = clamp(m3, 0.0, 1.0);
            vec2  pq  = nl.y > 0.6 ? P.zx : (nl.x > 0.5 ? P.zy : P.xy);
            float pw  = max(fwidth(pq.x), fwidth(pq.y)), shade = fragColor.r;
            if (fin < 1.5) {          // Carbon: crossed fibres, the first colour kept as a trim
                vec2  c = pq * 26.0;
                float w = mod(floor(c.x) + floor(c.y), 2.0) > 0.5 ? fract(c.x) : fract(c.y);
                float fib = mix(0.75, 0.45 + 0.9 * sin(w * 3.1416), 1.0 - smoothstep(0.008, 0.030, pw));
                base.rgb = mix(vec3(0.105, 0.110, 0.125) * fib * shade, base.rgb, m3 * 0.9 + (1.0 - m3) * m2 * 0.30);
            } else if (fin < 2.5) {   // Chameleon: the colour turns with the angle
                float nv = max(dot(N, V), 0.0);
                vec3  h  = 0.5 + 0.5 * cos(6.2832 * (nv * 0.95 + ps * 0.13 + 0.10 * P.z + vec3(0.0, 0.33, 0.67)));
                base.rgb = h * h * mix(1.0, 0.40, m2) * shade;
            } else if (fin < 3.5) {   // Neon: black body, tubes of light along the panels
                vec3  tube = uCarColC / max(0.2, max(uCarColC.r, max(uCarColC.g, uCarColC.b)));
                float d = nl.y > 0.6 ? min(abs(ax - 0.42), abs(fract(P.z / 1.1 + 0.5) - 0.5) * 1.1) : min(abs(P.y - 0.64), abs(fract(P.z / 0.9 + 0.5) - 0.5) * 0.9);
                base.rgb = vec3(0.012, 0.012, 0.016) * shade + base.rgb * 0.035;
                paintGlow = tube * (1.5 * (1.0 - smoothstep(0.010 + pw * 0.5, 0.022 + pw, d)) + 0.10 * exp(-d * 20.0)) * (0.88 + 0.12 * sin(wTime * 3.0 + P.z * 2.0));
            } else if (fin < 4.5) {   // Chrome: horizon mirrored in the metal
                float up = reflect(-V, N).y;
                vec3  m  = mix(vec3(0.16, 0.17, 0.20), vec3(0.86, 0.90, 0.96), smoothstep(-0.12, 0.10, up)) * mix(1.0, 0.72, smoothstep(0.35, 0.95, up));
                base.rgb = m * mix(vec3(1.0), 0.35 + 0.65 * uCarColB, m2) * mix(vec3(1.0), uCarColC, m3) * shade;
            } else if (fin < 5.5) {   // Gold
                float up = reflect(-V, N).y;
                vec3  g  = mix(mix(vec3(1.0, 0.70, 0.20), vec3(0.50, 0.27, 0.05), m2), vec3(1.0, 0.93, 0.70), m3);
                base.rgb = g * (0.55 + 0.55 * smoothstep(-0.15, 0.25, up)) * shade;
            } else if (fin < 6.5) {   // Lava under a crust of rock
                float n1 = fbm2(pq * 2.6 + ps), n2 = fbm2(pq * 6.0 - ps);
                float crack = 1.0 - smoothstep(0.0, 0.075 + pw, abs(n1 + 0.25 * n2 - 0.62));
                base.rgb = vec3(0.075, 0.062, 0.060) * (0.6 + 0.8 * n2) * shade;
                paintGlow = mix(vec3(1.25, 0.16, 0.02), vec3(1.6, 0.85, 0.18), crack * crack) * crack * (0.80 + 0.20 * sin(wTime * 1.7 + n1 * 20.0));
            } else if (fin > 7.5) {
                base.rgb = funnyPaint(fin, land, tops, P, nl, N, V, ps, pw, wTime, paintGlow) * shade;
            } else {                  // Galaxy: nebulae and twinkling stars
                float n1 = fbm2(pq * 1.5 + ps), n2 = fbm2(pq * 2.3 + ps * 1.7 + 11.0);
                base.rgb = vec3(0.030, 0.025, 0.085) * shade;
                paintGlow = (vec3(0.62, 0.10, 0.75) * smoothstep(0.42, 0.78, n1) + vec3(0.06, 0.34, 0.85) * smoothstep(0.45, 0.80, n2)) * 0.75;
                vec2  c  = pq * 21.0, id = floor(c);
                float hs = hash21(id + floor(ps));
                float st = step(0.86, hs) * (1.0 - smoothstep(0.05, 0.20 + pw * 8.0, length(fract(c) - 0.5))) * (1.0 - smoothstep(0.02, 0.05, pw));
                paintGlow += vec3(1.3, 1.35, 1.5) * st * (0.55 + 0.45 * sin(wTime * 2.5 + hs * 90.0));
            }
        }

        // Gaps between the panels
        float lw = 0.005 + 0.6 * max(fwidth(P.z), fwidth(P.y));
        float side = smoothstep(0.55, 0.70, nl.x) * step(uCarLines.z, P.y);
        float gap  = side * max(1.0 - smoothstep(lw, lw * 1.8, abs(P.z - uCarLines.x)), 1.0 - smoothstep(lw, lw * 1.8, abs(P.z - uCarLines.y)));
        gap = max(gap, smoothstep(0.55, 0.70, nl.x) * step(uCarLines.y, P.z) * step(P.z, uCarLines.x) * (1.0 - smoothstep(lw, lw * 1.8, abs(P.y - uCarLines.z))));
        gap = max(gap, smoothstep(0.6, 0.75, nl.y) * (1.0 - smoothstep(lw, lw * 1.8, abs(P.z - uCarLines.w))));
        base.rgb *= 1.0 - 0.72 * gap * (1.0 - smoothstep(22.0, 45.0, dist));

        // Dust thrown up from the road, then rust eating the edges
        float wear = uCarPaint.w;
        float grit = fbm2(vec2(P.z * 2.6 + ps, P.y * 3.4 + P.x * 2.2));
        float dirt = clamp(wear * (smoothstep(0.85, 0.22, P.y) * 0.95 + 0.18) * smoothstep(0.30, 0.72, grit), 0.0, 0.80);
        base.rgb = mix(base.rgb, vec3(0.135, 0.115, 0.095) * (0.5 + fragColor.r * 0.7), dirt);
        float rust = smoothstep(0.80 - 0.16 * wear, 0.88 - 0.14 * wear, fbm2(P.zy * 6.3 + P.x * 3.0 + ps * 1.7)) * step(0.30, wear);
        base.rgb = mix(base.rgb, vec3(0.26, 0.125, 0.06) * fragColor.r, rust * 0.85);
        carGloss *= (1.0 - dirt * 0.9) * (1.0 - rust);
        paintGlow *= (1.0 - dirt) * (1.0 - gap);
    }

    if (adv && carPaint) { // Mud thrown up by the wheels on a wet day
        float mudN = fbm2(fragLocalPos.zy * vec2(5.0, 6.5) + uCarPaint.y), spat = noise2D(fragLocalPos.zy * 34.0 + fragLocalPos.x * 21.0);
        float mud  = smoothstep(0.62, 0.20, fragLocalPos.y + 0.25 * mudN) * smoothstep(0.42, 0.62, mudN * 0.62 + spat * 0.42) * min(1.0, wetness * 1.3) * (0.35 + 0.65 * uCarPaint.w);
        base.rgb = mix(base.rgb, vec3(0.085, 0.066, 0.050), mud * 0.88);
        carGloss *= 1.0 - 0.9 * mud;
    }
    if (adv && (carPaint || (matMode > 3.5 && matMode < 4.5)) && wetness > 0.15 && dist < 16.0 && dist > 1.4) {
        // Water beads: round on the bonnet, pulled down and running on the sides
        vec3  P2 = fragLocalPos, nlw = abs(normalize(cross(dFdx(P2), dFdy(P2)) + vec3(1e-7)));
        bool  flatS = nlw.y > 0.55;
        float hB = 0.0, amtB = min(1.0, max(rainInt, 0.6 * wetness) * 1.4);
        for (int k = 0; k < 2; ++k) {
            float sz = k == 0 ? 0.030 : 0.058;
            vec2  q  = (flatS ? P2.xz : vec2(P2.z + P2.x, P2.y * 0.55)) / sz;
            if (!flatS && k == 1) q.y += wTime * 0.9 * (0.4 + hash21(vec2(floor(q.x), 3.1)));
            vec2  c  = floor(q), o = 0.30 + 0.40 * vec2(hash21(c + 2.7), hash21(c + 8.1));
            float r  = 0.13 + 0.20 * hash21(c + 4.4), dd = length(q - c - o) / r;
            if (hash21(c + 6.6) < 0.70 * amtB) hB = max(hB, sqrt(max(0.0, 1.0 - dd * dd)) * r * sz * 0.75);
        }
        vec3  px = dFdx(fragWorldPos), py = dFdy(fragWorldPos), r1 = cross(py, N), r2 = cross(N, px);
        float det = dot(px, r1);
        vec3  gB = sign(det) * (dFdx(hB) * r1 + dFdy(hB) * r2);
        N = normalize(max(abs(det), 1e-9) * N - gB * (1.0 - smoothstep(7.0, 16.0, dist)));
    }
    if (adv && matMode > 4.5 && matMode < 5.5) {
        vec3  W  = fragLocalPos; float rW = length(W.yz), aW = atan(W.z, W.y);
        vec3  nw = abs(normalize(cross(dFdx(W), dFdy(W)) + vec3(1e-7)));
        float mx = max(base.r, max(base.g, base.b)), near1 = 1.0 - smoothstep(9.0, 22.0, dist);
        if (mx < 0.34) { // Rubber
            vec3 rub = vec3(0.040, 0.041, 0.043) * (0.85 + 0.3 * noise2D(vec2(aW * 9.0, W.x * 30.0)));
            if (nw.x < 0.5) { // Tread: long grooves and slanted sipes
                float gr = smoothstep(0.30, 0.42, abs(fract(W.x * 15.0) - 0.5)), si = smoothstep(0.36, 0.44, abs(fract(aW * 11.5 + abs(W.x) * 9.0) - 0.5));
                rub *= 1.35 * (1.0 - 0.75 * max(gr, si) * near1);
                rub = mix(rub, vec3(0.12, 0.105, 0.09), 0.35 * (1.0 - max(gr, si)) * (1.0 - wetness)); // Dust of the road on the lugs
            } else { // Side: thin ribs and raised lettering
                float rib = 0.5 + 0.5 * cos(rW * 520.0), sec = fract(aW * 0.955), wd = step(0.16, sec) * step(sec, 0.62);
                float ltr = wd * step(0.25, fract(aW * 19.0)) * step(0.35, hash21(vec2(floor(aW * 38.0), floor(rW * 95.0)))) * (1.0 - smoothstep(0.012, 0.016, abs(rW - 0.315)));
                rub *= 1.0 + near1 * (0.22 * rib - 0.05 + 1.3 * ltr);
            }
            float mudT = smoothstep(0.50, 0.75, fbm2(vec2(aW * 3.0, rW * 9.0 + W.x * 5.0))) * (0.25 + 0.55 * wetness);
            base.rgb = mix(rub, vec3(0.095, 0.075, 0.058), mudT);
        } else { // Rim: brake dust in the corners, stone chips on the lip
            float dustR = smoothstep(0.30, 0.05, rW) * 0.35 + 0.30 * smoothstep(0.45, 0.75, fbm2(W.yz * 14.0 + W.x * 9.0));
            base.rgb *= 1.0 - 0.75 * dustR;
        }
    }
    // Purely visual progressive car damage (scratches, bare-metal scuffs, crumpled normals, soot & glass cracks)
    // Short-circuits immediately for all non-vehicle or pristine meshes (0 GPU cost on track/scenery!)
    float maxCarDmg = max(max(uCarDamage.x, uCarDamage.y), max(uCarDamage.z, uCarDamage.w));
    float engSoot   = uCarDamageFx.x;
    if (maxCarDmg > 0.01 || engSoot > 0.01) {
        float wF = smoothstep( 0.25,  1.85, fragLocalPos.z);
        float wR = smoothstep(-0.45, -1.90, fragLocalPos.z);
        float wL = smoothstep( 0.22,  0.84, fragLocalPos.x);
        float wRt= smoothstep(-0.22, -0.84, fragLocalPos.x);
        float zoneDmg = clamp(max(max(uCarDamage.x * wF, uCarDamage.y * wR),
                                  max(uCarDamage.z * wL, uCarDamage.w * wRt)), 0.0, 1.0);
        float dSeed = uCarDamageFx.y;

        if (matMode > 3.5 && matMode < 4.5) {
            // Automotive glass: subtle white spiderweb fracture streaks on heavy front/side impact
            float glassHit = clamp(max(uCarDamage.x * smoothstep(0.10, 0.95, fragLocalPos.z),
                                       max(uCarDamage.z * wL, uCarDamage.w * wRt)), 0.0, 1.0);
            if (glassHit > 0.42) {
                float gt = smoothstep(0.42, 0.90, glassHit);
                float c1 = abs(noise2D(fragLocalPos.xz * 14.0 + vec2(dSeed, dSeed * 0.7)) - 0.5);
                float c2 = abs(noise2D(fragLocalPos.xy * 18.0 + vec2(dSeed * 1.3, 4.1)) - 0.5);
                float crack = (1.0 - smoothstep(0.018, 0.065, min(c1, c2))) * gt;
                base.rgb = mix(base.rgb, vec3(0.84, 0.90, 0.96), crack * 0.80);
                base.a   = clamp(base.a + crack * 0.36, 0.0, 0.96);
            }
        } else if (matMode < 0.5 || (matMode > 5.5 && matMode < 6.5) || carPaint) {
            if (zoneDmg > 0.10) {
                float tScuff = smoothstep(0.10, 0.80, zoneDmg);
                // Anisotropic longitudinal rail-scrape streaks + patchy paint chipping
                vec2 uvStreak = vec2(fragLocalPos.z * 3.4 + dSeed,
                                     (fragLocalPos.y * 17.5 + fragLocalPos.x * 14.5) + dSeed * 0.5);
                float streakN = fbm2(uvStreak);
                float patchN  = fbm2(fragLocalPos.xz * 5.2 + vec2(fragLocalPos.y * 6.5, dSeed));
                float scratch = smoothstep(0.74 - 0.36 * tScuff, 0.88 - 0.30 * tScuff, streakN * 0.68 + patchN * 0.32);
                float deepChip= smoothstep(0.82 - 0.28 * tScuff, 0.93 - 0.24 * tScuff, patchN) * tScuff;

                // Blend scraped bare brushed metal & exposed dark primer/carbon
                vec3 bareMetal  = vec3(0.54, 0.57, 0.62);
                vec3 darkPrimer = vec3(0.11, 0.12, 0.14);
                base.rgb = mix(base.rgb, darkPrimer, scratch * 0.62 * tScuff);
                base.rgb = mix(base.rgb, bareMetal,  deepChip * 0.78);
                // Dulled clearcoat on scratched areas (matte damaged paint!)
                carGloss *= (1.0 - clamp((scratch * 0.70 + deepChip * 0.90) * tScuff, 0.0, 0.90));

                // Tier 2+: slight crumpled-panel normal perturbation so sky/sun reflections bend over dents!
                if (zoneDmg > 0.28) {
                    float dentT = smoothstep(0.28, 0.90, zoneDmg) * 0.30;
                    float dxN = noise2D(fragLocalPos.zy * 9.5 + vec2(dSeed, 1.7)) - 0.5;
                    float dyN = noise2D(fragLocalPos.xz * 9.5 + vec2(3.1, dSeed)) - 0.5;
                    N = normalize(N + vec3(dxN, dyN, -dxN) * dentT);
                }
            }
            // Engine bay black/grey soot darkening around louvers & rear/front hood
            if (engSoot > 0.22) {
                float sootT = smoothstep(0.22, 0.95, engSoot);
                float deckW = smoothstep(0.26, 0.72, fragLocalPos.y)
                            * (1.0 - smoothstep(0.24, 0.82, abs(fragLocalPos.x)));
                float bayZ  = max(smoothstep(-2.1, -0.35, fragLocalPos.z) * (1.0 - smoothstep(-0.2, 0.4, fragLocalPos.z)),
                                  smoothstep( 0.75,  1.85, fragLocalPos.z));
                float sootN = fbm2(fragLocalPos.xz * 4.5 + vec2(dSeed, 9.2));
                float soot  = clamp(deckW * bayZ * sootT * (0.45 + 0.55 * sootN), 0.0, 0.72);
                base.rgb   = mix(base.rgb, vec3(0.06, 0.06, 0.07), soot);
                carGloss  *= (1.0 - soot * 0.85);
            }
        }
    }

    // Procedural wet road darkening, puddles & animated rain ripples (pure ALU, zero extra textures)
    float puddle = 0.0;
    if (roadMask > 0.01 && wetness > 0.01) {
        float nPuddle = fbm2(fragWorldPos.xz * 0.068);
        float nMicro  = noise2D(fragWorldPos.xz * 0.34);
        float rawP    = nPuddle * 0.80 + nMicro * 0.20;
        puddle = adv && cityGround ? smoothstep(0.600 - wetness * 0.24, 0.632 - wetness * 0.24, nPuddle * 0.90 + nMicro * 0.07 + 0.03 * noise2D(fragWorldPos.xz * 2.6)) * min(1.0, wetness * 1.6)
                                   : smoothstep(0.56 - wetness * 0.34, 0.72 - wetness * 0.24, rawP) * wetness;
        if (adv && cityGround) N = normalize(mix(N, Ng, puddle * 0.96)); // Water lies flat over the stones

        float darken = (0.28 * wetness + 0.40 * puddle) * roadMask * (1.0 - 0.55 * paintMask);
        base.rgb *= (1.0 - darken);
        if (isRally > 0.5) {
            base.rgb *= mix(vec3(1.0), vec3(0.88, 0.84, 0.78), wetness * roadMask);
        }

        if (rainInt > 0.05 && puddle > 0.12) {
            float rippleFade = realMode ? exp(-dist * 0.022) : 1.0;
            if (rippleFade > 0.04) {
                vec2 cell = floor(fragWorldPos.xz * 0.90);
                vec2 uvC  = fract(fragWorldPos.xz * 0.90) - 0.5;
                float rnd = hash21(cell);
                float ph  = fract(wTime * (1.6 + rnd * 1.1) + rnd * 6.2831);
                float r   = length(uvC);
                float ring = sin((r - ph * 0.45) * 44.0) * exp(-r * 6.8) * (1.0 - ph);
                vec2 grad = (r > 0.001) ? (uvC / r) * ring * 0.085 * rainInt * puddle * rippleFade : vec2(0.0);
                N = normalize(vec3(N.x + grad.x, N.y, N.z + grad.y));
            }
        }
    } else if (wetness > 0.05 && matMode < 1.5) {
        base.rgb *= (1.0 - 0.10 * wetness);
    }

    // Subtle procedural winter snow accumulation on upward-facing terrain, trees, roofs & road dusting
    if (snowAcc > 0.02 && matMode < 1.5) {
        float nSnow = fbm2(fragWorldPos.xz * 0.11);
        vec3 snowCol = vec3(0.88, 0.92, 0.97);
        if (roadMask > 0.01) {
            // Light patchy snow dusting on road while preserving track readability & markings
            float roadDust = smoothstep(0.24, 0.72, nSnow) * snowAcc * 0.42 * (1.0 - 0.50 * paintMask);
            base.rgb = mix(base.rgb, snowCol, roadDust);
        } else {
            float upMask = smoothstep(0.40, 0.88, N.y);
            float frostAmt = snowAcc * upMask * (0.42 + 0.36 * nSnow);
            base.rgb = mix(base.rgb, snowCol, clamp(frostAmt, 0.0, 0.82));
        }
    }

    // Animated low-frequency water surface normal perturbation for harbor/bay/lake reflections
    bool isWater = (matMode > 2.5 && matMode < 3.5);
    if (isWater) {
        vec2 wuv1 = fragWorldPos.xz * 0.11 + vec2(wTime * 0.32, wTime * 0.19);
        vec2 wuv2 = fragWorldPos.xz * 0.23 - vec2(wTime * 0.24, -wTime * 0.29);
        float wx = (noise2D(wuv1) - 0.5) * 0.09 + (noise2D(wuv2) - 0.5) * 0.05;
        float wz = (noise2D(wuv1 + vec2(13.7, 7.1)) - 0.5) * 0.09 + (noise2D(wuv2 + vec2(5.3, 19.2)) - 0.5) * 0.05;
        N = normalize(vec3(wx, 1.0, wz));
        if (adv) {
            // Choppy detail on top of the swell, fading with the distance
            vec2 w3 = fragWorldPos.xz * 0.9 + vec2(wTime * 0.7, -wTime * 0.5), w4 = fragWorldPos.xz * 2.3 - vec2(wTime * 0.9, wTime * 0.6);
            float k = 0.16 / (1.0 + dist * 0.02);
            N = normalize(vec3(wx * 1.3 + (noise2D(w3) - noise2D(w3 + vec2(0.35, 0.0)) + 0.5 * (noise2D(w4) - noise2D(w4 + vec2(0.35, 0.0)))) * k * 2.0, 1.0,
                               wz * 1.3 + (noise2D(w3) - noise2D(w3 + vec2(0.0, 0.35)) + 0.5 * (noise2D(w4) - noise2D(w4 + vec2(0.0, 0.35)))) * k * 2.0));
        }
    }

    // Micro-relief bump mapping: fBM normal perturbation on asphalt, kerbs, rails & matte bodywork
    // Distance-gated (< 78m where reliefFade > 0) to skip 36 hashes/px on distant fragments!
    if (!adv && dist < 78.0 && (roadMask > 0.01 || (matMode < 0.5 && carGloss < 0.05))) {
        bool celOn = (uStyle.x > 0.5);
        vec2 mp = fragWorldPos.xz * 3.7;
        float h0 = fbm2(mp);
        float hx = fbm2(mp + vec2(0.35, 0.0));
        float hz = fbm2(mp + vec2(0.0, 0.35));
        vec2 grad = vec2(h0 - hx, h0 - hz);
        if (!celOn) {
            // Extra fine asphalt grain octave (kept out of Cel-Shading to avoid noisy band edges)
            vec2 mpF = fragWorldPos.xz * 9.3;
            float hf0 = noise2D(mpF);
            float hfx = noise2D(mpF + vec2(0.35, 0.0));
            float hfz = noise2D(mpF + vec2(0.0, 0.35));
            grad += vec2(hf0 - hfx, hf0 - hfz) * 0.35;
        }
        float reliefFade  = 1.0 - smoothstep(35.0, 78.0, dist); // fade far away to avoid shimmer
        float roadRelief  = celOn ? mix(0.10, 0.19, wetness) : mix(0.15, 0.26, wetness);
        float reliefAmt   = (roadMask > 0.01
                              ? roadRelief * (1.0 - 0.55 * paintMask)
                              : 0.08 * (celOn ? 0.62 : 1.0))
                          * (1.0 - 0.55 * puddle) * reliefFade;
        N = normalize(N + vec3(grad.x, 0.0, grad.y) * reliefAmt * 2.2);
    }

    vec3 H = normalize(L + V);

    // Day / Dusk / Night + Weather directional sun/moon & hemisphere fill
    float ndl  = max(dot(N, L), 0.0);
    float wrap = max((dot(N, L) + 0.25 + overcast * 0.25) / (1.25 + overcast * 0.25), 0.0);
    float hemi = N.y * 0.5 + 0.5;

    vec3 clearSkyFill    = vec3(0.46, 0.62, 0.84);
    vec3 stormSkyFill    = mix(vec3(0.54, 0.61, 0.69), vec3(0.22, 0.27, 0.35), rainInt);
    vec3 daySkyFill      = mix(clearSkyFill, stormSkyFill, overcast);
    daySkyFill           = mix(daySkyFill, vec3(0.72, 0.80, 0.90), snowT);
    vec3 duskSkyFill     = mix(vec3(0.56, 0.36, 0.38), vec3(0.50, 0.54, 0.64), snowT * 0.65);
    vec3 nightSkyFill    = mix(vec3(0.14, 0.19, 0.32), vec3(0.22, 0.20, 0.26), urbanGlow * 0.65);
    nightSkyFill         = mix(nightSkyFill, vec3(0.22, 0.27, 0.38), snowT * 0.55);
    vec3 skyFill         = mix(mix(nightSkyFill, daySkyFill, dayF), duskSkyFill, duskF * 0.72);

    vec3 clearGroundFill = vec3(0.30, 0.34, 0.28);
    vec3 stormGroundFill = mix(vec3(0.24, 0.27, 0.30), vec3(0.09, 0.11, 0.14), rainInt);
    vec3 dayGroundFill   = mix(clearGroundFill, stormGroundFill, overcast);
    dayGroundFill        = mix(dayGroundFill, vec3(0.48, 0.54, 0.62), snowT * 0.85);
    vec3 duskGroundFill  = mix(vec3(0.24, 0.18, 0.16), vec3(0.30, 0.34, 0.42), snowT * 0.60);
    vec3 nightGroundFill = mix(vec3(0.08, 0.10, 0.16), vec3(0.13, 0.12, 0.15), urbanGlow * 0.60);
    nightGroundFill      = mix(nightGroundFill, vec3(0.14, 0.18, 0.26), snowT * 0.55);
    vec3 groundFill      = mix(mix(nightGroundFill, dayGroundFill, dayF), duskGroundFill, duskF * 0.72);
    vec3 ambient         = mix(groundFill, skyFill, hemi);

    vec3 clearSunCol = vec3(1.14, 1.08, 0.96);
    vec3 stormSunCol = mix(vec3(0.76, 0.82, 0.90), vec3(0.42, 0.48, 0.58), rainInt);
    vec3 daySunCol   = mix(clearSunCol, stormSunCol, overcast);
    daySunCol        = mix(daySunCol, vec3(0.78, 0.86, 0.96), snowT * 0.75);
    vec3 duskSunCol  = mix(vec3(1.36, 0.70, 0.34), vec3(0.62, 0.44, 0.38), overcast * 0.8);
    vec3 moonCol     = mix(adv ? vec3(0.33, 0.38, 0.50) : vec3(0.28, 0.38, 0.62), vec3(0.16, 0.20, 0.30), overcast * 0.7);

    float sunScale   = clamp(1.0 - overcast * 0.62 - rainInt * 0.34 - snowInt * 0.42, 0.10, 1.0);
    vec3 sunCol      = mix(moonCol, daySunCol, dayF);
    sunCol           = mix(sunCol, duskSunCol, duskF * 0.82) * mix(1.0, sunScale, dayF + duskF * 0.65);

    // Shadows: sky light, then what the cars hide
    // Walls and slopes turned away from the light are in their own shadow
    float shSky = ((cityGround || cityFacade) && uShadow.y > 0.5 && dot(Ng, L) < -0.02) ? 0.0 : skyShadow(fragWorldPos, Ng, dot(Ng, L));
    if (uShadow.z > 0.01) shSky *= 1.0 - uShadow.z * smoothstep(0.50, 0.72, fbm2((fragWorldPos.xz + L.xz * 200.0) * 0.0065 + wTime * 0.010));
    float shCar = (matMode < 3.5 || cityGround || cityFacade) ? carOcclusion(fragWorldPos) : 1.0;
    sunCol *= shSky * (1.0 - uShadow.w);

    // Blinn-Phong specular + glossy wet clearcoat + Fresnel rim
    float specPow = mix(36.0, 74.0, wetness);
    float specStr = (0.16 + 0.22 * ndl) * mix(1.0, 0.42, overcast) + wetness * 0.14;
    float spec    = pow(max(dot(N, H), 0.0), specPow) * specStr;
    float fresnel = pow(1.0 - max(dot(N, V), 0.0), 3.4);
    float rim     = fresnel * (0.10 + 0.12 * hemi + wetness * 0.18);

    float ambWeight = mix(0.58, 0.82, overcast) * (1.0 - rainInt * 0.20);
    // Keep track & kerbs comfortably readable at night via soft moonlight/ambient floor
    float nightReadBoost = mix(1.0, 1.24, nightF * (0.5 + 0.5 * roadMask));
    vec3 lit = base.rgb * (ambient * ambWeight * nightReadBoost + sunCol * (0.24 + 0.78 * wrap))
             + sunCol * spec
             + skyFill * rim;
    lit *= mix(1.0, shCar, 0.45);

    if (adv && realMode) {
        // Physically based lighting in linear space: sky panorama as ambient light, GGX highlight, roughness and Fresnel
        float metal = (cityFacade && uReal.z < 0.5 && !paneArea) ? 0.25 : 0.0;
        vec3  alb  = toLin(base.rgb);
        float puddleR = puddle * step(0.01, roadMask);
        float rg   = mix(rough, 0.05, clamp(puddleR * 1.2 + wetness * roadMask * 0.35, 0.0, 1.0));
        vec3  F0   = mix(vec3(0.04), alb, metal);
        float ndv  = max(dot(N, V), 0.02), nh = max(dot(N, H), 0.0), vh = max(dot(V, H), 0.0);
        vec3  F    = F0 + (1.0 - F0) * pow(1.0 - vh, 5.0);
        float a    = max(rg * rg, 0.02), k = (rg + 1.0) * (rg + 1.0) * 0.125;
        float vis  = 1.0 / (4.0 * (ndl * (1.0 - k) + k) * (ndv * (1.0 - k) + k));
        vec3  sunL = toLin(sunCol) * mix(1.6, 3.4, dayF + duskF * 0.35);
        // Ambient light: heavily blurred sky, never completely black
        vec3  irr  = toLin(min(envMap(normalize(Ng + (N - Ng) * 0.6), 0.86), vec3(2.0)));
        irr = mix(vec3(dot(irr, vec3(0.30, 0.55, 0.15))), irr, mix(0.36, 0.22, dayF)) * mix(3.2, 2.7, dayF + duskF * 0.4) + vec3(0.0016, 0.0020, 0.0034) * nightF * (0.4 + urbanGlow);
        irr += toLin(vec3(0.62, 0.55, 0.46)) * 0.26 * dayF * (1.0 - overcast) * (0.55 - 0.45 * N.y);
        if (cityGround) irr = irr * mix(1.0, 1.9, nightF) + vec3(0.030, 0.027, 0.027) * nightF * (0.35 + urbanGlow); // Glow of the whole city on the road: always readable
        // Street lamps and shop windows light the lower floors, and the pavement in front of them
        if (cityFacade) irr += vec3(0.060, 0.040, 0.022) * nightF * urbanGlow * exp(-max(fragLocalPos.y, 0.0) * 0.14);
        float ao   = mix(0.55, 1.0, smoothstep(0.10, 0.62, relH)) * shCar;
        vec3  spE  = toLin(min(envMap(reflect(-V, N), clamp(rg, 0.0, 0.85)), vec3(4.0)));
        vec4  rB   = rg * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04); // Split-sum approximation
        float a004 = min(rB.x * rB.x, exp2(-9.28 * ndv)) * rB.x + rB.y;
        vec2  AB   = vec2(-1.04, 1.04) * a004 + rB.zw;
        vec3  lin  = alb * (1.0 - metal) * (irr * ao + sunL * ndl) + F * min(ggx(nh, a) * vis, 30.0) * sunL * ndl
                   + spE * (F0 * AB.x + AB.y) * ao * mix(0.55, 1.0, shSky) * (cityGround && uReal.y > 0.5 ? 0.3 : 1.0);
        // Light going through the leaves, the awnings and the parasols
        bool leaf  = leafCard || prop && ((base.g > base.r * 1.10 && base.g > base.b * 1.10) || (base.r > base.g * 1.35 && base.b > base.g * 1.10));
        bool cloth = cityFacade && fragNormal.y < -0.25 && fragNormal.y > -0.98 && max(base.r, max(base.g, base.b)) - min(base.r, min(base.g, base.b)) > 0.30;
        if (leaf || cloth) {
            float back = max(dot(-N, L), 0.0) * 0.75 + pow(max(dot(-V, L), 0.0), 4.0) * 0.9 + 0.12;
            lin += alb * vec3(1.05, 1.12, 0.55) * sunL * back * (leaf ? 0.62 : 0.45) * max(shSky, leaf ? 0.30 : 0.55);
        }
        lit = toDisp(lin);
    }

    // Dedicated water surface shading: Fresnel reflection of Day/Dusk/Night sky, moon & urban glow!
    if (isWater) {
        float ndv = max(dot(N, V), 0.0);
        float wFresnel = 0.05 + 0.95 * pow(1.0 - ndv, 3.8);
        vec3 R = reflect(-V, N);
        vec3 envW = evalRealisticEnv(R, L, uFogColor, fogDens, rainInt, overcast, wTime, uDayNight);
        vec3 deepWater = mix(vec3(0.015, 0.04, 0.09), vec3(0.04, 0.16, 0.28), dayF + duskF * 0.4);
        if (adv) {
            // Mirrored city, blurred by the waves, over a deep or sandy bottom
            deepWater = mix(vec3(0.02, 0.06, 0.10), mix(vec3(0.02, 0.30, 0.38), vec3(0.03, 0.42, 0.44), noise2D(fragWorldPos.xz * 0.02)), dayF + duskF * 0.25) * mix(0.75, 1.0, shSky);
            if (uReal.y > 0.5) envW = textureLod(uRefl, gl_FragCoord.xy * uScreen.xy + N.xz * vec2(0.55, 0.40) * min(1.0, 14.0 / dist + 0.25), 1.4).rgb;
            lit = mix(deepWater, envW, clamp(0.04 + 0.96 * wFresnel, 0.0, 0.97));
        } else
        lit = mix(deepWater, envW, clamp(0.28 + 0.72 * wFresnel, 0.0, 0.96));
        // Sun / Moon shimmering glitter path on water
        float glitter = pow(max(dot(N, H), 0.0), adv ? 420.0 : 96.0) * (adv ? 3.0 : 1.0) * (1.0 - overcast * 0.82);
        lit += sunCol * glitter * mix(0.85, 1.65, duskF + nightF * 0.4);
        // Night city skyline warm/colored reflections shimmering across harbor/bay water
        if (artifOn > 0.04 && urbanGlow > 0.05) {
            float band = noise2D(vec2(fragWorldPos.x * 0.08 + fragWorldPos.z * 0.08, wTime * 0.35));
            float shimmer = smoothstep(0.45, 0.88, band) * (0.35 + 0.65 * wFresnel) * artifOn * urbanGlow;
            vec3 cityTint = mix(vec3(1.0, 0.74, 0.36), vec3(0.42, 0.82, 1.15), hash21(floor(fragWorldPos.xz * 0.06)));
            lit += cityTint * shimmer * 0.38;
        }
    }

    // Procedural illuminated building windows at dusk/night (zero extra draw calls on buildingsModel_!)
    bool isLitWindow = false;
    if (matMode > 0.5 && matMode < 1.5 && artifOn > 0.02) {
        if (abs(N.y) < 0.38) {
            // Detect glass bands / window blocks (cool blue glass vertex color)
            bool isGlass = (base.b > base.r * 1.22 && base.b > 0.42);
            if (isGlass) {
                vec2 wCoord = vec2((fragWorldPos.x + fragWorldPos.z) * 0.42, fragWorldPos.y * 0.36);
                vec2 cellId = floor(wCoord);
                vec2 cellUv = fract(wCoord);
                float paneMask = step(0.11, cellUv.x) * step(cellUv.x, 0.89) * step(0.14, cellUv.y) * step(cellUv.y, 0.86);
                float rnd = hash21(cellId);
                float litWin = step(0.30, rnd) * paneMask;
                if (litWin > 0.5) isLitWindow = true;
                vec3 winWarm = vec3(1.15, 0.88, 0.48);
                vec3 winSoft = vec3(1.05, 0.96, 0.82);
                vec3 winCool = vec3(0.62, 0.86, 1.12);
                vec3 winCol  = (rnd > 0.78) ? winCool : ((rnd > 0.52) ? winWarm : winSoft);
                float glowAmt = litWin * artifOn * (0.95 + 0.30 * urbanGlow);
                lit = mix(lit, winCol * 1.15, clamp(glowAmt * 0.82, 0.0, 0.90)) + winCol * glowAmt * 0.32;
            }
        }
    }

    // Dedicated self-illuminated emissive urban/landmark accents (neon signs, LEDs, lamp heads, hotel bridge)
    if (matMode > 1.5 && matMode < 2.5) {
        if (adv) lit = mix(lit, vec3(dot(lit, vec3(0.33))) * 0.55 + lit * 0.42, dayF * (1.0 - artifOn)); // Tubes switched off by day
        float emiBoost = mix(0.22, 1.65, artifOn);
        lit = mix(lit, base.rgb * emiBoost, clamp(artifOn * 0.92, 0.0, 0.94));
    }

    // Realistic automotive clearcoat, matte carbon/rubber, metallic rims & tinted reflective glass!
    // matMode: 0=std/car paint, 4=car glass, 5=car wheel (rubber + alloy), 6=car detail (carbon + chrome + optics)
    bool isSelfLitOptic = false;
    if (matMode > 3.5 && matMode < 4.5) {
        // Automotive Tinted Reflective Glass (strong Fresnel mirror at grazing angles, clear view of rollcage/helmets head-on!)
        float ndv = max(dot(N, V), 0.0);
        float f0  = 0.10 + wetness * 0.04;
        float sch = f0 + (1.0 - f0) * pow(1.0 - ndv, 3.6);
        vec3 R    = reflect(-V, N);
        vec3 envG;
        if (realMode) {
            envG = evalRealisticEnv(R, L, uFogColor, fogDens, rainInt, overcast, wTime, uDayNight);
        } else {
            float sg = smoothstep(-0.05, 0.55, R.y);
            vec3 skyTopG = mix(mix(vec3(0.05, 0.09, 0.18), vec3(0.24, 0.58, 0.94), dayF), vec3(0.86, 0.44, 0.24), duskF * 0.75);
            envG = mix(uFogColor * 1.05, skyTopG, sg);
        }
        float ndh  = max(dot(N, H), 0.0);
        float gSpec = pow(ndh, 160.0) * (1.15 * (1.0 - overcast * 0.65) + 0.25);
        vec3 glassTint = base.rgb * (0.28 + 0.58 * ambient + 0.20 * sunCol * ndl);
        lit = mix(glassTint, envG, clamp(0.32 + 0.62 * sch, 0.0, 0.92)) + sunCol * gSpec;
        base.a = clamp(mix(base.a, 0.92, sch * 0.82), base.a, 0.94);
    } else if (matMode > 4.5 && matMode < 5.5) {
        // Wheels: distinguish matte rubber tires (dark low-chroma) vs metallic alloy/gold rims!
        float maxChan = max(base.r, max(base.g, base.b));
        float minChan = min(base.r, min(base.g, base.b));
        float isTire  = 1.0 - smoothstep(0.32, 0.42, maxChan);
        if (isTire > 0.5) {
            // Velvety matte rubber tread & sidewall (slight satin sheen only when wet!)
            float rubberSpec = pow(max(dot(N, H), 0.0), mix(14.0, 32.0, wetness)) * (0.04 + 0.14 * wetness);
            lit = base.rgb * (ambient * ambWeight + sunCol * (0.22 + 0.72 * wrap)) + sunCol * rubberSpec;
        } else {
            // Forged metallic alloy / WRC gold rim (colored metallic specular + crisp Fresnel reflection)
            float ndv = max(dot(N, V), 0.0);
            float ndh = max(dot(N, H), 0.0);
            float rimFres = pow(1.0 - ndv, 3.2);
            vec3 metalSpecCol = mix(vec3(1.0), base.rgb * 1.15, 0.55);
            float metalSpec = (pow(ndh, 76.0) * 0.68 + pow(ndh, 18.0) * 0.20) * (0.35 + 0.65 * ndl);
            lit += sunCol * metalSpecCol * metalSpec + skyFill * base.rgb * rimFres * 0.26;
            if (realMode && (maxChan - minChan < 0.45)) {
                vec3 R = reflect(-V, N);
                vec3 envM = evalRealisticEnv(R, L, uFogColor, fogDens, rainInt, overcast, wTime, uDayNight);
                lit = mix(lit, envM * mix(vec3(1.0), base.rgb * 1.1, 0.45), clamp(0.14 + 0.28 * rimFres, 0.0, 0.42));
            }
        }
    } else if (matMode > 5.5 && matMode < 6.5) {
        // Vehicle Details: matte carbon/cavities vs metallic chrome/titanium vs glowing optics/rain LED!
        float maxChan = max(base.r, max(base.g, base.b));
        float minChan = min(base.r, min(base.g, base.b));
        float sat     = (maxChan > 0.01) ? ((maxChan - minChan) / maxChan) : 0.0;
        float ndh     = max(dot(N, H), 0.0);
        if (maxChan < 0.26) {
            // Matte / satin carbon fiber & dark air cavities
            float carbSpec = pow(ndh, 24.0) * (0.07 + 0.08 * wetness);
            lit = base.rgb * (ambient * ambWeight + sunCol * (0.22 + 0.72 * wrap)) + sunCol * carbSpec;
        } else if (minChan > 0.56 && sat < 0.22) {
            // Brushed aluminium skidplate / chrome exhaust / titanium tips / ventilated brake rotors
            float ndv = max(dot(N, V), 0.0);
            float mFres = pow(1.0 - ndv, 3.0);
            float mSpec = (pow(ndh, 96.0) * 0.74 + pow(ndh, 22.0) * 0.18) * (0.40 + 0.60 * ndl);
            lit += sunCol * mSpec + skyFill * mFres * 0.24;
            if (realMode) {
                vec3 R = reflect(-V, N);
                vec3 envC = evalRealisticEnv(R, L, uFogColor, fogDens, rainInt, overcast, wTime, uDayNight);
                lit = mix(lit, envC, clamp(0.16 + 0.34 * mFres, 0.0, 0.46));
            }
        } else if (maxChan > 0.88 && (minChan > 0.68 || sat > 0.75)) {
            // Self-luminous automotive optics (xenon headlights, fog lamps, taillights, FIA rain LED)
            // Broken front headlights or detached rear wing/tail light turn into dark shattered housings!
            bool opticDead = false;
            if (uCarDamageFx.w > 0.5 && fragLocalPos.z < -0.5) {
                opticDead = true;
            } else if (uCarDamageFx.z > 0.5 && fragLocalPos.z > 0.5) {
                bool leftDead  = (uCarDamageFx.z > 0.5 && uCarDamageFx.z < 1.5) || (uCarDamageFx.z > 2.5);
                bool rightDead = (uCarDamageFx.z > 1.5);
                if ((fragLocalPos.x >= 0.0 && leftDead) || (fragLocalPos.x < 0.0 && rightDead)) {
                    opticDead = true;
                }
            }
            if (opticDead) {
                vec3 deadLens = vec3(0.08, 0.09, 0.11);
                lit = deadLens * (ambient * ambWeight + sunCol * (0.18 + 0.65 * wrap));
            } else {
                isSelfLitOptic = true;
                float lampGlow = 0.24 + 0.78 * clamp(lightFac + nightF * 0.5, 0.0, 1.0);
                lit = mix(lit, base.rgb * 1.38, clamp(lampGlow * 0.76, 0.0, 0.84));
            }
        }
    } else if (carGloss > 0.05) {
        // Painted Automotive Clearcoat (Glossy in BOTH Realistic & Standard modes!)
        float maxChan   = max(base.r, max(base.g, base.b));
        float coatMask  = smoothstep(0.08, 0.20, maxChan) * carGloss;
        if (coatMask > 0.02) {
            float ndv = max(dot(N, V), 0.0);
            float ndh = max(dot(N, H), 0.0);
            float f0  = 0.05 + wetness * 0.045;
            float sch = f0 + (1.0 - f0) * pow(1.0 - ndv, 4.0);
            if (realMode) {
                vec3  R    = reflect(-V, N);
                vec3  env  = evalRealisticEnv(R, L, uFogColor, fogDens, rainInt, overcast, wTime, uDayNight);
                float coat = (pow(ndh, 148.0) * 0.68 + pow(ndh, 28.0) * 0.18) * (0.35 + 0.65 * ndl);
                float envBlend = clamp(sch * coatMask * (0.44 + 0.26 * wetness), 0.0, 0.56);
                if (adv && carPaint) {
                    // Clear coat: the street, its buildings and the horizon mirrored in the bodywork, over flakes of metal
                    float azC = atan(R.x, R.z) * 5.0 + dot(fragWorldPos.xz, vec2(0.021, 0.017)), blC = floor(azC);
                    float topC = 0.06 + 0.42 * hash21(vec2(blC, 2.9)), edC = max(fwidth(R.y), 0.015);
                    vec3  bldC = env * mix(0.16, 0.42, dayF) * (0.7 + 0.6 * hash21(vec2(blC, 8.3)));
                    env = mix(env, bldC, (1.0 - smoothstep(topC - edC, topC + edC, R.y)) * 0.85);
                    env = mix(env, vec3(dot(env, vec3(0.33))) * mix(0.35, 0.60, dayF), 1.0 - smoothstep(-0.05 - edC, 0.01 + edC, R.y)); // Road
                    float fre5 = 0.05 + 0.95 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
                    envBlend = clamp((0.09 + 0.80 * fre5) * coatMask * (1.0 + 0.4 * wetness), 0.0, 0.75);
                    float flk = hash21(floor(fragLocalPos.xz * 420.0) + floor(fragLocalPos.y * 420.0) * 17.0);
                    lit += base.rgb * sunCol * step(0.93, flk) * pow(ndh, 9.0) * 0.9 * coatMask * (1.0 - smoothstep(5.0, 13.0, dist));
                    coat *= 1.6;
                }
                lit = mix(lit, env, envBlend) + sunCol * coat * coatMask;
            } else {
                // Lightweight crisp clearcoat highlight & sky Fresnel sheen in Standard mode
                float coat = (pow(ndh, 92.0) * 0.52 + pow(ndh, 22.0) * 0.14) * (0.35 + 0.65 * ndl);
                lit += sunCol * coat * coatMask + skyFill * sch * coatMask * 0.42;
            }
        }
    }

    // Neon signs of the street sliding over the clear coat, the glass and the chrome
    if (matMode > 3.5 && artifOn > 0.05 && !cityGround && !cityFacade) {
        vec3  Rn = reflect(-V, N);
        float hz = exp(-pow((Rn.y - 0.10) * 3.4, 2.0));
        float az = atan(Rn.z, Rn.x) * 2.2;
        float n1 = noise2D(vec2(az + fragWorldPos.x * 0.05, Rn.y * 5.0 + fragWorldPos.z * 0.05));
        float n2 = noise2D(vec2(az * 2.3 - fragWorldPos.z * 0.07, 7.0 + Rn.y * 9.0));
        vec3  sign = mix(vec3(0.10, 0.80, 1.05), vec3(1.05, 0.18, 0.70), smoothstep(0.38, 0.62, n1));
        sign = mix(sign, vec3(1.05, 0.72, 0.30), smoothstep(0.62, 0.80, n2));
        float fre  = 0.16 + 0.84 * pow(1.0 - max(dot(N, V), 0.0), 3.0);
        float mir  = carPaint ? carGloss * 0.85 : ((matMode < 4.5) ? 1.0 : 0.28);
        lit += sign * hz * smoothstep(0.42, 0.78, n2) * fre * mir * artifOn * urbanGlow * 0.95;
        lit += base.rgb * 0.13 * artifOn; // Bounce light of the city: shapes stay readable at night
    }

    if (carPaint) lit += paintGlow * mix(0.55, 1.0, artifOn);

    // Stylized cel-shading (optional): 3-band quantized lighting respecting day/night ambient, glass, optics & lit windows
    bool celSkipMat = isWater || (matMode > 1.5 && matMode < 2.5) || (matMode > 3.5 && matMode < 4.5) || isLitWindow || isSelfLitOptic;
    if (uStyle.x > 0.5 && !celSkipMat) {
        float ndvC   = max(dot(N, V), 0.0);
        float diffC  = max(dot(N, L), 0.0) * shSky;
        float shadeT = smoothstep(0.14, 0.20, diffC);
        float midT   = smoothstep(0.52, 0.58, diffC);
        // Road surfaces: darker comic asphalt while paint lines stay readable (paintMask)
        float roadTone = roadMask * (1.0 - 0.70 * paintMask);
        // Shadow band stays grounded in real ambient/night lighting (never injects bright blue at night)
        vec3 dayCoolShadow = mix(ambient * 0.82, vec3(0.42, 0.48, 0.66), dayF * 0.50);
        vec3 shadowCol = base.rgb * mix(ambient * ambWeight * 0.88, dayCoolShadow, dayF * 0.65 + duskF * 0.25);
        vec3 midCol    = base.rgb * (ambient * ambWeight * 1.02 + sunCol * 0.46);
        vec3 lightCol  = base.rgb * (ambient * ambWeight * 1.05 + sunCol * 1.02) * (1.0 - 0.18 * roadTone);
        vec3 celLit    = mix(shadowCol, midCol, shadeT);
        celLit         = mix(celLit, lightCol, midT);
        // Darker road bands + extra dimming under rain
        celLit        *= (1.0 - 0.30 * roadTone) * mix(1.0, 0.65, wetness * roadTone);
        // Crisp anime-style hard-edged specular glint (not on asphalt: road keeps flat bands)
        vec3 Hc = normalize(L + V);
        float ndhC = max(dot(N, Hc), 0.0);
        float specEdge = mix(0.964, 0.972, clamp(wetness + carGloss * 0.4, 0.0, 1.0));
        float specC = smoothstep(specEdge, specEdge + 0.025, ndhC);
        float nonRoad = 1.0 - roadTone;
        float specStrength = (matMode > 3.5 ? 1.0 : 0.55) * (0.55 + 0.45 * (1.0 - overcast)) * nonRoad;
        celLit += sunCol * specC * specStrength * 0.85;
        // Colored rim light (sky during day, subtle warm street lamp glow at night) - not on road
        vec3 rimCol = mix(skyFill * 1.25, vec3(0.95, 0.68, 0.38) * (0.25 + 0.45 * urbanGlow), clamp(artifOn, 0.0, 1.0));
        float rimC = smoothstep(0.62, 0.70, pow(1.0 - ndvC, 2.4));
        celLit += rimCol * rimC * 0.36 * nonRoad;
        // Smooth distance fade back to standard shading (avoids noisy banding on far geometry)
        float celFade = 1.0 - smoothstep(85.0, 230.0, dist);
        lit = mix(lit, celLit, celFade * 0.90);
    }

    // Wet road anisotropic / Fresnel sky & taillight reflections
    float glossy = 0.0;
    float roadFresnel = 0.0;
    float aniso = 1.0;
    float surfScale = mix(1.0, 0.62, isRally);
    if (roadMask > 0.01 && wetness > 0.02) {
        float ndv   = max(dot(N, V), 0.0);
        roadFresnel = realMode ? (0.025 + 0.975 * pow(1.0 - ndv, 4.4)) : pow(1.0 - ndv, 3.4);
        // Distinct mirror-like puddles: damp asphalt stays satin, standing water turns near-mirror
        glossy      = clamp(0.08 * wetness + 1.02 * puddle, 0.0, 1.0);
        vec3 R      = reflect(-V, N);
        vec3 envSky;
        if (realMode) {
            envSky = evalRealisticEnv(R, L, uFogColor, fogDens, rainInt, overcast, wTime, uDayNight);
        } else {
            float skyGrad     = smoothstep(-0.04, 0.46, R.y);
            vec3 stormEnvTop  = mix(vec3(0.50, 0.58, 0.68), vec3(0.18, 0.23, 0.30), rainInt);
            vec3 dayEnvTop    = mix(vec3(0.70, 0.86, 1.0), stormEnvTop, overcast);
            vec3 nightEnvTop  = mix(vec3(0.05, 0.08, 0.15), vec3(0.18, 0.14, 0.18), urbanGlow);
            vec3 topCol       = mix(mix(nightEnvTop, dayEnvTop, dayF), vec3(0.88, 0.45, 0.25), duskF * 0.7);
            envSky            = mix(uFogColor * 0.90, topCol, skyGrad);
            float cloudRefl   = fbm2(R.xz / max(0.18, R.y + 0.25) * 1.6 + vec2(wTime * 0.03, 0.0));
            envSky *= mix(0.86, 1.24, smoothstep(0.36, 0.74, cloudRefl));
        }

        bool planar = adv && cityGround && uReal.y > 0.5 && fragNormal.y > 0.9 && fragTexCoord.y > -0.1 && fragTexCoord.y < 0.3;
        if (planar) {
            // True planar reflection: sharp in the puddles, blurred and stretched on the damp stones
            float smoothT = clamp(puddle * 1.5, 0.0, 1.0);
            vec2  ruv = gl_FragCoord.xy * uScreen.xy + N.xz * mix(0.10, 0.030, smoothT) * min(1.0, 8.0 / dist + 0.15);
            float lodR = mix(3.0, 0.0, smoothT) * clamp(0.45 + dist * 0.03, 0.0, 1.0);
            if (smoothT > 0.92) envSky = smoothRefl(ruv, lodR);
            else { // Damp stones: the lights stretch towards the eye
                float st = 0.030 * (1.0 - smoothT);
                envSky = smoothRefl(ruv, lodR) * 0.34 + smoothRefl(ruv + vec2(0.0, st), lodR + 0.4) * 0.22 + smoothRefl(ruv - vec2(0.0, st), lodR + 0.4) * 0.22
                       + smoothRefl(ruv + vec2(0.0, 2.2 * st), lodR + 0.8) * 0.11 + smoothRefl(ruv - vec2(0.0, 2.2 * st), lodR + 0.8) * 0.11;
            }
            float fr = 0.03 + 0.97 * pow(1.0 - max(dot(Ng, V), 0.0), 4.0);
            float amt = retroRefl * (0.05 + 0.95 * fr) * mix(0.30, 1.0, smoothT) * (1.0 - 0.6 * paintMask) * shCar;
            lit = mix(lit * mix(1.0, 0.62, smoothT), envSky * 0.92, clamp(amt, 0.0, 0.80)); // The bottom of the puddle stays visible from above
            glossy = clamp(0.10 + smoothT, 0.0, 1.0);
        }
        float microRough  = noise2D(fragWorldPos.xz * 1.45);
        aniso             = mix(0.72, 1.38, microRough);
        float reflAmt     = roadMask * glossy * (realMode ? (0.16 + 0.96 * roadFresnel) : (0.20 + 0.88 * roadFresnel)) * surfScale * aniso;
        reflAmt *= (1.0 - 0.55 * paintMask); // painted lines stay matte and readable
        bool celWet = (uStyle.x > 0.5);
        if (celWet) reflAmt *= 0.45;         // Cel look stays flat: damp sheen only, mirror in puddles
        float reflMax = celWet ? 0.34 : 0.55;
        float reflAdd = celWet ? 0.08 : 0.10;

        if (!planar) {
            lit = mix(lit, envSky, clamp(reflAmt * (realMode ? 0.74 : 0.68), 0.0, reflMax));
            lit += envSky * reflAmt * reflAdd;
        }

        // Nearest car ahead red taillight reflection streak on wet road
        if (uAheadTail.w > 0.02) {
            vec3 dTail = fragWorldPos - uAheadTail.xyz;
            float distT = length(dTail.xz);
            if (distT < 34.0) {
                vec2 viewXZ = normalize(vec2(V.x, V.z) + vec2(0.0001));
                float along = dot(dTail.xz, viewXZ);
                float across = length(dTail.xz - viewXZ * along);
                float streakLen = (along > 0.0) ? (realMode ? 21.0 : 18.5) : 3.8;
                float streak = exp(-(along * along) / (streakLen * streakLen * 0.34))
                             * exp(-(across * across) / (realMode ? 1.9 : 2.4));
                float redRefl = streak * uAheadTail.w * glossy * (0.42 + 0.96 * roadFresnel) * roadMask;
                lit += vec3(1.80, 0.18, 0.12) * redRefl * surfScale;
            }
        }
    }

    // Windows: frame, glass and a fake 3D room behind every pane (the wall style is carried by the vertex alpha)
    if (cityFacade && fragColor.a < 0.9 && abs(fragNormal.y) < 0.4) {
        bool glassW = (fragColor.a > 0.5 && fragColor.a < 0.7);
        bool shopW  = (fragColor.a < 0.5);
        vec2 cell = floor(fragTexCoord), f = fract(fragTexCoord);
        vec2 fw   = max(fwidth(fragTexCoord), vec2(1e-4));
        float lod = smoothstep(0.30, 0.75, max(fw.x, fw.y));
        vec4 r = glassW ? vec4(0.035, 0.12, 0.965, 0.97) : (shopW ? vec4(0.05, 0.07, 0.95, 0.66) : vec4(0.24, 0.26, 0.76, 0.82));
        vec2 e = fw * 0.75;
        vec2 inW = smoothstep(r.xy - e, r.xy + e, f) * (1.0 - smoothstep(r.zw - e, r.zw + e, f));
        float win = inW.x * inW.y;
        vec2 fr  = shopW ? vec2(0.012, 0.012) : vec2(0.045, 0.040);
        vec2 inF = smoothstep(r.xy - fr - e, r.xy - fr + e, f) * (1.0 - smoothstep(r.zw + fr - e, r.zw + fr + e, f));
        float frame = inF.x * inF.y * (1.0 - win);
        bool  deepG = all(lessThan(abs(fragColor.rgb * 255.0 - vec3(206.0, 212.0, 214.0)), vec3(1.5))); // Glass set back in a modelled opening: its frame is real
        float mull  = (glassW || deepG) ? 0.0 : (1.0 - smoothstep(0.010, 0.010 + e.x, abs(f.x - 0.5))) * win;

        float h1 = hash21(cell * 0.731 + 3.1), h2 = hash21(cell * 0.377 + 17.7);
        float rowLit = glassW ? step(0.50, hash21(vec2(floor(cell.x / 5.0), cell.y) * 0.913 + 1.7)) : 0.0;
        float isLit  = shopW ? step(0.10, h1) : (glassW ? rowLit * (0.55 + 0.45 * hash21(vec2(floor(cell.x / 5.0), cell.y) + 3.3)) : step(0.56, h1));
        // Room seen through the glass: ray against the walls, floor, ceiling and back of a box
        vec3 Nf = normalize(fragNormal);
        vec3 Tf = normalize(cross(vec3(0.0, 1.0, 0.0), Nf));
        vec3 rd = vec3(dot(-V, Tf), -V.y, max(dot(V, Nf), 0.06));
        vec3 ro = vec3(f, 0.0);
        vec2 tw = (step(vec2(0.0), rd.xy) - ro.xy) / (rd.xy + vec2(1e-4) * (step(vec2(0.0), rd.xy) * 2.0 - 1.0));
        float depthR = shopW ? 1.5 : 1.0;
        float tz = depthR / rd.z, tr = min(min(tw.x, tw.y), tz);
        vec3 hp = ro + rd * tr;
        float room = (tr == tz) ? 0.95 : ((tr == tw.y) ? ((rd.y > 0.0) ? 1.25 : 0.42) : 0.66);
        room *= 1.0 - 0.38 * clamp(hp.z / depthR, 0.0, 1.0);
        if (glassW) {
            // Office floor shared by five panes: ceiling panels, desks with their screens, doors at the back
            vec3 o5 = vec3(mod(cell.x, 5.0) + f.x, (f.y - 0.12) / 0.85, 0.0);
            vec3 d5 = vec3(rd.x, rd.y, rd.z * 0.8);
            float tx = ((rd.x > 0.0 ? 5.0 : 0.0) - o5.x) / (abs(rd.x) < 1e-3 ? 1e-3 : rd.x), ty = ((rd.y > 0.0 ? 1.0 : 0.0) - o5.y) / (abs(rd.y) < 1e-3 ? 1e-3 : rd.y), tb = 4.0 / d5.z;
            float t5 = min(min(abs(tx), abs(ty)), tb);
            vec3 h5 = o5 + d5 * t5;
            float fall5 = 1.0 - 0.45 * clamp(h5.z / 4.0, 0.0, 1.0);
            if (t5 == tb)           { room = 0.34 - 0.16 * step(0.72, fract(h5.x * 0.8 + h1)) * step(h5.y, 0.72); }
            else if (t5 == abs(ty)) { room = rd.y > 0.0 ? 0.30 + 1.9 * step(abs(fract(h5.x * 1.0) - 0.5), 0.20) * step(abs(fract(h5.z * 0.8) - 0.5), 0.13) : 0.13; }
            else                      room = 0.30;
            room *= fall5;
            float td = 1.3 / d5.z; vec3 q5 = o5 + d5 * td; // Row of desks standing at 1.3 panes from the glass
            if (td < t5) {
                float seat = hash21(vec2(floor(q5.x * 1.6), cell.y) + 7.1), px = fract(q5.x * 1.6);
                if (q5.y < 0.24) room *= 0.30;
                else if (q5.y < 0.40 && abs(px - 0.5) < 0.26 && seat > 0.35) room = seat > 0.7 ? 0.55 : 0.07; // Screens
                else if (q5.y < 0.46 && abs(px - 0.22) < 0.10 && seat > 0.55) room = 0.05;                     // Someone working late
            }
            h2 = hash21(vec2(floor(cell.x / 5.0), cell.y) * 0.377 + 17.7); // One colour of lamp per office
            h1 = 0.5;
            tr = -1.0;
        }
        // Furniture, shelves and people as simple dark shapes on the back wall
        if (tr == tz) {
            float shelf = shopW ? step(0.5, fract(hp.y * 5.0)) * step(0.35, hash21(floor(vec2(hp.x * 9.0, hp.y * 5.0)) + cell)) : step(hp.y, 0.30 + 0.35 * hash21(cell + floor(hp.x * 4.0)));
            if (shopW) shelf = mix(shelf, 0.32, smoothstep(0.35, 0.9, max(fw.x * 9.0, fw.y * 7.0)));
            room *= 1.0 - (shopW ? 0.62 : 0.42) * shelf;
        }
        float blind = (!shopW && h2 > 0.62) ? smoothstep(0.35, 0.45, f.y) * (0.55 + 0.25 * step(0.5, fract(f.y * 22.0))) : 0.0;
        vec3 warm = vec3(1.18, 0.78, 0.42), soft = vec3(1.05, 0.92, 0.74), cold = vec3(0.60, 0.86, 1.10);
        vec3 lampW = shopW ? mix(soft, (h2 > 0.66) ? vec3(1.1, 0.42, 0.78) : ((h2 > 0.36) ? warm : cold), 0.75)
                           : (glassW ? mix(cold, soft, step(0.6, h2)) : ((h2 > 0.80) ? cold : warm));
        float tv = (!shopW && h1 > 0.93) ? (0.70 + 0.30 * sin(wTime * 9.0 + h2 * 40.0) * sin(wTime * 3.7 + h2 * 11.0)) : 1.0;
        float power = clamp(urbanGlow * 1.2, 0.0, 1.0) * mix(0.45, 1.0, artifOn) * tv;
        float gain  = shopW ? 0.88 : (glassW ? 0.60 : 0.66);
        vec3 litRoom = lampW * room * gain * mix(1.0, 0.72, blind);
        if (shopW) {
            // Shop window: ceiling light, coloured goods on their shelves, darker towards the floor
            float fall = mix(0.40, 1.05, smoothstep(0.05, 0.62, f.y));
            vec2  gq   = vec2(hp.x * 27.0, hp.y * 11.0) + cell * 5.0;
            vec2  gf   = abs(fract(gq) - 0.5);
            float item = smoothstep(0.42, 0.24, gf.x) * smoothstep(0.44, 0.26, gf.y) * (0.55 + 0.45 * hash21(floor(gq) + 5.1)) * step(0.38, hash21(floor(gq) + 2.3)) * ((tr == tz) ? 1.0 : 0.0);
            float farG = smoothstep(0.30, 0.85, max(fw.x * 27.0, fw.y * 11.0)); // From afar: only their average light
            item = mix(item, 0.10, farG);
            float hue  = hash21(floor(gq) * 1.7 + 9.1) * 6.2831;
            vec3 goods = mix(0.45 + 0.45 * vec3(cos(hue), cos(hue + 2.1), cos(hue + 4.2)), vec3(0.45), farG);
            litRoom = litRoom * fall * (adv ? 1.15 : 0.80) + goods * item * 0.34 * fall;
            litRoom *= 1.0 - 0.7 * step(0.43, abs(fract(f.x * 1.0) - 0.5));
            litRoom += lampW * 0.55 * smoothstep(0.030, 0.0, abs(f.y - 0.635));
        }

        // Dark panes mirror the sky and the neon haze of the street
        float ndvW = max(dot(Nf, V), 0.0);
        float frW  = 0.10 + 0.90 * pow(1.0 - ndvW, 4.0);
        frW = mix(frW, 0.38 + 0.62 * frW, dayF); // In daylight the glass is a mirror for the sky
        vec3 skyRef = realMode ? evalRealisticEnv(reflect(-V, Nf), L, uFogColor, fogDens, rainInt, overcast, wTime, uDayNight) : skyFill;
        if (adv) { // The town across the street, mirrored in the glass
            vec3  rf  = reflect(-V, Nf);
            float az  = atan(rf.x, rf.z) * 9.0 + dot(fragWorldPos, Tf) * 0.045, bl = floor(az);
            float el  = rf.y / max(length(rf.xz), 0.05) + fragLocalPos.y * 0.012;
            float top = 0.10 + 0.55 * hash21(vec2(bl, 4.7)) * step(0.22, hash21(vec2(bl, 9.2)));
            float ed  = max(fwidth(el), 0.004), silh = 1.0 - smoothstep(top - ed, top + ed, el);
            vec2  wq  = vec2(fract(az) * 7.0, el * 34.0);
            float wl  = step(0.60, hash21(floor(wq) + bl * 3.1)) * step(abs(fract(wq.x) - 0.5), 0.28) * step(abs(fract(wq.y) - 0.5), 0.26);
            wl *= 1.0 - smoothstep(0.35, 0.9, max(fwidth(az) * 7.0, fwidth(el) * 34.0));
            vec3 town = mix(vec3(0.016, 0.017, 0.024) + mix(warm, cold, step(0.6, hash21(vec2(bl, 1.3)))) * wl * 0.40 * urbanGlow, skyRef * (0.34 + 0.26 * hash21(vec2(bl, 6.1))) * (1.0 - 0.35 * wl), dayF);
            skyRef = mix(skyRef, town, silh * 0.88);
            skyRef = mix(skyRef, vec3(dot(skyRef, vec3(0.33))), 0.35 * (1.0 - dayF)); // The haze of the night coloured every pane
        }
        vec3 pane = vec3(0.012, 0.018, 0.030) + skyRef * frW * 0.85 + vec3(0.10, 0.05, 0.14) * (adv ? 0.35 : 1.0) * exp(-fy01(fragLocalPos.y) * 3.0) * urbanGlow;
        pane = mix(pane, pane * (0.55 + 0.75 * base.rgb) + base.rgb * 0.10, dayF);
        // By day the inside of the shops shows through the glass
        if (realMode) pane = mix(pane, mix(vec3(dot(litRoom, vec3(0.33))) * vec3(1.05, 1.0, 0.92), litRoom, 0.30) * (shopW ? 0.75 : 0.20) + skyRef * frW * 0.55, dayF * (shopW ? 0.80 : 0.45) * (1.0 - frW * 0.6));
        else if (deepG) pane *= mix(1.0, 0.42, dayF);
        vec3 winCol = mix(pane, litRoom + skyRef * frW * 0.30, isLit * power);
        winCol = mix(winCol, base.rgb * 0.35, mull * 0.8);
        if (adv && !glassW && !shopW) { // Curtains: drawn aside or half closed, pale by day, glowing when the lamp is on
            float xq = (f.x - r.x) / (r.z - r.x), hc = hash21(cell * 0.613 + 23.1), wc = hc > 0.86 ? 0.52 : 0.08 + 0.26 * hash21(cell * 0.417 + 5.9);
            float cur = step(0.30, hc) * smoothstep(0.5 - wc - 0.02, 0.5 - wc + 0.02, abs(xq - 0.5));
            vec3  cloth = mix(vec3(0.86, 0.82, 0.74), mix(vec3(0.62, 0.40, 0.34), vec3(0.42, 0.50, 0.58), step(0.5, h2)), step(0.72, hash21(cell * 0.29 + 2.2))) * (0.78 + 0.22 * sin(xq * 70.0 + hc * 9.0));
            winCol = mix(winCol, cloth * (0.60 * dayF * (1.0 - 0.5 * frW) + lampW * 0.42 * isLit * power) + skyRef * frW * 0.35, cur * 0.88);
        }
        if (adv) {
            // The pane sits back in the wall: the frame throws its shadow on it
            float sunU = dot(L, Tf) / max(dot(L, Nf), 0.15), sunV = L.y / max(dot(L, Nf), 0.15);
            float deep = shopW ? 0.05 : 0.035;
            float inS = step(f.y + clamp(sunV, 0.0, 6.0) * deep, r.w) * step(r.x, f.x + clamp(sunU, -4.0, 4.0) * deep) * step(f.x + clamp(sunU, -4.0, 4.0) * deep, r.z);
            winCol *= mix(1.0, 0.62 + 0.38 * inS * shSky, dayF * (1.0 - lod));
        }

        // Broken panes: black room, teeth of glass left in the frame
        float cellOut = (uFacade.x > 0.25 && hash21(cell * 0.531 + 5.3) < uFacade.x * 0.62) ? 1.0 : 0.0;
        cellOut = max(cellOut, paneOut);
        if (cellOut > 0.5) {
            vec2  q2 = (f - r.xy) / max(r.zw - r.xy, vec2(0.01));
            float rim = min(min(q2.x, 1.0 - q2.x), min(q2.y, 1.0 - q2.y));
            float teeth = step(rim, 0.05 + 0.20 * noise2D(vec2(q2.x + q2.y, q2.x - q2.y) * 6.0 + cell * 3.1));
            winCol = mix(vec3(0.010, 0.010, 0.013) + soft * room * 0.05 * dayF, winCol * 0.8, teeth);
        }
        winCol *= 1.0 - 0.75 * step(0.66, uFacade.x) * (1.0 - cellOut);

        // Far away the grid gets smaller than a pixel: use its average instead of shimmering
        float cover  = (r.z - r.x) * (r.w - r.y);
        float avgLit = shopW ? 0.90 : (glassW ? 0.26 : 0.44);
        vec3 farCol  = mix(pane, soft * gain * 0.72, avgLit * power);
        if (adv && !glassW && !shopW) farCol += vec3(0.80, 0.76, 0.68) * 0.15 * dayF;
        farCol *= 1.0 - 0.6 * uFacade.x;
        if (deepG) frame = 0.0;
        lit = mix(lit, lit * 0.45, frame * (1.0 - lod) * (1.0 - holeIn));
        lit = mix(lit, mix(winCol, farCol, lod), mix(win, cover, lod) * (1.0 - holeIn));
    }
    if (farGlass > 0.0) {
        vec3 rfF = reflect(-V, normalize(fragNormal));
        lit = mix(lit, evalRealisticEnv(vec3(rfF.x, abs(rfF.y) + 0.08, rfF.z), L, uFogColor, fogDens, rainInt, overcast, wTime, uDayNight) * 0.62 + base.rgb * 0.1, farGlass * mix(0.35, 0.70, dayF)) + farLight;
    }
    if (holeIn > 0.0 && uFacade.x > 0.66) { // Fire inside the gutted floors
        float fl = noise2D(vec2(fragLocalPos.x + fragLocalPos.z, fragLocalPos.y * 0.8 - wTime * 1.6) * 1.8);
        lit += vec3(1.30, 0.42, 0.08) * holeIn * smoothstep(0.35, 0.85, fl) * (0.75 + 0.25 * sin(wTime * 11.0));
    }

    if ((cityGround || cityFacade) && rainInt > 0.01) lit += base.rgb * 0.075 * artifOn * urbanGlow; // Low clouds send the light of the city back
    if (cityGround && fragNormal.y < -0.5) lit = (fragTexCoord.y < 0.4) ? base.rgb * 0.42 + 0.012 : lit * 0.38; // Underside of the ring road: headlights must not whiten it

    // Facades catch the cyan / magenta neon light rising from the street (off during a Blackout)
    if (cityFacade) {
        float lowGlow = exp(-abs(fragLocalPos.y) * 0.085) * artifOn * urbanGlow;
        vec3 neonTint = mix(vec3(0.04, 0.62, 0.95), vec3(0.95, 0.12, 0.62), smoothstep(0.35, 0.65, noise2D(fragWorldPos.xz * 0.013)));
        // Realistic mode: a tinted glow instead of a coat of colour, and almost nothing on the glass, which mirrors the street by itself
        if (adv) { neonTint = mix(vec3(0.62, 0.46, 0.34), neonTint, uReal.z < 0.5 ? 0.42 : 0.26); lowGlow *= fragColor.a < 0.9 ? 0.16 : 0.62; }
        lit += (base.rgb * 0.62 + 0.010) * neonTint * lowGlow;
    }

    // Artificial Streetlight / Floodlight proximity pools + wet puddle reflections (up to 16 smoothly faded active lamps!)
    if (artifOn > 0.02 && (matMode < 1.5 || isWater || matMode > 3.5)) {
        float lampRange = max(12.0, uStreetLightColor.w);
        float invRange2 = 1.0 / (lampRange * lampRange);
        float maxD2     = lampRange * lampRange * 2.4;
        vec3 lampTint = uStreetLightColor.rgb * (adv ? 1.75 : 1.0);
        vec3 streetAccum = vec3(0.0);
        vec3 streetSpec  = vec3(0.0);
        for (int i = 0; i < 16; ++i) {
            float li = uStreetLights[i].w;
            if (li <= 0.005) break;
            vec3 toLamp = uStreetLights[i].xyz - fragWorldPos;
            float d2 = dot(toLamp, toLamp);
            if (d2 > maxD2) continue;
            float radFade = smoothstep(maxD2, maxD2 * 0.45, d2);
            float att = exp(-d2 * invRange2 * 1.65) * radFade * li * artifOn;
            vec3 lDir = toLamp * inversesqrt(max(d2, 0.25));
            float ndlS = clamp(dot(N, lDir) * 0.72 + 0.28, 0.0, 1.0);
            float shL = (uOccN > 0 && d2 < 900.0) ? carShadow(fragWorldPos, uStreetLights[i].xyz) : 1.0;
            att *= shL;
            streetAccum += lampTint * (att * ndlS);
            // Wet puddle & harbor water glossy reflection of overhead streetlamps!
            if ((roadMask > 0.01 && wetness > 0.04) || isWater) {
                vec3 hS = normalize(lDir + V);
                float spPow = isWater ? 42.0 : mix(22.0, 56.0, puddle);
                float sp = pow(max(dot(N, hS), 0.0), spPow);
                float wetMul = isWater ? 1.15 : (glossy * (0.45 + 1.15 * roadFresnel) * roadMask * surfScale * aniso);
                streetSpec += lampTint * (sp * att * wetMul * 1.85);
            }
        }
        lit += base.rgb * streetAccum * (0.76 + 0.48 * roadMask) + streetSpec;
    }
    // Shop windows and neon signs light the pavement, the walls, the cars and the passers-by
    if (adv && uGlowP.w > 0.01 && !isWater && !paneArea && !(matMode > 1.5 && matMode < 2.5)) {
        vec2 gq = fragWorldPos.xz + (cityGround ? vec2(0.0) : N.xz * 1.3);
        vec4 gl = texture(uGlow, (gq + uGlowP.x) / (2.0 * uGlowP.x));
        float hg = abs(fragWorldPos.y - (uGlowP.y + gl.a * uGlowP.z));
        vec3  gc = gl.rgb * gl.rgb * 2.86 * uGlowP.w * exp(-hg / 5.5);
        gc *= cityGround ? 1.0 : (0.55 + 0.45 * abs(N.y));
        lit += (base.rgb * 2.1 + 0.018) * gc * (0.6 + 0.4 * shCar);
        if (matMode > 8.5) lit += gc * 0.10 * carGloss; // Sheen on the paint
    }

    // Player Headlight beam: long-range smooth falloff on DRY/WET road, kerbs, guardrails, cars & retro-reflective signs!
    // Respects damaged/broken headlights (Option A: 0% ground illumination when both front headlights blow out)
    if (lightFac > 0.02 && uHeadlightState.z > 0.01 && (matMode < 1.5 || matMode > 3.5)) {
        if (uOccN > 0) lightFac *= carShadow(fragWorldPos, uHeadlightPos);
        vec3 toFrag = fragWorldPos - uHeadlightPos;
        float dz = dot(toFrag, uHeadlightDir);
        float roadRange  = max(40.0, uHeadlightParams.x);
        float spillRange = max(40.0, uHeadlightParams.y);
        float roadDecay  = max(0.005, uHeadlightParams.z);
        float spillDecay = max(0.005, uHeadlightParams.w);
        float atmScatter = 1.0 + 0.34 * max(fogDens, rainInt);
        float hlLeftOp   = uHeadlightState.x;
        float hlRightOp  = uHeadlightState.y;
        float hlStr      = uHeadlightState.z;

        if (adv) lightFac *= 0.62;
        if (roadMask > 0.01) {
            if (dz > 0.4 && dz < roadRange) {
                vec3 latVec = toFrag - uHeadlightDir * dz;
                float endFade  = smoothstep(roadRange, roadRange * 0.52, dz);
                float decayMul = mix(1.22, 1.0, nightF);
                float nearPool = exp(-dz * roadDecay * 1.48 * decayMul);
                float farTail  = 0.56 * exp(-dz * roadDecay * 0.62 * decayMul);
                float fwdAtt   = smoothstep(0.4, 3.8, dz) * (nearPool + farTail) * endFade;

                float latAtt = 0.0;
                if (realMode) {
                    vec3 hRight = normalize(cross(vec3(0.0, 1.0, 0.0), uHeadlightDir) + vec3(0.0001, 0.0, 0.0));
                    float sideCoord = dot(latVec, hRight);
                    float coneHalfW = (2.05 + dz * 0.215) * atmScatter;
                    float dxL = sideCoord - 0.62;
                    float dxR = sideCoord + 0.62;
                    float bL  = exp(-(dxL * dxL) / max(0.55, coneHalfW * coneHalfW * 0.50)) * hlLeftOp;
                    float bR  = exp(-(dxR * dxR) / max(0.55, coneHalfW * coneHalfW * 0.50)) * hlRightOp;
                    float wideSpill = 0.32 * hlStr * exp(-(sideCoord * sideCoord) / max(1.4, coneHalfW * coneHalfW * 1.65));
                    latAtt = clamp((bL + bR) * 0.56 + wideSpill, 0.0, 1.24);
                } else {
                    float dx = length(latVec.xz);
                    float coneHalfW = (2.55 + dz * 0.235) * atmScatter;
                    float core = exp(-(dx * dx) / max(0.75, coneHalfW * coneHalfW * 0.58));
                    float halo = 0.28 * exp(-(dx * dx) / max(1.60, coneHalfW * coneHalfW * 1.75));
                    latAtt = clamp((core * 0.88 + halo) * hlStr, 0.0, 1.20);
                }
                float beam = latAtt * fwdAtt * lightFac * (cityGround ? 0.50 : 1.0) * (0.10 + 0.90 * smoothstep(-0.6, -0.1, N.y)); // Undersides of decks stay dark
                vec3 headCol = mix(vec3(1.58, 1.50, 1.32), vec3(1.48, 1.44, 1.36), max(fogDens, rainInt) * 0.45);
                float dryBoost = mix(0.55, 1.08, nightF);
                float wetStreak = (wetness > 0.02) ? ((0.48 + 1.55 * glossy * (0.28 + 0.72 * roadFresnel)) * aniso * surfScale) : 0.0;
                lit += base.rgb * headCol * beam * dryBoost + headCol * beam * (0.24 * nightF + 0.68 * wetStreak * roadMask);
            }
        } else if (dz > 0.8 && dz < spillRange) {
            vec3 latVec = toFrag - uHeadlightDir * dz;
            float dx = length(latVec.xz);
            float dy = abs(latVec.y);
            float endFade  = smoothstep(spillRange, spillRange * 0.50, dz);
            float decayMul = mix(1.25, 1.0, nightF);
            float coneW2   = (18.0 + dz * dz * 0.068) * atmScatter * atmScatter;
            float vertAtt  = exp(-(dy * dy) / (10.0 + dz * dz * 0.028));
            float fwdAtt   = smoothstep(0.8, 3.6, dz) * (exp(-dz * spillDecay * decayMul) + 0.46 * exp(-dz * spillDecay * 0.54 * decayMul)) * endFade;
            float beam     = exp(-(dx * dx) / coneW2) * vertAtt * fwdAtt * lightFac * hlStr;
            float spillMult = mix(0.52, 0.92, nightF);
            // Retro-reflective boost on corner warning signs at night (high-chroma stripes & arrows glow crisply at 100-145m!)
            if (retroRefl > 0.5) {
                float brightMask = smoothstep(0.26, 0.70, max(base.r, max(base.g, base.b)));
                float retroAmt = (0.45 + 1.65 * brightMask) * (0.48 + 0.52 * nightF);
                lit += base.rgb * vec3(1.42, 1.36, 1.22) * (beam * (spillMult + retroAmt) + 0.20 * brightMask * nightF * endFade * hlStr);
            } else {
                lit += base.rgb * vec3(1.34, 1.28, 1.12) * beam * spillMult;
            }
        }
    }

    // Realistic Red Rear Taillight / Brake Light Ground Illumination (dry & wet road + nearby kerbs/rails!)
    if (uPlayerTail.w > 0.02 && (matMode < 1.5 || matMode > 3.5)) {
        vec3 toP = fragWorldPos - uPlayerTail.xyz;
        float dBack = dot(toP, uPlayerTailDir.xyz);
        float tRange = max(3.0, uPlayerTailDir.w);
        if (dBack > -1.2 && dBack < tRange) {
            vec3 latV = toP - uPlayerTailDir.xyz * dBack;
            float lat2 = dot(latV.xz, latV.xz);
            float dy   = abs(latV.y);
            float startFade = smoothstep(-1.2, 0.35, dBack);
            float endFade   = smoothstep(tRange, tRange * 0.42, dBack);
            float coneW     = 1.45 + max(dBack, 0.0) * 0.36;
            float latAtt    = exp(-lat2 / max(0.8, coneW * coneW * 0.52));
            float vertAtt   = exp(-(dy * dy) / 4.2);
            float fwdAtt    = exp(-max(dBack, 0.0) * (2.15 / tRange)) * startFade * endFade;
            float redPool   = latAtt * vertAtt * fwdAtt * uPlayerTail.w;
            vec3 redCol     = vec3(1.65, 0.14, 0.08);
            if (roadMask > 0.01) {
                float dryGlow = mix(0.42, 0.92, clamp(nightF + duskF * 0.65, 0.0, 1.0));
                float wetMul  = (wetness > 0.02) ? (glossy * (0.40 + 0.95 * roadFresnel) * aniso * surfScale * roadMask) : 0.0;
                lit += base.rgb * redCol * redPool * dryGlow + redCol * redPool * (0.18 + 0.82 * wetMul);
            } else {
                lit += base.rgb * redCol * redPool * 0.38;
            }
        }
    }
    if (uAheadTail.w > 0.02 && roadMask > 0.01) {
        vec3 dA = fragWorldPos - uAheadTail.xyz;
        float dA2 = dot(dA.xz, dA.xz);
        if (dA2 < 100.0) {
            float aPool = exp(-dA2 / 22.0) * smoothstep(100.0, 42.0, dA2) * uAheadTail.w;
            float dryGlow = mix(0.32, 0.72, clamp(nightF + duskF * 0.65, 0.0, 1.0));
            lit += base.rgb * vec3(1.55, 0.14, 0.08) * aPool * dryGlow;
        }
    }

    // Explosions, muzzle flashes and rocket motors light everything around them
    for (int i = 0; i < 4; ++i) {
        if (uFlashPos[i].w < 0.1) break;
        vec3  tf = uFlashPos[i].xyz - fragWorldPos;
        float df = length(tf);
        float fa = clamp(1.0 - df / uFlashPos[i].w, 0.0, 1.0);
        if (uOccN > 0 && fa > 0.02) fa *= sqrt(carShadow(fragWorldPos, uFlashPos[i].xyz));
        lit += (base.rgb * 0.92 + 0.030) * uFlashCol[i] * fa * fa * (0.30 + 0.70 * max(dot(N, tf / max(df, 0.05)), 0.0));
    }

    // Dynamic exponential atmospheric fog & rain/snow-driven visibility reduction (distance + altitude)
    float precipVis  = max(rainInt * 0.94, snowInt * 0.98);
    float visAtten   = clamp(max(fogDens, precipVis) + fogDens * precipVis * 0.20, 0.0, 1.0);
    float fogStart   = mix(215.0, 6.0, pow(visAtten, 0.62));
    float fogRate    = mix(0.00085, 0.0150, visAtten * visAtten * 0.72 + visAtten * 0.28);
    float fogExp     = mix(1.65, 1.15, visAtten);
    float heightRate = mix(0.012, 0.024, visAtten);
    float heightFade = exp(-max(fragWorldPos.y - 5.0, 0.0) * heightRate);
    float fogFactor  = 1.0 - exp(-pow(max(dist - fogStart, 0.0) * fogRate, fogExp));
    float maxFog     = mix(0.82, 0.98, visAtten);
    float fog        = clamp(fogFactor * (mix(0.65, 0.56, visAtten) + mix(0.35, 0.44, visAtten) * heightFade), 0.0, maxFog);
    // Self-illuminated skyline lights & beacons punch softly through night horizon haze
    if (matMode > 1.5 && matMode < 2.5) {
        fog *= (1.0 - artifOn * 0.48);
    }

    if (adv && matMode > 1.5 && matMode < 2.5) lit = mix(lit, mix(vec3(dot(base.rgb, vec3(0.33))), base.rgb, 0.30) * 0.62, dayF * (1.0 - artifOn) * 0.88); // Tubes look off in full daylight
    vec3 col = mix(lit, uFogColor, fog);

    // Filmic tone mapping + Day/Dusk/Night eye-adaptation exposure + weather-adapted saturation
    float baseExp  = mix(mix(1.18, 1.08, dayF), 1.12, duskF);
    float exposure = mix(baseExp, baseExp * 0.74, clamp(rainInt * 0.80 + overcast * 0.18 * (1.0 - snowInt * 0.85), 0.0, 1.0));
    col = acesToneMap(col * exposure);
    float luma = dot(col, vec3(0.299, 0.587, 0.114));
    float sat  = mix(mix(1.04, 1.12, dayF + duskF * 0.4), 0.86, clamp(overcast * 0.65 + rainInt * 0.35 + fogDens * 0.20 + snowInt * 0.35, 0.0, 1.0));
    col = clamp(mix(vec3(luma), col, sat), 0.0, 1.0);
    if (adv) col += max(lit - 1.35, vec3(0.0)) * 0.55 * (1.0 - fog); // Real highlights go past white and feed the glow

    // Optional comic halftone dots: very discreet, deepest shadow zones only and close range only
    if (uStyle.x > 0.5 && uStyle.z > 0.01 && !isWater) {
        float shadeL = dot(col, vec3(0.299, 0.587, 0.114));
        float darkMask = 1.0 - smoothstep(0.05, 0.19, shadeL);
        float hfade = 1.0 - smoothstep(14.0, 46.0, dist);
        if (darkMask > 0.01 && hfade > 0.01) {
            float ang = 0.785398;
            float cs = cos(ang), sn = sin(ang);
            vec2 sp = gl_FragCoord.xy / max(3.0, uStyle.z * 1.7);
            vec2 gp = vec2(cs * sp.x - sn * sp.y, sn * sp.x + cs * sp.y);
            float rad = length(fract(gp) - 0.5);
            float dotR = 0.13 * sqrt(clamp(darkMask, 0.0, 1.0));
            float dots = 1.0 - smoothstep(dotR - 0.06, dotR + 0.06, rad);
            col = mix(col, col * 0.74, dots * darkMask * hfade * clamp(uStyle.w, 0.0, 1.0) * 0.55);
        }
    }

    // Wet city ground: lets the mirrored city drawn underneath show through (Fresnel + puddles)
    float outA = cityFacade ? 1.0 : base.a;
    if (cityGround) {
        outA = 1.0;
        if (!adv && retroRefl > 0.01 && fragNormal.y > 0.9 && fragTexCoord.x < 1.5 && fragTexCoord.y > -0.1 && fragTexCoord.y < 0.3) {
            float fr   = pow(1.0 - max(V.y, 0.0), 3.0);
            float pool = smoothstep(0.40, 0.62, fbm2(fragWorldPos.xz * 0.13)) * (0.80 + 0.20 * noise2D(fragWorldPos.xz * 6.0)); // Irregular puddles, broken up by the grain
            outA = 1.0 - clamp(retroRefl * (0.12 + 0.88 * fr) * (0.20 + 0.80 * pool) * (1.0 - 0.7 * paintMask), 0.0, 0.70);
        }
    }
    finalColor = vec4(col, outA);
}
)";

// ============================================================================
// Ink outline shader (inverted hull: back faces extruded along the normal) & post-process shader
// ============================================================================
const char* kInkVS = R"(
#version 330
in vec3 vertexPosition;
in vec3 vertexNormal;

uniform mat4 mvp;
uniform mat4 matModel;
uniform vec3 uCamPos;
uniform vec4 uInkParams; // x=thickness (m), y=distRef, z=minScale, w=maxScale

out float vDist;

void main() {
    vec3 wp = (matModel * vec4(vertexPosition, 1.0)).xyz;
    vDist = length(uCamPos - wp);
    float sc = clamp(vDist / max(0.01, uInkParams.y), uInkParams.z, uInkParams.w);
    // Rigid body matrices keep local-normal extrusion equal to world-space meters (guard zero normals against NaN)
    float nLen = length(vertexNormal);
    vec3 nDir = (nLen > 1e-5) ? (vertexNormal / nLen) : vec3(0.0);
    vec3 p = vertexPosition + nDir * (uInkParams.x * sc);
    gl_Position = mvp * vec4(p, 1.0);
}
)";

const char* kInkFS = R"(
#version 330
in float vDist;
uniform vec4 uInkColor; // rgb = ink color
uniform vec4 uInkFade;  // x = fadeStart, y = fadeEnd, z = alpha
out vec4 finalColor;

void main() {
    float fade = 1.0 - smoothstep(uInkFade.x, uInkFade.y, vDist);
    float a = uInkFade.z * fade;
    if (a < 0.01) discard;
    finalColor = vec4(uInkColor.rgb, a);
}
)";

const char* kFxVS = R"(
#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;

uniform mat4 mvp;

out vec2 fragTexCoord;
out vec4 fragColor;

void main() {
    fragTexCoord = vertexTexCoord;
    fragColor    = vertexColor;
    gl_Position  = mvp * vec4(vertexPosition, 1.0);
}
)";

// Analytical GLSL 330 FX billboard shader:
//   uFxMode 0: Pure Gaussian radial glow (balloon night-glow, flare torch, nav lights)
//   uFxMode 1: Aviation anti-collision strobe / camera flash (hot core + subtle star flare)
//   uFxMode 2: Procedural 4-octave volumetric FBM smoke puff (zero square edges, 3D self-shading)
const char* kFxFS = R"(
#version 330
in vec2 fragTexCoord;
in vec4 fragColor;

uniform float uFxMode;
uniform float uFxTime;
uniform sampler2D uFxDepth;
uniform vec4 uFxZone;    // Mode 6: length, half width, warning 0..1, 1 = circle (length = radius, coordinates from the centre)
uniform vec4 uFxSoft;    // x=on, y=near, z=far
uniform vec4 uFxScreen;  // xy=1/size
uniform vec4 uFxLight;   // Light direction in view space, w=strength
uniform vec3 uFxLightCol;

// Particles fade out where they touch the scene instead of being cut by it
float softEdge(float width) {
    if (uFxSoft.x < 0.5) return 1.0;
    float d = texture(uFxDepth, gl_FragCoord.xy * uFxScreen.xy).r * 2.0 - 1.0, f = gl_FragCoord.z * 2.0 - 1.0;
    float k = 2.0 * uFxSoft.y * uFxSoft.z, s = uFxSoft.z + uFxSoft.y, r = uFxSoft.z - uFxSoft.y;
    return clamp((k / (s - d * r) - k / (s - f * r)) / width, 0.0, 1.0);
}

out vec4 finalColor;

float fxHash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float fxNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = fxHash(i);
    float b = fxHash(i + vec2(1.0, 0.0));
    float c = fxHash(i + vec2(0.0, 1.0));
    float d = fxHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fxFbm(vec2 p) {
    float v = 0.0;
    float a = 0.52;
    mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    for (int i = 0; i < 4; ++i) {
        v += a * fxNoise(p);
        p = rot * p * 2.04 + vec2(17.1, 31.7);
        a *= 0.50;
    }
    return v;
}

// Mode 3: animated advert. The integer part of u selects the film
vec3 fxAdvert(vec2 uv, float seed, vec3 tint) {
    float slot = floor(uFxTime / 6.0 + seed * 0.37);
    float loc  = fract(uFxTime / 6.0 + seed * 0.37);
    float h  = fxHash(vec2(seed, slot)), k = floor(h * 5.0);
    vec3 cA  = mix(tint, vec3(1.0, 0.30, 0.62), step(0.6, fxHash(vec2(slot, seed + 3.0))));
    vec3 cB  = mix(vec3(0.05, 0.03, 0.14), cA * 0.25, 0.5);
    vec2 p   = uv * 2.0 - 1.0;
    vec3 c   = mix(cB, cB * 2.2, uv.y);
    if (k < 1.0) {                                       // Rising sun behind waves
        float d = length(p * vec2(1.5, 1.0) - vec2(0.0, 0.10));
        c = mix(c, vec3(1.0, 0.62, 0.25), smoothstep(0.62, 0.60, d) * step(0.18, fract(uv.y * 9.0 - uFxTime * 0.4)));
        c = mix(c, cA * 0.8, step(uv.y, 0.22 + 0.05 * sin(uv.x * 14.0 + uFxTime * 2.0)));
    } else if (k < 2.0) {                                // Running chevrons
        float w = fract(uv.x * 4.0 - abs(p.y) * 0.8 - uFxTime * 0.9);
        c = mix(c, cA, smoothstep(0.45, 0.50, w) * smoothstep(0.95, 0.90, w));
    } else if (k < 3.0) {                                // Equalizer
        float col = floor(uv.x * 16.0);
        float lv  = 0.15 + 0.75 * fxNoise(vec2(col * 1.7 + seed, uFxTime * 3.0));
        float on  = step(uv.y, lv) * step(0.18, fract(uv.x * 16.0)) * step(0.22, fract(uv.y * 14.0));
        c = mix(c, mix(cA, vec3(1.0, 0.95, 0.6), uv.y), on);
    } else if (k < 4.0) {                                // Giant eye looking around
        vec2 g = p * vec2(1.4, 1.0) - vec2(0.35 * sin(uFxTime * 0.9), 0.0);
        float lid = 0.62 * (1.0 - pow(abs(p.x), 2.0)) * (1.0 - smoothstep(0.93, 0.97, fract(uFxTime * 0.31)));
        float eye = step(abs(p.y), lid);
        float ir  = length(g);
        vec3 e = mix(vec3(0.92), cA, smoothstep(0.50, 0.47, ir));
        e = mix(e, vec3(0.02), smoothstep(0.22, 0.20, ir));
        e = mix(e, vec3(1.0), smoothstep(0.08, 0.06, length(g - vec2(0.12, 0.14))));
        c = mix(c, e, eye);
    } else {                                             // Scrolling glyphs
        vec2 q = vec2(uv.x * 5.0 + uFxTime * 0.9, uv.y * 1.6 - 0.3);
        vec2 gc = floor(q), gf = floor(fract(q) * 7.0);
        float m = min(gf.x, 6.0 - gf.x);
        float on = step(0.48, fxHash(vec2(m, gf.y) + gc * 13.7 + seed)) * step(0.5, gf.x) * step(gf.x, 5.5) * step(0.0, q.y) * step(q.y, 1.0);
        c = mix(c, vec3(1.0, 0.96, 0.86), on);
        c = mix(c, cA, step(uv.y, 0.10) + step(0.92, uv.y));
    }
    c *= 0.86 + 0.14 * sin(uv.y * 260.0);                                                      // Scanlines
    c += cA * 0.25 * smoothstep(0.02, 0.0, abs(uv.y - fract(uFxTime * 0.23 + seed)));          // Refresh bar
    float cut = smoothstep(0.0, 0.03, loc) * smoothstep(1.0, 0.97, loc);
    return c * (0.35 + 0.65 * cut);
}

void main() {
    if (uFxMode > 5.5) {
        // Mode 6: place where a building is about to land. Coordinates in metres: along the fall, across it
        vec2  p    = fragTexCoord;
        float k    = uFxZone.z;
        float disc = step(0.5, uFxZone.w);
        float edge = mix(min(min(p.x, uFxZone.x - p.x), uFxZone.y - abs(p.y)), uFxZone.x - length(p), disc);
        if (edge < 0.0) discard;
        float w     = max(fwidth(p.x) + fwidth(p.y), 0.02);
        float s     = abs(fract((p.x + mix(-abs(p.y), p.y, disc)) * 0.22 - uFxTime * (0.25 + 0.55 * k)) * 2.0 - 1.0); // Chevrons running along the fall
        float line  = smoothstep(0.42 - w * 0.22, 0.42 + w * 0.22, s);
        float grain = 0.72 + 0.28 * fxFbm(p * 1.3);
        float beat  = 0.80 + 0.20 * sin(uFxTime * (6.0 + 9.0 * k));
        float rim   = exp(-edge * edge * 9.0) + 0.30 * exp(-edge * 0.9);
        float front = smoothstep(0.0, 6.0, uFxZone.x * k * 1.15 - mix(p.x, length(p), disc));                                 // Fills up as time runs out
        float a     = (line * (0.18 + 0.34 * k + 0.22 * front) + 0.10 + 0.14 * front) * grain * beat + rim * 0.95;
        vec3  c     = mix(vec3(0.95, 0.06, 0.02), vec3(1.0, 0.42, 0.08), clamp(rim * 0.7 + front * line * 0.5, 0.0, 1.0));
        finalColor  = vec4(c * (1.05 + 0.5 * rim), clamp(a * fragColor.a, 0.0, 0.96));
        return;
    }
    if (uFxMode > 4.5) {
        // Mode 5: muzzle star, a new shape for every seed
        vec2 seed = floor(fragTexCoord);
        vec2 uv   = clamp((fract(fragTexCoord) - 0.01) / 0.98, 0.0, 1.0) * 2.0 - 1.0;
        float r = length(uv), a = atan(uv.y, uv.x);
        float n = fxFbm(vec2(a * 2.2 + seed.x * 5.1, seed.x * 3.7));
        float ray = pow(abs(cos(a * 2.5 + seed.x)), 9.0) * 0.55 + n * 0.55;
        float f = clamp(1.0 - r / max(0.10, ray), 0.0, 1.0) + exp(-r * r * 26.0);
        f *= 1.0 - smoothstep(0.82, 1.0, r);
        if (f < 0.01) discard;
        finalColor = vec4(mix(fragColor.rgb, vec3(1.0, 0.97, 0.86), clamp(f * 0.9, 0.0, 1.0)), clamp(f * fragColor.a, 0.0, 1.0));
        return;
    }
    if (uFxMode > 3.5) {
        // Mode 4: burning gas. Alpha carries the heat left: white core, orange body, torn red edges
        vec2 seed = floor(fragTexCoord);
        vec2 uv   = clamp((fract(fragTexCoord) - 0.01) / 0.98, 0.0, 1.0) * 2.0 - 1.0;
        float r = length(uv);
        if (r > 1.0) discard;
        float n = fxFbm(uv * 1.9 + seed * 5.7 + vec2(0.0, -uFxTime * 0.9)) * 0.65 + fxFbm(uv * 4.3 - seed * 3.1 + vec2(uFxTime * 0.5, 0.0)) * 0.35;
        float heat = clamp((n * 2.15 - 0.46) * (1.0 - r * r) * (0.35 + 1.55 * fragColor.a) - (1.0 - fragColor.a) * 0.34, 0.0, 1.4);
        if (heat < 0.01) discard;
        vec3 c = mix(fragColor.rgb * vec3(0.55, 0.20, 0.12), fragColor.rgb, smoothstep(0.04, 0.34, heat));
        c = mix(c, vec3(1.0, 0.93, 0.74), smoothstep(0.62, 1.15, heat));
        finalColor = vec4(c * (1.0 + 0.9 * smoothstep(0.55, 1.2, heat)), clamp(heat * 2.0, 0.0, 1.0) * softEdge(0.7));
        return;
    }
    if (uFxMode > 2.5) {
        finalColor = vec4(clamp(fxAdvert(fract(fragTexCoord), floor(fragTexCoord.x), fragColor.rgb) * 1.05, 0.0, 1.0), 1.0);
        return;
    }
    if (uFxMode > 1.5) {
        // Mode 2: Volumetric FBM Smoke Puff (per-puff seed encoded in integer part of fragTexCoord)
        vec2 seed  = floor(fragTexCoord);
        vec2 local = clamp((fract(fragTexCoord) - 0.01) / 0.98, 0.0, 1.0);
        vec2 uv    = local * 2.0 - 1.0;
        float r2   = dot(uv, uv);
        if (r2 >= 1.0) discard;
        float r = sqrt(r2);

        vec2 p  = uv * 2.15 + seed * 7.31 + vec2(0.0, -uFxTime * 0.22);
        float n = fxFbm(p);
        float nUp = fxFbm(p + vec2(-0.18, 0.24));

        // Irregular fluffy cloud silhouette with guaranteed zero alpha at disc edge
        float edgeMask = smoothstep(0.98, 0.22, r + (n - 0.50) * 0.44);
        float softFall = 1.0 - r2;
        softFall *= softFall;
        float density = edgeMask * (0.48 + 0.62 * n) * (0.30 + 0.70 * softFall);
        float alpha = clamp(density * fragColor.a, 0.0, 1.0);
        if (alpha < 0.004) discard;

        // Subtle volumetric self-shading (lit upper billows + warm shadow fold)
        float shade = clamp(0.84 + (n - nUp) * 0.75 + uv.y * 0.11, 0.58, 1.16);
        vec3 smokeCol = fragColor.rgb * shade;
        if (uFxLight.w > 0.001) {
            // Round volume lit by the sun or the moon, light showing through the thin edges
            vec3 nS = normalize(vec3(uv + (vec2(n, nUp) - 0.5) * 1.1, 0.35 + sqrt(max(0.0, 1.0 - r2))));
            float dS = max(dot(nS, uFxLight.xyz), 0.0), thin = 1.0 - density;
            smokeCol = fragColor.rgb * (0.50 + 0.30 * uv.y) * mix(1.0, shade, 0.6) + (fragColor.rgb * 0.75 + 0.10) * uFxLightCol * uFxLight.w * (dS + 0.45 * thin * max(-uFxLight.z, 0.0));
        }
        finalColor = vec4(smokeCol, alpha * softEdge(1.4));
        return;
    }

    vec2 uv  = fragTexCoord * 2.0 - 1.0;
    float r2 = dot(uv, uv);
    if (r2 >= 1.0) discard;
    float edge = 1.0 - r2;

    if (uFxMode > 0.5) {
        // Mode 1: Piercing aviation anti-collision strobe / camera flash with subtle star spikes
        float halo   = exp(-r2 * 6.8) * edge * edge;
        float core   = exp(-r2 * 34.0);
        float spikeH = exp(-abs(uv.y) * 22.0) * exp(-abs(uv.x) * 2.8) * edge * edge;
        float spikeV = exp(-abs(uv.x) * 22.0) * exp(-abs(uv.y) * 2.8) * edge * edge;
        float inten  = halo * 0.80 + core * 1.15 + spikeH * 0.52 + spikeV * 0.34;
        float alpha  = clamp(inten * fragColor.a, 0.0, 1.0);
        if (alpha < 0.004) discard;
        vec3 col = mix(fragColor.rgb, vec3(1.0, 0.98, 0.94), clamp(core * 0.92 + (spikeH + spikeV) * 0.32, 0.0, 0.94));
        finalColor = vec4(col, alpha);
    } else {
        // Mode 0: Silky pure Gaussian halo (zero corners, warm center)
        float halo  = exp(-r2 * 5.6) * edge * edge;
        float core  = exp(-r2 * 24.0) * 0.58;
        float alpha = clamp((halo + core) * fragColor.a, 0.0, 1.0);
        if (alpha < 0.004) discard;
        vec3 col = mix(fragColor.rgb, vec3(1.0, 0.98, 0.92), clamp(core * 0.85, 0.0, 0.85));
        finalColor = vec4(col, alpha);
    }
}
)";

const char* kPostVS = R"(
#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;

uniform mat4 mvp;

out vec2 fragTexCoord;
out vec4 fragColor;

void main() {
    fragTexCoord = vertexTexCoord;
    fragColor = vertexColor;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

const char* kPostFS = R"(
#version 330
in vec2 fragTexCoord;
in vec4 fragColor;

uniform sampler2D texture0;
uniform float uMode;        // 0 = bright pass, 1 = blurH, 2 = blurV, 3 = composite, 4 = additive bloom
uniform vec2 uTexel;        // 1 / source size
uniform vec4 uBloomParams;  // x = threshold, y = knee, z = intensity, w = exposure
uniform vec4 uGrade;        // rgb = tint, w = saturation
uniform vec4 uFx;           // x = vignette, y = chroma (px), z = time, w = boost
uniform vec4 uRes;          // xy = scene res, zw = 1 / scene res
uniform sampler2D uGlowTex; // Glow added in the single pass of the light mode
uniform sampler2D uAux;     // rgb = light scattered by the air, a = ambient occlusion
uniform vec4 uAuxOn;        // x = on, y = contrast, z = film grain, w = highlight roll-off
uniform vec3 uShadowTint;   // Colour grading: tint of the dark tones, then of the bright ones
uniform vec3 uHighTint;

out vec4 finalColor;

vec3 acesToneMap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

void main() {
    int mode = int(uMode + 0.5);
    if (mode == 0) {
        // Selective bright pass (soft knee): keeps only luminous sources (lamps, LEDs, sparks, tail lights)
        vec3 c = texture(texture0, fragTexCoord).rgb;
        float l = luma(c);
        float knee = max(0.001, uBloomParams.y);
        float soft = clamp(l - uBloomParams.x + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 0.0001);
        float contrib = max(soft, l - uBloomParams.x) / max(l, 0.0001);
        finalColor = vec4(min(c, vec3(4.0)) * max(contrib, 0.0), 1.0);
    } else if (mode == 1 || mode == 2) {
        // Separable 9-tap Gaussian blur
        vec2 dir = (mode == 1) ? vec2(uTexel.x, 0.0) : vec2(0.0, uTexel.y);
        vec3 sum = texture(texture0, fragTexCoord).rgb * 0.227027;
        sum += texture(texture0, fragTexCoord + dir * 1.384615).rgb * 0.316216;
        sum += texture(texture0, fragTexCoord - dir * 1.384615).rgb * 0.316216;
        sum += texture(texture0, fragTexCoord + dir * 3.230769).rgb * 0.070270;
        sum += texture(texture0, fragTexCoord - dir * 3.230769).rgb * 0.070270;
        finalColor = vec4(sum, 1.0);
    } else if (mode == 3) {
        // Composite: radial chromatic aberration, subtle color grading & speed-reactive vignette
        // (ACES tone mapping is already applied once in kArcadeFS; never double-tonemap LDR!)
        vec2 uv = fragTexCoord;
        vec2 centered = uv - 0.5;
        float r2 = dot(centered, centered);
        vec2 off = centered * (uFx.y * 2.0 * uRes.z) * (0.35 + r2 * 2.8);
        vec3 scene;
        scene.r = texture(texture0, clamp(uv + off, 0.001, 0.999)).r;
        scene.g = texture(texture0, uv).g;
        scene.b = texture(texture0, clamp(uv - off, 0.001, 0.999)).b;
        if (uAuxOn.x > 0.5) {
            // Light sharpening: brings back the grain of the materials
            vec2 px = uRes.zw;
            vec3 around = texture(texture0, uv + vec2(px.x, 0.0)).rgb + texture(texture0, uv - vec2(px.x, 0.0)).rgb + texture(texture0, uv + vec2(0.0, px.y)).rgb + texture(texture0, uv - vec2(0.0, px.y)).rgb;
            scene = max(scene + clamp((scene - around * 0.25) * 0.55, -0.10, 0.10), vec3(0.0));
        }
        vec3 col = scene * uBloomParams.w;
        if (uAuxOn.x > 0.5) {
            vec4 aux = texture(uAux, uv); // The occlusion is already in the scene
            col = col + aux.rgb * (1.0 - 0.45 * clamp(col, 0.0, 1.0));
        }
        if (uAuxOn.y > 0.01) {
            // Filmic grading: contrast curve, split toning, soft highlights
            float lg = luma(col);
            col += uShadowTint * (1.0 - smoothstep(0.0, 0.45, lg)) + uHighTint * smoothstep(0.40, 1.0, lg);
            col = max(col, vec3(0.0));
            vec3 cc = clamp(col, 0.0, 1.0);
            vec3 curve = cc * cc * (3.0 - 2.0 * cc);
            col = mix(col, mix(curve, col, step(1.0, col)), uAuxOn.y);
            vec3 over = max(col - uAuxOn.w, vec3(0.0));
            col = min(col, vec3(uAuxOn.w)) + (1.0 - uAuxOn.w) * (1.0 - exp(-over / (1.0 - uAuxOn.w)));
        }
        float l = luma(col);
        col = mix(vec3(l), col, uGrade.w);
        col *= uGrade.rgb;
        float vig = 1.0 - uFx.x * smoothstep(0.08, 0.62, r2 * 1.85);
        col *= clamp(vig, 0.0, 1.0);
        float gr = fract(sin(dot(gl_FragCoord.xy + fract(uFx.z) * 61.0, vec2(12.9898, 78.233))) * 43758.5453) - 0.5;
        col += gr * (uAuxOn.z * (1.0 - 0.6 * luma(col)) + 1.0 / 255.0);       // Film grain, also hides the colour bands of the sky
        finalColor = vec4(clamp(col, 0.0, 1.0), 1.0);
    } else if (mode == 5) {
        // FXAA (luma-based edge smoothing) on the tone-mapped LDR scene
        vec2 uv = fragTexCoord;
        vec2 px = uTexel;
        vec3 rgbM  = texture(texture0, uv).rgb;
        vec3 rgbNW = texture(texture0, uv + vec2(-1.0, -1.0) * px).rgb;
        vec3 rgbNE = texture(texture0, uv + vec2( 1.0, -1.0) * px).rgb;
        vec3 rgbSW = texture(texture0, uv + vec2(-1.0,  1.0) * px).rgb;
        vec3 rgbSE = texture(texture0, uv + vec2( 1.0,  1.0) * px).rgb;
        float lM  = luma(rgbM);
        float lNW = luma(rgbNW);
        float lNE = luma(rgbNE);
        float lSW = luma(rgbSW);
        float lSE = luma(rgbSE);
        float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
        float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
        if (lMax - lMin > max(0.0312, lMax * 0.125)) {
            vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), ((lNW + lSW) - (lNE + lSE)));
            float dirReduce = max((lNW + lNE + lSW + lSE) * 0.25 * 0.125, 1.0 / 128.0);
            float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
            dir = clamp(dir * rcpDirMin, -8.0, 8.0) * px;
            vec3 rgbA = 0.5 * (texture(texture0, uv + dir * (1.0 / 3.0 - 0.5)).rgb
                             + texture(texture0, uv + dir * (2.0 / 3.0 - 0.5)).rgb);
            vec3 rgbB = rgbA * 0.5 + 0.25 * (texture(texture0, uv + dir * -0.5).rgb
                                           + texture(texture0, uv + dir * 0.5).rgb);
            float lB = luma(rgbB);
            finalColor = vec4((lB < lMin || lB > lMax) ? rgbA : rgbB, 1.0);
        } else {
            finalColor = vec4(rgbM, 1.0);
        }
    } else if (mode == 6) {
        // Light mode, everything at once: smooth edges, sharpening, tint, vignette and glow
        vec2 uv = fragTexCoord, px = uTexel;
        vec3 m = texture(texture0, uv).rgb;
        vec3 a = texture(texture0, uv + vec2(-0.75, -0.75) * px).rgb, b = texture(texture0, uv + vec2( 0.75, -0.75) * px).rgb;
        vec3 c = texture(texture0, uv + vec2(-0.75,  0.75) * px).rgb, d = texture(texture0, uv + vec2( 0.75,  0.75) * px).rgb;
        float lm = luma(m), la = luma(a), lb = luma(b), lc = luma(c), ld = luma(d);
        float lo = min(lm, min(min(la, lb), min(lc, ld))), hi = max(lm, max(max(la, lb), max(lc, ld)));
        vec3 col = m;
        if (hi - lo > max(0.05, hi * 0.20)) { // Along the edge
            vec2 dir = vec2((lc + ld) - (la + lb), (la + lc) - (lb + ld));
            dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + max((la + lb + lc + ld) * 0.03, 0.008)), -4.0, 4.0) * px;
            vec3 e = 0.5 * (texture(texture0, uv - dir * 0.25).rgb + texture(texture0, uv + dir * 0.25).rgb);
            float le = luma(e);
            col = (le < lo || le > hi) ? m : e;
        }
        // Brings back what the lower definition softened, never beyond the neighbours: no halo
        vec3 blur = (a + b + c + d) * 0.25;
        col = clamp(col + (m - blur) * 0.55, min(m, min(min(a, b), min(c, d))), max(m, max(max(a, b), max(c, d))));
        col *= uBloomParams.w;
        col = mix(vec3(luma(col)), col, uGrade.w) * uGrade.rgb;
        vec2  q = uv - 0.5;
        float vig = clamp(1.0 - uFx.x * smoothstep(0.08, 0.62, dot(q, q) * 1.85), 0.0, 1.0);
        col = clamp(col * vig, 0.0, 1.0) + clamp(texture(uGlowTex, uv).rgb * vig * uBloomParams.z, 0.0, 1.0);
        finalColor = vec4(clamp(col, 0.0, 1.0), 1.0);
    } else {
        // Additive bloom layer (same vignette so corners stay coherent)
        vec2 uv = fragTexCoord;
        vec2 centered = uv - 0.5;
        float r2 = dot(centered, centered);
        vec3 b = texture(texture0, uv).rgb;
        float vig = 1.0 - uFx.x * smoothstep(0.08, 0.62, r2 * 1.85);
        finalColor = vec4(clamp(b * vig * uBloomParams.z, 0.0, 1.0), 1.0);
    }
}
)";

// Dedicated procedural GLSL 330 sky dome shader: Day / Dusk / Night (stars + moon + city glow) x Weather!
const char* kSkyVS = R"(
#version 330
in vec3 vertexPosition;
uniform mat4 mvp;
out vec3 localDir;
void main() {
    localDir = vertexPosition;
    gl_Position = (mvp * vec4(vertexPosition, 1.0)).xyww; // At the very back: drawn after the city, only where it shows
}
)";

const char* kSkyFS = R"(
#version 330
in vec3 localDir;
uniform vec3 uLightDir;    // Active directional light (sun by day, moon by night)
uniform vec3 uSunTrueDir;  // True solar disc position (moves with timeOfDay, may dip below horizon)
uniform vec3 uMoonDir;     // True lunar disc position (moves across sky with timeOfDay)
uniform vec4 uCelestial;   // x=starRotRad, y=moonPhase, z=starBrightness, w=milkyWayStrength
uniform vec4 uSunParams;   // x=discOuterCos, y=discInnerCos, z=discIntensity, w=coronaIntensity
uniform vec4 uMoonParams;  // x=discOuterCos, y=discInnerCos, z=discIntensity, w=haloIntensity
uniform vec4 uSkyExtra;    // x=starPoleY, y=starPoleZ, z=moonEarthshine, w=cloudOcclStrength
uniform vec3 uFogColor;
uniform vec4 uWeather;     // x=wetness, y=fogDensity, z=rainIntensity, w=overcast
uniform vec4 uDayNight;    // x=dayFactor, y=duskFactor, z=nightFactor, w=urbanGlow
uniform vec4 uSnow;        // x=snowIntensity, y=snowAccum, z=0, w=0
uniform float uTime;
uniform float uRealistic;  // 0.0 = Standard, 1.0 = Realistic atmospheric sky

out vec4 finalColor;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise2D(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm3(vec2 p) {
    float v = 0.0;
    v += noise2D(p) * 0.56;
    v += noise2D(p * 2.07 + vec2(11.3, 27.9)) * 0.29;
    v += noise2D(p * 4.19 + vec2(37.1, 13.7)) * 0.15;
    return v;
}

float fbm4(vec2 p) {
    float v = 0.0;
    v += noise2D(p) * 0.52;
    v += noise2D(p * 2.04 + vec2(11.3, 27.9)) * 0.26;
    v += noise2D(p * 4.17 + vec2(37.1, 13.7)) * 0.14;
    v += noise2D(p * 8.31 + vec2(19.4, 53.2)) * 0.08;
    return v;
}

// Rodrigues 3D rotation for realistic celestial dome rotation around inclined pole
vec3 rotateAxis(vec3 v, vec3 axis, float ang) {
    float c = cos(ang);
    float s = sin(ang);
    return v * c + cross(axis, v) * s + axis * dot(axis, v) * (1.0 - c);
}

// Pole-free cube-face projection so rotating stars never stretch or pinch at zenith
vec2 cubeProject(vec3 p, out float faceId) {
    vec3 a = abs(p);
    if (a.x >= a.y && a.x >= a.z) {
        faceId = (p.x > 0.0) ? 0.0 : 1.0;
        return p.yz / max(a.x, 1e-4);
    } else if (a.y >= a.x && a.y >= a.z) {
        faceId = (p.y > 0.0) ? 2.0 : 3.0;
        return p.xz / max(a.y, 1e-4);
    } else {
        faceId = (p.z > 0.0) ? 4.0 : 5.0;
        return p.xy / max(a.z, 1e-4);
    }
}

vec3 evalStarLayer(vec2 uv, float faceId, float gridRes, float thresh, float wTime, float seedOff, float brightBoost) {
    vec2 g = uv * gridRes;
    vec2 cell = floor(g);
    vec2 f = fract(g) - 0.5;
    vec2 id = cell + vec2(faceId * 137.0 + seedOff, faceId * 71.0 - seedOff * 0.5);
    float rnd = hash21(id);
    if (rnd < thresh) return vec3(0.0);
    vec2 jitter = (vec2(hash21(id + 19.3), hash21(id + 71.7)) - 0.5) * 0.64;
    float dist = length(f - jitter);
    float mag = (rnd - thresh) / max(0.001, 1.0 - thresh);
    float rad = mix(0.10, 0.21, mag);
    float star = smoothstep(rad, 0.015, dist);
    float twinkle = 0.76 + 0.24 * sin(wTime * (1.7 + rnd * 4.2) + rnd * 95.0);
    float temp = hash21(id + 3.7);
    vec3 tint = (temp < 0.35) ? vec3(0.74, 0.86, 1.00)
              : (temp < 0.72) ? vec3(0.96, 0.97, 1.00)
                              : vec3(1.00, 0.90, 0.72);
    return tint * star * twinkle * (0.42 + 0.88 * mag) * brightBoost;
}

// Rotating multi-layer procedural star dome + subtle Milky Way band synchronized with timeOfDay
vec3 evalStarsAndMilkyWay(vec3 d, vec3 moonDir, float nightF, float duskF, float clearVis, float urbanGlow, float wTime) {
    float starVis = clamp(nightF + duskF * 0.22, 0.0, 1.0);
    if (starVis < 0.04 || clearVis < 0.04 || d.y < 0.025) return vec3(0.0);
    float elevFade = smoothstep(0.025, 0.24, d.y);
    float moonGlareMask = 1.0 - smoothstep(0.96, 0.999, max(dot(d, moonDir), 0.0)) * 0.85 * nightF;

    vec3 celPole = normalize(vec3(0.0, uSkyExtra.x, uSkyExtra.y));
    vec3 dStar = rotateAxis(d, celPole, uCelestial.x);
    float faceId = 0.0;
    vec2 uv = cubeProject(dStar, faceId);

    vec3 brightStars = evalStarLayer(uv, faceId, 52.0, 0.946, wTime, 11.0, 1.25) * starVis;
    vec3 faintStars  = evalStarLayer(uv, faceId, 118.0, 0.938, wTime, 63.0, 0.72) * nightF * (1.0 - urbanGlow * 0.32);

    vec3 mw = vec3(0.0);
    if (nightF > 0.15 && uCelestial.w > 0.005) {
        vec3 galNormal = normalize(vec3(0.58, 0.36, -0.73));
        float galLat = abs(dot(dStar, galNormal));
        float band = exp(-galLat * galLat * 26.0);
        float dust = fbm3(uv * 3.4 + vec2(faceId * 4.1, 2.3));
        float darkRift = smoothstep(0.32, 0.78, fbm3(uv * 7.2 + vec2(9.1, faceId * 2.7)));
        float mwAmt = band * smoothstep(0.30, 0.75, dust) * (0.45 + 0.55 * darkRift) * nightF * (1.0 - urbanGlow * 0.65);
        mw = vec3(0.46, 0.58, 0.86) * mwAmt * uCelestial.w;
    }

    return (brightStars * uCelestial.z + faintStars * uCelestial.z + mw) * clearVis * elevFade * moonGlareMask;
}

// Crisp phased Moon with procedural lunar maria, earthshine & cool silver atmospheric halo (night-only so dusk never shows two golden suns)
vec3 evalMoon(vec3 d, vec3 M, float nightF, float duskF, float dayF, float clearVis, float fogDens, float cloudOccl) {
    float moonAbove = smoothstep(-0.07, 0.04, M.y);
    if (moonAbove < 0.01) return vec3(0.0);
    float moonDot = max(dot(d, M), 0.0);
    if (moonDot < 0.70) return vec3(0.0);

    float timeVis = clamp(nightF * 1.08 + smoothstep(0.35, 0.90, nightF) * duskF * 0.22, 0.0, 1.0);
    float occl = 1.0 - cloudOccl * uSkyExtra.w;
    float moonVis = timeVis * moonAbove * clearVis * occl;
    if (moonVis < 0.008) return vec3(0.0);

    float haloBoost = 1.0 + fogDens * 0.45;
    float mHalo = pow(moonDot, 16.0) * uMoonParams.w * haloBoost * moonVis * (0.35 + 0.65 * nightF);
    float mGlow = pow(moonDot, 115.0) * (uMoonParams.w * 1.75) * moonVis;

    vec3 discCol = vec3(0.0);
    float discMask = smoothstep(uMoonParams.x, uMoonParams.y, moonDot);
    if (discMask > 0.001) {
        vec3 refAxis = (abs(M.y) < 0.94) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        vec3 mRight = normalize(cross(refAxis, M));
        vec3 mUp    = cross(M, mRight);
        float discRad = sqrt(max(1e-6, 1.0 - uMoonParams.x * uMoonParams.x));
        vec2 mUV = vec2(dot(d, mRight), dot(d, mUp)) / discRad;
        float r2 = dot(mUV, mUV);
        vec3 mN = vec3(mUV, sqrt(max(0.0, 1.0 - min(r2, 1.0))));
        float phaseAng = (1.0 - clamp(uCelestial.y, 0.15, 1.0)) * 3.14159265;
        vec3 phaseL = normalize(vec3(sin(phaseAng), 0.22 * sin(phaseAng), cos(phaseAng)));
        float lit = smoothstep(-0.08, 0.16, dot(mN, phaseL));
        float maria = fbm3(mUV * 3.0 + vec2(4.2, 1.7));
        float albedo = mix(0.66, 1.06, smoothstep(0.30, 0.72, maria));
        float limbDark = mix(0.82, 1.0, sqrt(max(0.0, 1.0 - min(r2, 1.0))));
        float shade = mix(uSkyExtra.z * nightF, 1.0, lit) * albedo * limbDark;
        vec3 moonTint = mix(vec3(0.88, 0.93, 1.00), vec3(0.84, 0.89, 0.96), smoothstep(0.28, 0.0, M.y));
        discCol = moonTint * discMask * shade * uMoonParams.z * moonVis;
    }

    vec3 haloTint = mix(vec3(0.72, 0.84, 1.00), vec3(0.66, 0.78, 0.94), smoothstep(0.24, 0.0, M.y));
    return haloTint * (mHalo + mGlow) + discCol;
}

// Crisp moving Sun with horizon reddening, limb softening & cloud occlusion
vec3 evalSun(vec3 d, vec3 S, float duskF, float fogDens, float overcast, float rainInt, float snowInt, float cloudOccl) {
    float sunAbove = smoothstep(-0.12, 0.045, S.y) * (1.0 - smoothstep(0.7, 1.0, uDayNight.z));
    if (sunAbove < 0.01) return vec3(0.0);
    float sunDot = max(dot(d, S), 0.0);
    if (sunDot < 0.65) return vec3(0.0);

    float sunVis = clamp(1.0 - overcast * 0.78 - rainInt * 0.94 - snowInt * 0.92 - fogDens * 0.42, 0.0, 1.0) * sunAbove;
    float sunClear = sunVis * (1.0 - cloudOccl * (uSkyExtra.w * 0.92));
    if (sunClear < 0.008) return vec3(0.0);

    float lowHorizon = smoothstep(0.32, -0.02, S.y);
    float aureole = pow(sunDot, 10.0) * 0.30 * sunClear;
    float corona  = pow(sunDot, 72.0) * uSunParams.w * sunClear;
    float disc    = smoothstep(uSunParams.x, uSunParams.y, sunDot) * uSunParams.z * sunClear;
    vec3 sunTint  = mix(vec3(1.02, 0.96, 0.84), vec3(1.30, 0.54, 0.18), max(duskF, lowHorizon * 0.85));
    sunTint       = mix(sunTint, vec3(0.94, 0.95, 0.98), fogDens * 0.48);
    return sunTint * (aureole + corona + disc);
}

void main() {
    vec3 d = normalize(localDir);
    vec3 L = normalize(uLightDir);
    vec3 S = normalize(uSunTrueDir);
    vec3 M = normalize(uMoonDir);
    float h = clamp(d.y, 0.0, 1.0);
    float fogDens   = uWeather.y;
    float rainInt   = uWeather.z;
    float overcast  = uWeather.w;
    float snowInt   = uSnow.x;
    float snowAcc   = uSnow.y;
    float snowT     = clamp(snowInt * 1.05 + snowAcc * 0.28, 0.0, 1.0);
    float dayF      = uDayNight.x;
    float duskF     = uDayNight.y;
    float nightF    = uDayNight.z;
    float urbanGlow = uDayNight.w;

    float sunDot   = max(dot(d, S), 0.0);
    float mistT    = clamp(overcast * 0.75 + fogDens * 0.60, 0.0, 1.0);
    float stormT   = clamp(rainInt * 1.08 + max(0.0, overcast - 0.78) * 1.25 * (1.0 - snowT * 0.85), 0.0, 1.0);
    float clearVis = clamp(1.0 - overcast * 0.82 - rainInt * 0.94 - snowInt * 0.94 - fogDens * 0.45, 0.0, 1.0);

    vec3 sky;
    float cloudOccl = 0.0;

    if (uRealistic > 0.5) {
        // === REALISTIC ATMOSPHERIC SCATTERING + MULTI-LAYER VOLUMETRIC CLOUDS ===
        float airMass = pow(1.0 - h, 2.35);

        vec3 clearZenith  = vec3(0.04, 0.23, 0.70);
        vec3 clearMid     = vec3(0.18, 0.50, 0.88);
        vec3 clearHoriz   = vec3(0.62, 0.81, 0.96);

        vec3 fogZenith    = vec3(0.42, 0.49, 0.58);
        vec3 fogMid       = vec3(0.57, 0.64, 0.72);
        vec3 fogHoriz     = vec3(0.71, 0.77, 0.83);

        vec3 rainZenith   = vec3(0.07, 0.09, 0.14);
        vec3 rainMid      = vec3(0.13, 0.17, 0.23);
        vec3 rainHoriz    = vec3(0.24, 0.29, 0.36);

        vec3 dayZen   = mix(mix(clearZenith, fogZenith, mistT), rainZenith, stormT);
        vec3 dayMid   = mix(mix(clearMid,    fogMid,    mistT), rainMid,    stormT);
        vec3 dayHor   = mix(mix(clearHoriz,  fogHoriz,  mistT), rainHoriz,  stormT);
        dayZen = mix(dayZen, vec3(0.62, 0.69, 0.77), snowT);
        dayMid = mix(dayMid, vec3(0.72, 0.78, 0.86), snowT);
        dayHor = mix(dayHor, vec3(0.79, 0.85, 0.91), snowT);

        // Dawn / Dusk vibrant golden-amber & rose-violet horizon palette
        vec3 duskZen  = mix(vec3(0.07, 0.10, 0.28), vec3(0.10, 0.11, 0.18), stormT);
        vec3 duskMid  = mix(vec3(0.36, 0.22, 0.38), vec3(0.18, 0.15, 0.20), stormT);
        vec3 duskHor  = mix(vec3(0.98, 0.44, 0.18), vec3(0.30, 0.20, 0.18), stormT);

        // Deep starry night palette (+ subtle warm urban skyglow near horizon on city circuits)
        vec3 nightZen = mix(vec3(0.010, 0.018, 0.052), vec3(0.022, 0.026, 0.045), stormT);
        vec3 nightMid = mix(vec3(0.022, 0.036, 0.092), vec3(0.045, 0.052, 0.078), stormT);
        vec3 nightHor = mix(vec3(0.048, 0.072, 0.146), vec3(0.18, 0.125, 0.145), urbanGlow * 0.72);
        nightHor      = mix(nightHor, vec3(0.07, 0.08, 0.11), stormT * 0.55);

        vec3 zenithCol = mix(mix(nightZen, dayZen, dayF), duskZen, duskF * 0.78);
        vec3 midCol    = mix(mix(nightMid, dayMid, dayF), duskMid, duskF * 0.85);
        vec3 horizCol  = mix(mix(nightHor, dayHor, dayF), duskHor, duskF * 0.88);

        sky = mix(zenithCol, midCol, smoothstep(0.62, 0.12, h));
        sky = mix(sky, horizCol, airMass);

        // Azimuthal Mie forward-scattering warmth toward true sun (dawn & sunset!)
        float sunAbove = smoothstep(-0.14, 0.06, S.y) * (1.0 - smoothstep(0.7, 1.0, nightF));
        float sunVis = clamp(1.0 - overcast * 0.76 - rainInt * 0.92 - snowInt * 0.90, 0.0, 1.0) * sunAbove;
        float mieGlow = pow(sunDot, mix(3.2, 2.4, duskF)) * (0.28 + 0.58 * airMass) * sunVis;
        vec3  warmScatter = mix(vec3(1.00, 0.84, 0.62), vec3(1.18, 0.42, 0.14), duskF);
        warmScatter = mix(warmScatter, vec3(0.86, 0.90, 0.95), fogDens * 0.6);
        sky += warmScatter * mieGlow * mix(0.36, 0.74, duskF);

        // Subtle urban horizon light pollution dome at night
        if (nightF > 0.05 && urbanGlow > 0.05) {
            float cityBand = pow(1.0 - h, 4.2) * urbanGlow * nightF;
            sky += vec3(0.24, 0.15, 0.12) * cityBand * (0.65 + 0.45 * overcast);
        }

        // Layer 1: High-altitude silky cirrus wisps + Layer 2: Multi-octave cumulus / storm nimbus
        if (d.y > 0.012) {
            vec2 cirrusUV = d.xz / (d.y + 0.32) * 2.10;
            vec2 warpC    = vec2(noise2D(cirrusUV * 1.4 + uTime * 0.008), noise2D(cirrusUV * 1.4 + vec2(4.7, 8.2)));
            float cirrus  = fbm3(cirrusUV * vec2(1.6, 0.75) + warpC * 0.55 + vec2(uTime * 0.010, uTime * 0.004));
            float cMask   = smoothstep(0.58, 0.86, cirrus) * smoothstep(0.012, 0.22, d.y) * (1.0 - stormT * 0.85);
            vec3 cColDay   = mix(vec3(0.95, 0.96, 1.0), vec3(1.0, 0.92, 0.80), pow(sunDot, 4.0) * sunVis);
            vec3 cColDusk  = vec3(1.05, 0.54, 0.30);
            vec3 cColNight = mix(vec3(0.08, 0.11, 0.20), vec3(0.18, 0.14, 0.18), urbanGlow);
            vec3 cCol = mix(mix(cColNight, cColDay, dayF), cColDusk, duskF * 0.88);
            sky = mix(sky, cCol, cMask * mix(0.24, 0.38, dayF + duskF * 0.6));

            vec2 cloudUV = d.xz / (d.y + 0.19) * 1.15;
            vec2 wind    = vec2(uTime * (0.018 + rainInt * 0.042), uTime * 0.009);
            vec2 warp    = vec2(fbm3(cloudUV * 0.75 + wind * 0.6), fbm3(cloudUV * 0.75 - wind * 0.4 + vec2(7.3, 13.1))) - 0.5;
            vec2 sampleP = cloudUV + wind + warp * 0.34;
            float dens   = fbm4(sampleP);
            float densSun = fbm4(sampleP + L.xz * 0.13);

            float cover   = clamp(0.24 + overcast * 0.74 + rainInt * 0.36 + snowInt * 0.30, 0.0, 1.0);
            float covLow  = mix(0.64, 0.20, cover);
            float covHigh = mix(0.88, 0.54, cover);
            float mask    = smoothstep(covLow, covHigh, dens) * smoothstep(0.012, 0.17, d.y);
            cloudOccl     = clamp(mask * mix(0.45, 0.98, cover) + cMask * 0.18, 0.0, 1.0);

            float lightFactor = clamp(0.55 + (dens - densSun) * 2.4, 0.0, 1.0);
            vec3 litTopDay   = mix(mix(vec3(1.00, 0.99, 0.97), vec3(0.66, 0.71, 0.78), mistT), vec3(0.30, 0.35, 0.42), stormT);
            vec3 shadeBotDay = mix(mix(vec3(0.60, 0.69, 0.82), vec3(0.38, 0.44, 0.52), mistT), vec3(0.08, 0.10, 0.15), stormT);
            vec3 litTopDusk  = mix(vec3(1.08, 0.56, 0.30), vec3(0.36, 0.24, 0.26), stormT);
            vec3 shadeBotDusk= mix(vec3(0.32, 0.18, 0.28), vec3(0.10, 0.08, 0.12), stormT);
            vec3 litTopNight = mix(vec3(0.09, 0.13, 0.22), vec3(0.16, 0.13, 0.17), urbanGlow);
            vec3 shadeBotNight=mix(vec3(0.03, 0.04, 0.08), vec3(0.11, 0.08, 0.10), urbanGlow);

            vec3 litTop   = mix(mix(litTopNight, litTopDay, dayF), litTopDusk, duskF * 0.85);
            vec3 shadeBot = mix(mix(shadeBotNight, shadeBotDay, dayF), shadeBotDusk, duskF * 0.85);

            vec3 cloudCol = mix(shadeBot, litTop, lightFactor * (1.0 - stormT * 0.45));
            float edgeThin = mask * (1.0 - smoothstep(covHigh, covHigh + 0.18, dens));
            float silver   = pow(sunDot, 7.0) * edgeThin * sunVis * 0.95;
            float moonSilver = pow(max(dot(d, M), 0.0), 9.0) * edgeThin * nightF * clearVis * 0.42;
            cloudCol += mix(vec3(1.05, 0.96, 0.82), vec3(1.30, 0.62, 0.26), duskF) * silver;
            cloudCol += vec3(0.72, 0.84, 1.00) * moonSilver;

            sky = mix(sky, cloudCol, mask * mix(0.58, 0.96, cover));
        }

        // Rotating Stars & Milky Way (masked by clouds, fog, rain, snow & urban glow)
        sky += evalStarsAndMilkyWay(d, M, nightF, duskF, clearVis * (1.0 - cloudOccl * uSkyExtra.w), urbanGlow, uTime);

        // Moving Sun & Phased Moon occluded by clouds & weather
        sky += evalSun(d, S, duskF, fogDens, overcast, rainInt, snowInt, cloudOccl);
        sky += evalMoon(d, M, nightF, duskF, dayF, clearVis, fogDens, cloudOccl);
    } else {
        // === STANDARD LIGHTWEIGHT ARCADE SKY (Day / Dusk / Night + Moving Sun, Moon & Stars) ===
        vec3 clearZenith  = vec3(0.05, 0.34, 0.85);
        vec3 clearMid     = vec3(0.22, 0.62, 0.96);
        vec3 clearHorizon = vec3(0.54, 0.84, 0.99);

        vec3 fogZenith    = vec3(0.45, 0.52, 0.60);
        vec3 fogMid       = vec3(0.59, 0.66, 0.73);
        vec3 fogHorizon   = vec3(0.70, 0.76, 0.82);

        vec3 rainZenith   = vec3(0.09, 0.11, 0.16);
        vec3 rainMid      = vec3(0.15, 0.19, 0.25);
        vec3 rainHorizon  = vec3(0.24, 0.29, 0.36);

        vec3 dayZen = mix(mix(clearZenith,  fogZenith,  mistT), rainZenith,  stormT);
        vec3 dayMid = mix(mix(clearMid,     fogMid,     mistT), rainMid,     stormT);
        vec3 dayHor = mix(mix(clearHorizon, fogHorizon, mistT), rainHorizon, stormT);
        dayZen = mix(dayZen, vec3(0.64, 0.71, 0.79), snowT);
        dayMid = mix(dayMid, vec3(0.73, 0.79, 0.86), snowT);
        dayHor = mix(dayHor, vec3(0.79, 0.85, 0.91), snowT);

        vec3 duskZen = vec3(0.10, 0.14, 0.34);
        vec3 duskMid = vec3(0.44, 0.26, 0.40);
        vec3 duskHor = vec3(0.96, 0.48, 0.22);

        vec3 nightZen = vec3(0.012, 0.022, 0.066);
        vec3 nightMid = vec3(0.028, 0.046, 0.110);
        vec3 nightHor = mix(vec3(0.056, 0.082, 0.160), vec3(0.18, 0.13, 0.15), urbanGlow * 0.7);

        vec3 zenithCol  = mix(mix(nightZen, dayZen, dayF), duskZen, duskF * 0.78);
        vec3 midCol     = mix(mix(nightMid, dayMid, dayF), duskMid, duskF * 0.84);
        vec3 horizonCol = mix(mix(nightHor, dayHor, dayF), duskHor, duskF * 0.86);

        sky = mix(horizonCol, midCol, smoothstep(0.0, 0.28, h));
        sky = mix(sky, zenithCol, smoothstep(0.18, 0.80, h));

        if (d.y > 0.015) {
            vec2 cloudUV = d.xz / (d.y + 0.22) * 1.35;
            vec2 wind = vec2(uTime * (0.016 + rainInt * 0.036), uTime * 0.008);
            float c1 = fbm3(cloudUV + wind);
            float c2 = fbm3(cloudUV * 2.15 - wind * 0.75 + vec2(5.2, 9.4));
            float clouds = c1 * 0.70 + c2 * 0.30;

            float cover   = clamp(overcast * 0.88 + rainInt * 0.42 + snowInt * 0.34, 0.0, 1.0);
            float covLow  = mix(0.68, 0.22, cover);
            float covHigh = mix(0.92, 0.58, cover);
            float mask    = smoothstep(covLow, covHigh, clouds) * smoothstep(0.015, 0.20, d.y);
            cloudOccl     = clamp(mask * mix(0.42, 0.95, cover), 0.0, 1.0);

            vec3 cTopDay   = mix(mix(vec3(0.97, 0.98, 1.00), vec3(0.62, 0.68, 0.75), mistT), vec3(0.28, 0.32, 0.39), stormT);
            vec3 cBotDay   = mix(mix(vec3(0.78, 0.85, 0.94), vec3(0.42, 0.48, 0.55), mistT), vec3(0.09, 0.11, 0.16), stormT);
            vec3 cTopNight = mix(vec3(0.09, 0.12, 0.21), vec3(0.16, 0.13, 0.17), urbanGlow);
            vec3 cBotNight = vec3(0.04, 0.05, 0.10);
            vec3 cloudTop  = mix(mix(cTopNight, cTopDay, dayF), vec3(1.0, 0.56, 0.32), duskF * 0.82);
            vec3 cloudBot  = mix(mix(cBotNight, cBotDay, dayF), vec3(0.38, 0.22, 0.30), duskF * 0.82);

            float belly = smoothstep(0.32, 0.78, c2);
            vec3 cloudCol = mix(cloudTop, cloudBot, belly * (0.32 + 0.68 * stormT));
            float cloudAlpha = mask * mix(0.44, 0.95, cover);
            sky = mix(sky, cloudCol, cloudAlpha);
        }

        sky += evalStarsAndMilkyWay(d, M, nightF, duskF, clearVis * (1.0 - cloudOccl * uSkyExtra.w), urbanGlow, uTime);
        sky += evalSun(d, S, duskF, fogDens, overcast, rainInt, snowInt, cloudOccl);
        sky += evalMoon(d, M, nightF, duskF, dayF, clearVis, fogDens, cloudOccl);
    }

    // Seamless horizon fog band matching terrain/road fog color (kept tighter in clear weather so low sunset/moon shine through!)
    float visAtten = clamp(max(fogDens, max(rainInt * 0.94, snowInt * 0.98)), 0.0, 1.0);
    float bandTop  = mix(0.065, 0.56, visAtten);
    float fogBlend = 1.0 - smoothstep(-0.02, bandTop, d.y);
    sky = mix(sky, uFogColor, fogBlend);

    sky = max(sky, vec3(0.0));
    finalColor = vec4(sky, 1.0);
}
)";

} // namespace

void Renderer::BuildLightingShader() {
    lightingShader_ = gfx::LoadShader(kArcadeVS, kArcadeFS);
    if (lightingShader_.id > 0) bg::OnGpu([&] {
        gfx::InitLit(lightingShader_, kArcadeVS, kArcadeFS, [this](Shader s) { real_.SetupLightingShader(s); });
        lightingShader_.locs[SHADER_LOC_MATRIX_MODEL]  = GetShaderLocation(lightingShader_, "matModel");
        lightingShader_.locs[SHADER_LOC_MATRIX_NORMAL] = GetShaderLocation(lightingShader_, "matNormal");
        locLightDir_         = GetShaderLocation(lightingShader_, "uLightDir");
        locCamPos_           = GetShaderLocation(lightingShader_, "uCamPos");
        locFogColor_         = GetShaderLocation(lightingShader_, "uFogColor");
        locWeather_          = GetShaderLocation(lightingShader_, "uWeather");
        locWeatherExtra_     = GetShaderLocation(lightingShader_, "uWeatherExtra");
        locRenderFlags_      = GetShaderLocation(lightingShader_, "uRenderFlags");
        locDayNight_         = GetShaderLocation(lightingShader_, "uDayNight");
        locHeadlightPos_     = GetShaderLocation(lightingShader_, "uHeadlightPos");
        locHeadlightDir_     = GetShaderLocation(lightingShader_, "uHeadlightDir");
        locHeadlightParams_  = GetShaderLocation(lightingShader_, "uHeadlightParams");
        locHeadlightState_   = GetShaderLocation(lightingShader_, "uHeadlightState");
        locPlayerTail_       = GetShaderLocation(lightingShader_, "uPlayerTail");
        locPlayerTailDir_    = GetShaderLocation(lightingShader_, "uPlayerTailDir");
        locAheadTail_        = GetShaderLocation(lightingShader_, "uAheadTail");
        locStreetLights_     = GetShaderLocation(lightingShader_, "uStreetLights");
        if (locStreetLights_ < 0) locStreetLights_ = GetShaderLocation(lightingShader_, "uStreetLights[0]");
        locStreetLightColor_ = GetShaderLocation(lightingShader_, "uStreetLightColor");
        locStyle_            = GetShaderLocation(lightingShader_, "uStyle");
        locSnow_             = GetShaderLocation(lightingShader_, "uSnow");
        locCarDamage_        = GetShaderLocation(lightingShader_, "uCarDamage");
        locCarDamageFx_      = GetShaderLocation(lightingShader_, "uCarDamageFx");
        locCarPaint_         = GetShaderLocation(lightingShader_, "uCarPaint");
        locCarColB_          = GetShaderLocation(lightingShader_, "uCarColB");
        locCarColC_          = GetShaderLocation(lightingShader_, "uCarColC");
        locCarLines_         = GetShaderLocation(lightingShader_, "uCarLines");
        locFlashPos_         = GetShaderLocation(lightingShader_, "uFlashPos");
        locFlashCol_         = GetShaderLocation(lightingShader_, "uFlashCol");
        locBite_   = GetShaderLocation(lightingShader_, "uBite");     locHoles_ = GetShaderLocation(lightingShader_, "uHoles");
    locHoleN_  = GetShaderLocation(lightingShader_, "uHoleN");    locFacade_ = GetShaderLocation(lightingShader_, "uFacade");
    locSlice_  = GetShaderLocation(lightingShader_, "uSlice");    locClip_ = GetShaderLocation(lightingShader_, "uClip");
    locShadow_ = GetShaderLocation(lightingShader_, "uShadow");   locReal_ = GetShaderLocation(lightingShader_, "uReal");
        locScreen_ = GetShaderLocation(lightingShader_, "uScreen");   locOccN_ = GetShaderLocation(lightingShader_, "uOccN");
        locShVP_[0] = GetShaderLocation(lightingShader_, "uShVP0");   locShVP_[1] = GetShaderLocation(lightingShader_, "uShVP1");
        locOccC_ = GetShaderLocation(lightingShader_, "uOccC");       locOccF_ = GetShaderLocation(lightingShader_, "uOccF");
        locOccU_ = GetShaderLocation(lightingShader_, "uOccU");       locGlowP_ = GetShaderLocation(lightingShader_, "uGlowP");

        sunDir_ = Vector3Normalize(Vector3{ 0.55f, 0.82f, 0.38f });
        Vector3 fogCol{ 0.42f, 0.78f, 0.99f };
        float zero4[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        float dayInit[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
        float slInit[64] = {};
        float slCol[4] = { 1.12f, 0.96f, 0.74f, kDayNight.streetLightRange };
        float hlParams[4] = {
            kDayNight.headlightRoadRange, kDayNight.headlightSpillRange,
            kDayNight.headlightRoadDecay, kDayNight.headlightSpillDecay
        };
        float hlStateInit[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
        Vector3 zero3{ 0.0f, 0.0f, 0.0f };
        Vector3 fwd3{ 0.0f, 0.0f, 1.0f };
        gfx::SetLit(locLightDir_,         &sunDir_,  SHADER_UNIFORM_VEC3);
        gfx::SetLit(locFogColor_,         &fogCol,   SHADER_UNIFORM_VEC3);
        gfx::SetLit(locWeather_,          zero4,     SHADER_UNIFORM_VEC4);
        gfx::SetLit(locWeatherExtra_,     zero4,     SHADER_UNIFORM_VEC4);
        gfx::SetLit(locRenderFlags_,      zero4,     SHADER_UNIFORM_VEC4);
        gfx::SetLit(locDayNight_,         dayInit,   SHADER_UNIFORM_VEC4);
        gfx::SetLit(locHeadlightPos_,     &zero3,    SHADER_UNIFORM_VEC3);
        gfx::SetLit(locHeadlightDir_,     &fwd3,     SHADER_UNIFORM_VEC3);
        gfx::SetLit(locHeadlightParams_,  hlParams,  SHADER_UNIFORM_VEC4);
        if (locHeadlightState_ >= 0) gfx::SetLit(locHeadlightState_, hlStateInit, SHADER_UNIFORM_VEC4);
        gfx::SetLit(locPlayerTail_,       zero4,     SHADER_UNIFORM_VEC4);
        gfx::SetLit(locPlayerTailDir_,    zero4,     SHADER_UNIFORM_VEC4);
        gfx::SetLit(locAheadTail_,        zero4,     SHADER_UNIFORM_VEC4);
        if (locCarDamage_ >= 0)   gfx::SetLit(locCarDamage_,   zero4, SHADER_UNIFORM_VEC4);
        if (locCarDamageFx_ >= 0) gfx::SetLit(locCarDamageFx_, zero4, SHADER_UNIFORM_VEC4);
        if (locStreetLights_ >= 0) {
            gfx::SetLit(locStreetLights_, slInit, SHADER_UNIFORM_VEC4, 16);
        }
        gfx::SetLit(locStreetLightColor_, slCol,    SHADER_UNIFORM_VEC4);
        if (locSnow_ >= 0) gfx::SetLit(locSnow_, zero4, SHADER_UNIFORM_VEC4);
        shaderLoaded_ = true;
    });

    skyShader_ = gfx::LoadShader(kSkyVS, kSkyFS);
    if (skyShader_.id > 0) bg::OnGpu([&] {
        locSkyLightDir_   = GetShaderLocation(skyShader_, "uLightDir");
        locSkySunTrueDir_ = GetShaderLocation(skyShader_, "uSunTrueDir");
        locSkyMoonDir_    = GetShaderLocation(skyShader_, "uMoonDir");
        locSkyCelestial_  = GetShaderLocation(skyShader_, "uCelestial");
        locSkySunParams_  = GetShaderLocation(skyShader_, "uSunParams");
        locSkyMoonParams_ = GetShaderLocation(skyShader_, "uMoonParams");
        locSkyExtra_      = GetShaderLocation(skyShader_, "uSkyExtra");
        locSkyFogColor_   = GetShaderLocation(skyShader_, "uFogColor");
        locSkyWeather_    = GetShaderLocation(skyShader_, "uWeather");
        locSkyDayNight_   = GetShaderLocation(skyShader_, "uDayNight");
        locSkyTime_       = GetShaderLocation(skyShader_, "uTime");
        locSkyRealistic_  = GetShaderLocation(skyShader_, "uRealistic");
        locSkySnow_       = GetShaderLocation(skyShader_, "uSnow");

        Vector3 fogCol{ 0.44f, 0.79f, 0.99f };
        Vector3 moonInit = Vector3Normalize(Vector3{ -0.25f, 0.72f, 0.52f });
        float zero4[4]    = { 0.0f, 0.0f, 0.0f, 0.0f };
        float dayInit[4]  = { 1.0f, 0.0f, 0.0f, 0.0f };
        float celInit[4]  = { kSky.starPhaseOffsetRad, kSky.moonPhase, kSky.starBrightness, kSky.milkyWayStrength };
        float sunPInit[4] = { kSky.sunDiscOuterCos, kSky.sunDiscInnerCos, kSky.sunDiscIntensity, kSky.sunCoronaIntensity };
        float moonPInit[4]= { kSky.moonDiscOuterCos, kSky.moonDiscInnerCos, kSky.moonDiscIntensity, kSky.moonHaloIntensity };
        float extraInit[4]= { kSky.starPoleY, kSky.starPoleZ, kSky.moonEarthshine, kSky.cloudOcclStrength };
        float t0 = 0.0f;
        SetShaderValue(skyShader_, locSkyLightDir_,   &sunDir_,  SHADER_UNIFORM_VEC3);
        SetShaderValue(skyShader_, locSkySunTrueDir_, &sunDir_,  SHADER_UNIFORM_VEC3);
        if (locSkyMoonDir_ >= 0)    SetShaderValue(skyShader_, locSkyMoonDir_,    &moonInit,  SHADER_UNIFORM_VEC3);
        if (locSkyCelestial_ >= 0)  SetShaderValue(skyShader_, locSkyCelestial_,  celInit,    SHADER_UNIFORM_VEC4);
        if (locSkySunParams_ >= 0)  SetShaderValue(skyShader_, locSkySunParams_,  sunPInit,   SHADER_UNIFORM_VEC4);
        if (locSkyMoonParams_ >= 0) SetShaderValue(skyShader_, locSkyMoonParams_, moonPInit,  SHADER_UNIFORM_VEC4);
        if (locSkyExtra_ >= 0)      SetShaderValue(skyShader_, locSkyExtra_,      extraInit,  SHADER_UNIFORM_VEC4);
        SetShaderValue(skyShader_, locSkyFogColor_,   &fogCol,   SHADER_UNIFORM_VEC3);
        SetShaderValue(skyShader_, locSkyWeather_,    zero4,     SHADER_UNIFORM_VEC4);
        SetShaderValue(skyShader_, locSkyDayNight_,   dayInit,   SHADER_UNIFORM_VEC4);
        SetShaderValue(skyShader_, locSkyTime_,       &t0,       SHADER_UNIFORM_FLOAT);
        SetShaderValue(skyShader_, locSkyRealistic_,  &t0,       SHADER_UNIFORM_FLOAT);
        if (locSkySnow_ >= 0) SetShaderValue(skyShader_, locSkySnow_, zero4, SHADER_UNIFORM_VEC4);
        skyShaderLoaded_ = true;
    });
}

void Renderer::BuildStyleShaders() {
    // --- Ink outline shader (inverted hull, backfaces extruded along the normal) ---
    inkShader_ = gfx::LoadShader(kInkVS, kInkFS);
    if (inkShader_.id > 0) bg::OnGpu([&] {
        inkShader_.locs[SHADER_LOC_MATRIX_MVP]    = GetShaderLocation(inkShader_, "mvp");
        inkShader_.locs[SHADER_LOC_MATRIX_MODEL]  = GetShaderLocation(inkShader_, "matModel");
        locInkCamPos_ = GetShaderLocation(inkShader_, "uCamPos");
        locInkParams_ = GetShaderLocation(inkShader_, "uInkParams");
        locInkColor_  = GetShaderLocation(inkShader_, "uInkColor");
        locInkFade_   = GetShaderLocation(inkShader_, "uInkFade");
        Vector3 cam0{ 0.0f, 0.0f, 0.0f };
        float params[4] = { kCel.inkThickness, kCel.inkDistRef, kCel.inkMinScale, kCel.inkMaxScale };
        float inkCol[4] = { kCel.inkR / 255.0f, kCel.inkG / 255.0f, kCel.inkB / 255.0f, 1.0f };
        float inkFade[4] = { kCel.inkFadeStart, kCel.inkFadeEnd, kCel.inkAlpha, 1.0f };
        SetShaderValue(inkShader_, locInkCamPos_, &cam0,    SHADER_UNIFORM_VEC3);
        SetShaderValue(inkShader_, locInkParams_, params,   SHADER_UNIFORM_VEC4);
        SetShaderValue(inkShader_, locInkColor_,  inkCol,   SHADER_UNIFORM_VEC4);
        SetShaderValue(inkShader_, locInkFade_,   inkFade,  SHADER_UNIFORM_VEC4);
        inkShaderLoaded_ = true;
    });

    // --- Full-screen post-processing shader (bright pass / blur / ACES composite / additive bloom) ---
    postShader_ = gfx::LoadShader(kPostVS, kPostFS);
    if (postShader_.id > 0) bg::OnGpu([&] {
        postShader_.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(postShader_, "mvp");
        locPostMode_  = GetShaderLocation(postShader_, "uMode");
        locPostTexel_ = GetShaderLocation(postShader_, "uTexel");
        locPostBloom_ = GetShaderLocation(postShader_, "uBloomParams");
        locPostGrade_ = GetShaderLocation(postShader_, "uGrade");
        locPostFx_    = GetShaderLocation(postShader_, "uFx");
        locPostRes_   = GetShaderLocation(postShader_, "uRes");
        locPostAux_   = GetShaderLocation(postShader_, "uAuxOn");
        locPostShadowTint_ = GetShaderLocation(postShader_, "uShadowTint");
        locPostHighTint_   = GetShaderLocation(postShader_, "uHighTint");
        locPostGlowTex_    = GetShaderLocation(postShader_, "uGlowTex");
        float zero2[2] = { 0.0f, 0.0f };
        float zero4[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        float one4[4]  = { 1.0f, 1.0f, 1.0f, 1.0f };
        float mode0 = 0.0f;
        SetShaderValue(postShader_, locPostMode_,  &mode0, SHADER_UNIFORM_FLOAT);
        SetShaderValue(postShader_, locPostTexel_, zero2,  SHADER_UNIFORM_VEC2);
        SetShaderValue(postShader_, locPostBloom_, zero4,  SHADER_UNIFORM_VEC4);
        SetShaderValue(postShader_, locPostGrade_, one4,   SHADER_UNIFORM_VEC4);
        SetShaderValue(postShader_, locPostFx_,    zero4,  SHADER_UNIFORM_VEC4);
        SetShaderValue(postShader_, locPostRes_,   one4,   SHADER_UNIFORM_VEC4);
        postShaderLoaded_ = true;
    });

    // --- Dedicated analytical atmospheric FX billboard shader (halos, aviation strobes, volumetric FBM smoke) ---
    fxShader_ = gfx::LoadShader(kFxVS, kFxFS);
    if (fxShader_.id > 0 && fxShader_.id != rlGetShaderIdDefault()) bg::OnGpu([&] {
        fxShader_.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(fxShader_, "mvp");
        locFxMode_ = GetShaderLocation(fxShader_, "uFxMode");
        locFxTime_ = GetShaderLocation(fxShader_, "uFxTime");
        locFxSoft_ = GetShaderLocation(fxShader_, "uFxSoft");     locFxScreen_   = GetShaderLocation(fxShader_, "uFxScreen");
        locFxLight_ = GetShaderLocation(fxShader_, "uFxLight");   locFxLightCol_ = GetShaderLocation(fxShader_, "uFxLightCol");
        locFxZone_ = GetShaderLocation(fxShader_, "uFxZone");
        float zero = 0.0f;
        SetShaderValue(fxShader_, locFxMode_, &zero, SHADER_UNIFORM_FLOAT);
        SetShaderValue(fxShader_, locFxTime_, &zero, SHADER_UNIFORM_FLOAT);
        fxShaderLoaded_ = true;
    });
}

// Render target keeping values above white, with a 24-bit depth buffer
static RenderTexture2D LoadHdrTarget(int w, int h, bool depth) {
    RenderTexture2D rt{};
    rt.id = rlLoadFramebuffer();
    if (rt.id == 0) return rt;
    rt.texture = { rlLoadTexture(nullptr, w, h, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, 1), w, h, 1, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16 };
    rlEnableFramebuffer(rt.id);
    rlFramebufferAttach(rt.id, rt.texture.id, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (depth) {
        unsigned int rb = 0;
        glGenRenderbuffers(1, &rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        rlFramebufferAttach(rt.id, rb, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_RENDERBUFFER, 0);
        rt.depth = { rb, w, h, 1, 19 };
    }
    const bool ok = rlFramebufferComplete(rt.id);
    rlDisableFramebuffer();
    if (!ok) { UnloadRenderTexture(rt); return LoadRenderTexture(w, h); }
    return rt;
}

void Renderer::EnsurePostTargets(int width, int height, AntiAliasing aaMode) {
    if (width <= 0 || height <= 0) return;
    int w = std::max(64, width);
    int h = std::max(64, height);
    const bool sizeChanged = (!sceneReady_ || sceneRTWidth_ != w || sceneRTHeight_ != h);

    if (sizeChanged) {
        if (sceneRT_.id > 0) { UnloadRenderTexture(sceneRT_); sceneRT_ = RenderTexture2D{}; }
        if (aaRT_.id > 0)    { UnloadRenderTexture(aaRT_);    aaRT_    = RenderTexture2D{}; }
        if (bloomA_.id > 0)  { UnloadRenderTexture(bloomA_);  bloomA_  = RenderTexture2D{}; }
        if (bloomB_.id > 0)  { UnloadRenderTexture(bloomB_);  bloomB_  = RenderTexture2D{}; }
        UnloadMsaaTarget();
        sceneReady_ = false;
        allocatedAA_ = AntiAliasing::Off;
        if (!postShaderLoaded_) return;

        sceneRT_ = LoadHdrTarget(w, h, true);
        int div = std::max(1, kPost.bloomDivisor);
        int bw = std::max(16, w / div);
        int bh = std::max(16, h / div);
        bloomA_ = LoadHdrTarget(bw, bh, false);
        bloomB_ = LoadHdrTarget(bw, bh, false);
        sceneReady_ = (sceneRT_.id > 0 && bloomA_.id > 0 && bloomB_.id > 0);
        if (sceneReady_) {
            SetTextureFilter(sceneRT_.texture, TEXTURE_FILTER_BILINEAR);
            SetTextureFilter(bloomA_.texture,  TEXTURE_FILTER_BILINEAR);
            SetTextureFilter(bloomB_.texture,  TEXTURE_FILTER_BILINEAR);
            // Clamp all post-FX targets so Gaussian blur / CA / FXAA never bleed across opposite screen edges
            SetTextureWrap(sceneRT_.texture, TEXTURE_WRAP_CLAMP);
            SetTextureWrap(bloomA_.texture,  TEXTURE_WRAP_CLAMP);
            SetTextureWrap(bloomB_.texture,  TEXTURE_WRAP_CLAMP);
            sceneRTWidth_  = w;
            sceneRTHeight_ = h;
        }
    }

    if (!sceneReady_) return;

    // Lazy VRAM allocation: ONLY keep the active AA buffer (MSAA FBO OR FXAA RT, never both at once!)
    if (aaMode == AntiAliasing::FXAA) {
        if (msaaReady_) UnloadMsaaTarget();
        if (aaRT_.id == 0) {
            aaRT_ = LoadRenderTexture(w, h);
            if (aaRT_.id > 0) {
                SetTextureFilter(aaRT_.texture, TEXTURE_FILTER_BILINEAR);
                SetTextureWrap(aaRT_.texture,   TEXTURE_WRAP_CLAMP);
            }
        }
        allocatedAA_ = AntiAliasing::FXAA;
    } else if (aaMode == AntiAliasing::MSAA) {
        if (aaRT_.id > 0) { UnloadRenderTexture(aaRT_); aaRT_ = RenderTexture2D{}; }
        if (!msaaReady_) {
            BuildMsaaTarget(w, h);
        }
        allocatedAA_ = AntiAliasing::MSAA;
    } else {
        if (aaRT_.id > 0) { UnloadRenderTexture(aaRT_); aaRT_ = RenderTexture2D{}; }
        if (msaaReady_)   { UnloadMsaaTarget(); }
        allocatedAA_ = AntiAliasing::Off;
    }
}

void Renderer::UnloadMsaaTarget() {
    if (msaaDepthRbo_ != 0) { glDeleteRenderbuffers(1, &msaaDepthRbo_); msaaDepthRbo_ = 0; }
    if (msaaColorRbo_ != 0) { glDeleteRenderbuffers(1, &msaaColorRbo_); msaaColorRbo_ = 0; }
    if (msaaFbo_ != 0)      { glDeleteFramebuffers(1, &msaaFbo_);      msaaFbo_ = 0; }
    msaaReady_ = false;
}

void Renderer::BuildMsaaTarget(int width, int height) {
    UnloadMsaaTarget();
    GLint maxSamples = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    if (maxSamples < 2) return;
    const int samples = std::min(std::max(2, kPost.msaaSamples), static_cast<int>(maxSamples));

    glGenFramebuffers(1, &msaaFbo_);
    glGenRenderbuffers(1, &msaaColorRbo_);
    glBindRenderbuffer(GL_RENDERBUFFER, msaaColorRbo_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA16F, width, height);
    glGenRenderbuffers(1, &msaaDepthRbo_);
    glBindRenderbuffer(GL_RENDERBUFFER, msaaDepthRbo_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, msaaFbo_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msaaColorRbo_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, msaaDepthRbo_);
    const bool complete = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (!complete) {
        TraceLog(LOG_WARNING, "[MSAA] Multisampled framebuffer unavailable, MSAA mode disabled");
        UnloadMsaaTarget();
        return;
    }
    msaaReady_ = true;
    TraceLog(LOG_INFO, "[MSAA] Scene framebuffer %dx%d, %dx samples ready", width, height, samples);
}

void Renderer::RunPostPasses(const PostPassParams& pp, const Settings& settings) {
    if (!sceneReady_ || !postShaderLoaded_) return;
    const float SW = static_cast<float>(GetScreenWidth()), SH = static_cast<float>(GetScreenHeight()); // The 3D picture may be smaller than the screen
    const int W  = sceneRTWidth_;
    const int H  = sceneRTHeight_;
    const int BW = bloomA_.texture.width;
    const int BH = bloomA_.texture.height;
    const float sceneTexel[2] = { 1.0f / static_cast<float>(std::max(1, W)), 1.0f / static_cast<float>(std::max(1, H)) };
    const float bloomTexel[2] = { 1.0f / static_cast<float>(std::max(1, BW)), 1.0f / static_cast<float>(std::max(1, BH)) };
    const float bloomParams[4] = { kPost.bloomThreshold, kPost.bloomKnee, pp.bloom, kPost.exposure };
    const float grade[4] = { pp.tint[0], pp.tint[1], pp.tint[2], pp.sat };
    const float fx[4] = { pp.vignette, pp.chroma, pp.time, pp.boost };
    const float res[4] = { static_cast<float>(W), static_cast<float>(H), 1.0f / static_cast<float>(std::max(1, W)), 1.0f / static_cast<float>(std::max(1, H)) };

    // Upload per-frame post-FX uniforms ONCE (only mode & texel change between passes)
    SetShaderValue(postShader_, locPostBloom_, bloomParams, SHADER_UNIFORM_VEC4);
    SetShaderValue(postShader_, locPostGrade_, grade,       SHADER_UNIFORM_VEC4);
    SetShaderValue(postShader_, locPostFx_,    fx,          SHADER_UNIFORM_VEC4);
    SetShaderValue(postShader_, locPostRes_,   res,         SHADER_UNIFORM_VEC4);
    const float aux[4] = { pp.aux ? 1.0f : 0.0f, pp.contrast, pp.grain, 0.80f };
    SetShaderValue(postShader_, locPostAux_,        aux,           SHADER_UNIFORM_VEC4);
    SetShaderValue(postShader_, locPostShadowTint_, pp.shadowTint, SHADER_UNIFORM_VEC3);
    SetShaderValue(postShader_, locPostHighTint_,   pp.highTint,   SHADER_UNIFORM_VEC3);
    if (pp.aux) real_.BindAux();

    auto applyUniforms = [&](int mode, const float* texel) {
        float m = static_cast<float>(mode);
        SetShaderValue(postShader_, locPostMode_,  &m,    SHADER_UNIFORM_FLOAT);
        SetShaderValue(postShader_, locPostTexel_, texel, SHADER_UNIFORM_VEC2);
    };
    auto drawQuad = [&](Texture2D src, float srcW, float srcH, float dstW, float dstH) {
        Rectangle srcRec{ 0.0f, 0.0f, srcW, -srcH }; // negative height = upright RT sampling
        Rectangle dstRec{ 0.0f, 0.0f, dstW, dstH };
        DrawTexturePro(src, srcRec, dstRec, Vector2{ 0.0f, 0.0f }, 0.0f, WHITE);
    };

    rlDrawRenderBatchActive();

    // 1. Selective bright pass: scene -> bloomA (quarter-res)
    BeginTextureMode(bloomA_);
    ClearBackground(BLACK);
    BeginShaderMode(postShader_);
    applyUniforms(0, sceneTexel);
    drawQuad(sceneRT_.texture, static_cast<float>(W), static_cast<float>(H), static_cast<float>(BW), static_cast<float>(BH));
    EndShaderMode();
    EndTextureMode();

    // 2. Separable Gaussian blur: bloomA -> bloomB (H), bloomB -> bloomA (V)
    BeginTextureMode(bloomB_);
    ClearBackground(BLACK);
    BeginShaderMode(postShader_);
    applyUniforms(1, bloomTexel);
    drawQuad(bloomA_.texture, static_cast<float>(BW), static_cast<float>(BH), static_cast<float>(BW), static_cast<float>(BH));
    EndShaderMode();
    EndTextureMode();

    BeginTextureMode(bloomA_);
    ClearBackground(BLACK);
    BeginShaderMode(postShader_);
    applyUniforms(2, bloomTexel);
    drawQuad(bloomB_.texture, static_cast<float>(BW), static_cast<float>(BH), static_cast<float>(BW), static_cast<float>(BH));
    EndShaderMode();
    EndTextureMode();

    rlDrawRenderBatchActive();

    if (settings.lightMode) {
        BeginBlendMode(BLEND_ALPHA);
        ClearBackground(BLACK);
        const int unit = Realism::kUnitAux;
        SetShaderValue(postShader_, locPostGlowTex_, &unit, SHADER_UNIFORM_INT);
        glActiveTexture(GL_TEXTURE0 + unit); glBindTexture(GL_TEXTURE_2D, bloomA_.texture.id); glActiveTexture(GL_TEXTURE0);
        BeginShaderMode(postShader_);
        applyUniforms(6, sceneTexel);
        drawQuad(sceneRT_.texture, static_cast<float>(W), static_cast<float>(H), SW, SH);
        EndShaderMode();
        rlDrawRenderBatchActive();
        return;
    }

    const bool useFxaa = (settings.antialiasing == AntiAliasing::FXAA) && aaRT_.id > 0;
    if (useFxaa) {
        // 3a. Composite scene (CA + ACES + grading + vignette) into the LDR anti-aliasing buffer
        BeginTextureMode(aaRT_);
        ClearBackground(BLACK);
        BeginShaderMode(postShader_);
        applyUniforms(3, sceneTexel);
        drawQuad(sceneRT_.texture, static_cast<float>(W), static_cast<float>(H), static_cast<float>(W), static_cast<float>(H));
        EndShaderMode();
        EndTextureMode();
        rlDrawRenderBatchActive();
    }
    BeginBlendMode(BLEND_ALPHA);
    ClearBackground(BLACK);
    if (useFxaa) {
        // 3b. FXAA anti-aliasing from the LDR buffer to the screen
        BeginShaderMode(postShader_);
        applyUniforms(5, sceneTexel);
        drawQuad(aaRT_.texture, static_cast<float>(W), static_cast<float>(H), SW, SH);
        EndShaderMode();
    } else {
        // 3. Composite scene directly to the screen: CA + ACES + grading + vignette
        BeginShaderMode(postShader_);
        applyUniforms(3, sceneTexel);
        drawQuad(sceneRT_.texture, static_cast<float>(W), static_cast<float>(H), SW, SH);
        EndShaderMode();
    }

    // 4. Additive bloom layer
    BeginBlendMode(BLEND_ADDITIVE);
    BeginShaderMode(postShader_);
    applyUniforms(4, bloomTexel);
    drawQuad(bloomA_.texture, static_cast<float>(BW), static_cast<float>(BH), SW, SH);
    EndShaderMode();
    BeginBlendMode(BLEND_ALPHA);
    rlDrawRenderBatchActive();
}

void Renderer::SetRenderFlagsUniform(bool realistic, float carGloss, float materialMode, float retroReflect) const {
    if (!shaderLoaded_ || locRenderFlags_ < 0) return;
    const float rFlag = realistic ? 1.0f : 0.0f;
    if (uniformCacheReady_ &&
        lastRenderFlags_[0] == rFlag        && lastRenderFlags_[1] == carGloss &&
        lastRenderFlags_[2] == materialMode && lastRenderFlags_[3] == retroReflect) {
        return;
    }
    gfx::SetMaterial(materialMode, retroReflect);
    lastRenderFlags_[0] = rFlag;
    lastRenderFlags_[1] = carGloss;
    lastRenderFlags_[2] = materialMode;
    lastRenderFlags_[3] = retroReflect;
    gfx::SetLit(locRenderFlags_, lastRenderFlags_, SHADER_UNIFORM_VEC4);
}

void Renderer::SetCarDamageUniform(const DmCar* car) const {
    if (!shaderLoaded_) return;
    float d[4]  = { 0.0f, 0.0f, 0.0f, 0.0f };
    float fx[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    if (car) {
        d[0] = car->visDmgFront; d[1] = car->visDmgRear; d[2] = car->visDmgLeft; d[3] = car->visDmgRight;
        const float headMask = (car->visHlLBroken ? 1.0f : 0.0f) + (car->visHlRBroken ? 2.0f : 0.0f);
        const float rearDead = car->alive ? 0.0f : 1.0f;
        // Pristine cars all share {0,0,0,0}: no redundant upload
        if (d[0] + d[1] + d[2] + d[3] + car->visDmgEngine + headMask + rearDead > 0.004f) {
            fx[0] = car->visDmgEngine;
            fx[1] = static_cast<float>((car->id * 37) % 97) * 0.17f;
            fx[2] = headMask;
            fx[3] = rearDead;
        }
    }
    if (locCarDamage_ >= 0 && (!uniformCacheReady_ ||
        lastCarDmg_[0] != d[0] || lastCarDmg_[1] != d[1] || lastCarDmg_[2] != d[2] || lastCarDmg_[3] != d[3])) {
        std::memcpy(lastCarDmg_, d, sizeof(d));
        gfx::SetLit(locCarDamage_, d, SHADER_UNIFORM_VEC4);
    }
    if (locCarDamageFx_ >= 0 && (!uniformCacheReady_ ||
        lastCarDmgFx_[0] != fx[0] || lastCarDmgFx_[1] != fx[1] || lastCarDmgFx_[2] != fx[2] || lastCarDmgFx_[3] != fx[3])) {
        std::memcpy(lastCarDmgFx_, fx, sizeof(fx));
        gfx::SetLit(locCarDamageFx_, fx, SHADER_UNIFORM_VEC4);
    }
    uniformCacheReady_ = true;
}

void Renderer::SetCarPaintUniform(const CarLook& look, const Vector4& lines, const Vector2& flagTops, bool charred) const {
    if (!shaderLoaded_) return;
    const int tops = look.finish == kPaintFlag ? 512 * std::clamp(static_cast<int>(flagTops.x * 20.0f + 0.5f), 0, 63) + 32768 * std::clamp(static_cast<int>(flagTops.y * 20.0f + 0.5f), 0, 63) : 0; // Steps of 5 cm
    const float p[4]  = { charred ? 0.0f : static_cast<float>(look.pattern), look.seed, charred ? 0.0f : static_cast<float>(look.finish + 32 * look.country + tops), charred ? 1.0f : look.wear };
    const float b3[3] = { look.secondary.r / 255.0f, look.secondary.g / 255.0f, look.secondary.b / 255.0f };
    const float c3[3] = { look.tertiary.r / 255.0f, look.tertiary.g / 255.0f, look.tertiary.b / 255.0f };
    gfx::SetLit(locCarPaint_, p,      SHADER_UNIFORM_VEC4);
    gfx::SetLit(locCarColB_,  b3,     SHADER_UNIFORM_VEC3);
    gfx::SetLit(locCarColC_,  c3,     SHADER_UNIFORM_VEC3);
    gfx::SetLit(locCarLines_, &lines, SHADER_UNIFORM_VEC4);
}

// One car with the right material on every layer
void Renderer::DrawCarShaded(const VehicleAssets& vehicles, const CarDrawState& st, bool realistic) const {
    struct Ctx { const Renderer* r; bool realistic; float gloss; } ctx{ this, realistic, 0.0f };
    const CarLook look = MakeCarLook(st.arch, st.look);
    ctx.gloss = st.charred ? 0.05f : look.gloss;
    const VehicleModelSet& model = vehicles.GetCar(st.arch, st.look);
    SetCarPaintUniform(look, model.doorLines, model.flagTops, st.charred);
    vehicles.DrawCar(st, [](VehicleMaterialLayer layer, void* user) {
        const Ctx& c = *static_cast<const Ctx*>(user);
        static const float kMode[5] = { 9.0f, 0.0f, 6.0f, 5.0f, 4.0f };
        c.r->SetRenderFlagsUniform(c.realistic, layer == VehicleMaterialLayer::Paint || layer == VehicleMaterialLayer::Accent ? c.gloss : 0.0f,
                                   kMode[static_cast<int>(layer)], 0.0f);
    }, &ctx);
}

static CarDrawState MakeDrawState(const DmCar& c, const VehicleVisualDamage& vd, bool cockpit, bool farAway) {
    CarDrawState st{};
    st.arch = c.archetype;          st.look = c.look;             st.world = c.BuildWorldMatrix();
    st.wheelSpin = c.wheelSpin;     st.steerAngle = c.steerAngle; st.turretYaw = c.turretYaw; st.turretSpin = c.turretSpin;
    st.recoil = std::clamp(1.0f - c.sinceShot / 0.06f, 0.0f, 1.0f);
    st.weapon = c.mountWeapon;      st.deploy = c.alive ? c.mountDeploy : 0.0f;
    st.ammo   = (c.mountWeapon == c.secondaryWeapon) ? c.secondaryAmmo : 0;
    if (c.mountWeapon == DmWeaponKind::SuperOrbital) st.ammo = (c.secondaryWeapon == DmWeaponKind::SuperOrbital && c.secondaryAmmo > 0) ? kDM.mortarShells : c.mortarLeft;
    st.launchKick = c.launchKick;   st.launcherYaw = c.launcherYaw; st.launcherRise = c.launcherRise; st.hatch = c.mountWeapon == DmWeaponKind::Mines ? std::clamp(c.secondaryCd / 0.25f, 0.0f, 1.0f) : 0.0f;  
    st.cockpit = cockpit;           st.charred = !c.alive;        st.farAway = farAway;
    st.time = vd.animTime;          st.sinceKill = c.sinceKill;
    st.damage = &vd;
    return st;
}

// Real position of the barrels: the flash and the tracers leave from there
static Vector3 GatlingMuzzle(const DmCar& c, const VehicleAssets& vehicles, bool cockpit) {
    const VehicleModelSet& v = vehicles.GetCar(c.archetype, c.look);
    const float a = -c.turretYaw;
    const Vector3 m{ v.turretPivot.x + std::sin(a) * kGatlingMuzzleZ, v.turretPivot.y + kGatlingAxisY, v.turretPivot.z + std::cos(a) * kGatlingMuzzleZ };
    return Vector3Transform(cockpit ? Vector3Add(m, { 0.0f, -0.10f, 0.3f }) : m, c.BuildWorldMatrix());
}

// Rubble block with one brightness per face (DrawCube is flat and reads as a hexagon)
constexpr float kWornMetal = 0.57f; // Painted steel left outside
static bool gLitBlocks = false; // True while the main shader lights the blocks (real normals, real shadows)
static void DrawShadedBlock(float size, Color c) {
    const float x = size * 0.5f, y = size * 0.4f, z = size * 0.55f;
    if (gLitBlocks) {
        rlBegin(RL_QUADS);
        rlColor4ub(c.r, c.g, c.b, c.a);
        rlNormal3f(0, 0, 1);  rlVertex3f(-x, -y,  z); rlVertex3f( x, -y,  z); rlVertex3f( x,  y,  z); rlVertex3f(-x,  y,  z);
        rlNormal3f(0, 0, -1); rlVertex3f( x, -y, -z); rlVertex3f(-x, -y, -z); rlVertex3f(-x,  y, -z); rlVertex3f( x,  y, -z);
        rlNormal3f(0, 1, 0);  rlVertex3f(-x,  y,  z); rlVertex3f( x,  y,  z); rlVertex3f( x,  y, -z); rlVertex3f(-x,  y, -z);
        rlNormal3f(0, -1, 0); rlVertex3f(-x, -y, -z); rlVertex3f( x, -y, -z); rlVertex3f( x, -y,  z); rlVertex3f(-x, -y,  z);
        rlNormal3f(1, 0, 0);  rlVertex3f( x, -y,  z); rlVertex3f( x, -y, -z); rlVertex3f( x,  y, -z); rlVertex3f( x,  y,  z);
        rlNormal3f(-1, 0, 0); rlVertex3f(-x, -y, -z); rlVertex3f(-x, -y,  z); rlVertex3f(-x,  y,  z); rlVertex3f(-x,  y, -z);
        rlEnd();
        return;
    }
    auto shade = [&](float k) {
        rlColor4ub(static_cast<unsigned char>(c.r * k), static_cast<unsigned char>(c.g * k),
                   static_cast<unsigned char>(c.b * k), c.a);
    };
    rlBegin(RL_QUADS);
    shade(0.75f); rlVertex3f(-x, -y,  z); rlVertex3f( x, -y,  z); rlVertex3f( x,  y,  z); rlVertex3f(-x,  y,  z);
    shade(0.45f); rlVertex3f( x, -y, -z); rlVertex3f(-x, -y, -z); rlVertex3f(-x,  y, -z); rlVertex3f( x,  y, -z);
    shade(1.00f); rlVertex3f(-x,  y,  z); rlVertex3f( x,  y,  z); rlVertex3f( x,  y, -z); rlVertex3f(-x,  y, -z);
    shade(0.25f); rlVertex3f(-x, -y, -z); rlVertex3f( x, -y, -z); rlVertex3f( x, -y,  z); rlVertex3f(-x, -y,  z);
    shade(0.60f); rlVertex3f( x, -y,  z); rlVertex3f( x, -y, -z); rlVertex3f( x,  y, -z); rlVertex3f( x,  y,  z);
    shade(0.35f); rlVertex3f(-x, -y, -z); rlVertex3f(-x, -y,  z); rlVertex3f(-x,  y,  z); rlVertex3f(-x,  y, -z);
    rlEnd();
}

// Rounded body part (box with very soft edges), smooth shading
static void DrawSoftPart(Color c) {
    constexpr int kU = 10, kV = 6;
    static Vector3 pos[kV + 1][kU + 1], nor[kV + 1][kU + 1];
    static bool ready = false;
    if (!ready) {
        auto sp = [](float v, float e) { return std::copysign(std::pow(std::fabs(v), e), v); };
        for (int j = 0; j <= kV; ++j) for (int i = 0; i <= kU; ++i) {
            const float a = PI * (static_cast<float>(j) / kV - 0.5f), b = 2.0f * PI * static_cast<float>(i) / kU;
            pos[j][i] = { 0.5f * sp(std::cos(a), 0.55f) * sp(std::sin(b), 0.85f), 0.4f * sp(std::sin(a), 0.70f), 0.55f * sp(std::cos(a), 0.55f) * sp(std::cos(b), 0.85f) };
            nor[j][i] = Vector3Normalize({ std::cos(a) * std::sin(b), std::sin(a), std::cos(a) * std::cos(b) });
        }
        ready = true;
    }
    rlBegin(RL_QUADS);
    if (gLitBlocks) rlColor4ub(c.r, c.g, c.b, c.a);
    for (int j = 0; j < kV; ++j) for (int i = 0; i < kU; ++i) {
        const int q[4][2] = { { j, i }, { j, i + 1 }, { j + 1, i + 1 }, { j + 1, i } };
        for (const auto& k : q) {
            const Vector3 n = nor[k[0]][k[1]], v = pos[k[0]][k[1]];
            if (gLitBlocks) rlNormal3f(n.x, n.y, n.z);
            else { const float s = 0.62f + 0.38f * n.y; rlColor4ub(static_cast<unsigned char>(c.r * s), static_cast<unsigned char>(c.g * s), static_cast<unsigned char>(c.b * s), c.a); }
            rlVertex3f(v.x, v.y, v.z);
        }
    }
    rlEnd();
}

// Lump of masonry: irregular facets, the broken faces are paler than the painted one
struct RubbleShape { // Drawn from its number, once for all
    static constexpr int kU = 7, kV = 5;
    float fx, fy, fz, r[kV + 1][kU], sinB[kU], cosB[kU], paint[kV][kU], light[kV][kU];
    explicit RubbleShape(uint32_t seed) {
        auto rnd = [&](int i, int j) { uint32_t h = seed * 374761393u + static_cast<uint32_t>(i % kU) * 668265263u + static_cast<uint32_t>(j) * 2246822519u; h = (h ^ (h >> 13)) * 1274126177u; return static_cast<float>((h >> 8) & 1023u) / 1023.0f; };
        fx = 0.75f + 0.6f * rnd(1, 9); fy = 0.45f + 0.5f * rnd(2, 9); fz = 0.75f + 0.6f * rnd(3, 9);
        for (int i = 0; i < kU; ++i) {
            const float b = 2.0f * PI * (static_cast<float>(i) + 0.5f * rnd(i, 7)) / kU;
            sinB[i] = std::sin(b); cosB[i] = std::cos(b);
            for (int j = 0; j <= kV; ++j) r[j][i] = (j == 0 || j == kV) ? 0.42f : 0.42f + 0.26f * rnd(i, j);
            for (int j = 0; j < kV; ++j) { paint[j][i] = rnd(i + 3, j + 20) > 0.68f ? 0.0f : 0.8f; light[j][i] = 0.75f + 0.35f * rnd(i, j + 11); }
        }
    }
};
static void DrawRubble(float size, Color c, size_t number) {
    constexpr int kU = RubbleShape::kU, kV = RubbleShape::kV;
    static std::vector<RubbleShape> shapes;
    while (shapes.size() <= number) shapes.emplace_back(static_cast<uint32_t>(shapes.size()) * 7u + 3u);
    const RubbleShape& s = shapes[number];
    Vector3 pt[kV + 1][kU];
    for (int j = 0; j <= kV; ++j) {
        const float a = PI * (static_cast<float>(j) / kV - 0.5f), ca = std::cos(a), sa = std::sin(a);
        for (int i = 0; i < kU; ++i) pt[j][i] = { size * s.fx * s.r[j][i] * ca * s.sinB[i], size * s.fy * s.r[j][i] * sa, size * s.fz * s.r[j][i] * ca * s.cosB[i] };
    }
    rlBegin(RL_QUADS);
    for (int j = 0; j < kV; ++j) for (int i = 0; i < kU; ++i) {
        const int next = (i + 1) % kU;
        const Vector3 p[4] = { pt[j][i], pt[j][next], pt[j + 1][next], pt[j + 1][i] };
        const Vector3 n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(p[2], p[0]), Vector3Subtract(p[3], p[1])));
        const float m = s.paint[j][i], k = s.light[j][i], shade = 0.40f + 0.35f * (n.y + 1.0f) * 0.5f + 0.20f * std::fabs(n.x);
        auto mixc = [&](unsigned char a, float g) { return static_cast<unsigned char>(std::clamp((static_cast<float>(a) * (1.0f - m) + g * m) * k, 0.0f, 255.0f) * shade); };
        rlColor4ub(mixc(c.r, 158.0f), mixc(c.g, 148.0f), mixc(c.b, 136.0f), 255);
        rlNormal3f(n.x, n.y, n.z);
        for (const Vector3& v : p) rlVertex3f(v.x, v.y, v.z);
    }
    rlEnd();
}
bool Renderer::BuildCityModels(CityArena& city) const {
    return city.BuildGPU(lightingShader_);
}

void Renderer::PrepareShaders(const Settings& settings) const {
    if (shaderLoaded_) gfx::PrepareLit(ShaderFamily(settings), real_.AllPhotos());
}

int Renderer::ShaderFamily(const Settings& settings) const { return gfx::FamilyOf(settings.visualQuality == VisualQuality::Realistic && real_.Ready(), settings.celShading); }

void Renderer::FinishShaders() const { gfx::FinishLit(); }

void Renderer::Init(VehicleAssets& vehicles, bool photosNow) {
    // near = 0.35 keeps the Z-buffer precise at long range
    rlSetClipPlanes(0.35, static_cast<double>(kSky.farClipPlane));

    for (const auto& p : { std::pair{ kArcadeVS, kArcadeFS }, { kSkyVS, kSkyFS }, { kInkVS, kInkFS }, { kPostVS, kPostFS }, { kFxVS, kFxFS } }) gfx::StartShader(p.first, p.second);
    LoadTick("Preparation de la lumiere", 0.05f);
    BuildLightingShader();
    LoadTick("Preparation de la lumiere", 0.35f);
    BuildStyleShaders();
    // Unit sphere drawn around the camera with the procedural sky shader
    bg::OnMain([&] {
        skyDomeModel_ = LoadModelFromMesh(GenMeshSphere(1.0f, 16, 24));
        if (skyShaderLoaded_) skyDomeModel_.materials[0].shader = skyShader_;
        if (shaderLoaded_) vehicles.ApplyShader(lightingShader_);
        if (shaderLoaded_) real_.SetupLightingShader(lightingShader_); // Samplers of different kinds must never share a unit
    });
    LoadTick("Lecture des textures", 0.45f);
    if (shaderLoaded_) real_.Init(kSkyVS, kSkyFS, photosNow);
    gfx::SetBinder([this] { real_.BindForLighting(); });
    gfx::WarmShader(lightingShader_.id);
    LoadTick("Preparation de la lumiere", 0.80f);
    bg::OnMain([&] {
        const int unitAux = Realism::kUnitAux, unitDepth = Realism::kUnitDepth;
        if (postShaderLoaded_) SetShaderValue(postShader_, GetShaderLocation(postShader_, "uAux"), &unitAux, SHADER_UNIFORM_INT);
        if (fxShaderLoaded_)   SetShaderValue(fxShader_, GetShaderLocation(fxShader_, "uFxDepth"), &unitDepth, SHADER_UNIFORM_INT);

        mirrorRT_ = LoadRenderTexture(512, 150);
        mirrorReady_ = (mirrorRT_.id > 0);
        if (mirrorReady_) SetTextureFilter(mirrorRT_.texture, TEXTURE_FILTER_BILINEAR);

        // Scene + quarter-res bloom; MSAA / FXAA buffers are allocated on demand
        EnsurePostTargets(GetScreenWidth(), GetScreenHeight(), AntiAliasing::MSAA);
    });

    camera_.position   = Vector3{ 0.0f, 6.0f, -15.0f };
    camera_.target     = Vector3{ 0.0f, 1.5f,  15.0f };
    camera_.up         = Vector3{ 0.0f, 1.0f,   0.0f };
    camera_.fovy       = 64.0f;
    camera_.projection = CAMERA_PERSPECTIVE;
    camInitialized_    = false;
}

void Renderer::Shutdown() {
    if (mirrorReady_) { UnloadRenderTexture(mirrorRT_); mirrorRT_ = RenderTexture2D{}; mirrorReady_ = false; }
    UnloadMsaaTarget();
    real_.Shutdown();
    if (garageRT_.id > 0) { UnloadRenderTexture(garageRT_); garageRT_ = RenderTexture2D{}; }
    if (sceneRT_.id > 0) { UnloadRenderTexture(sceneRT_); sceneRT_ = RenderTexture2D{}; }
    if (aaRT_.id > 0)    { UnloadRenderTexture(aaRT_);    aaRT_    = RenderTexture2D{}; }
    if (bloomA_.id > 0)  { UnloadRenderTexture(bloomA_);  bloomA_  = RenderTexture2D{}; }
    if (bloomB_.id > 0)  { UnloadRenderTexture(bloomB_);  bloomB_  = RenderTexture2D{}; }
    sceneReady_ = false;
    sceneRTWidth_ = sceneRTHeight_ = 0;
    if (skyDomeModel_.meshCount > 0) { UnloadModel(skyDomeModel_); skyDomeModel_ = Model{}; }
    if (inkShaderLoaded_)  { UnloadShader(inkShader_);  inkShader_  = Shader{}; inkShaderLoaded_  = false; }
    if (postShaderLoaded_) { UnloadShader(postShader_); postShader_ = Shader{}; postShaderLoaded_ = false; }
    if (fxShaderLoaded_)   { UnloadShader(fxShader_);   fxShader_   = Shader{}; fxShaderLoaded_   = false; }
    gfx::ShutdownLit();
    waterSeen_.Shutdown(); hidden_.Shutdown(); hiddenRefl_.Shutdown(); hiddenMirror_.Shutdown();
    if (shaderLoaded_)     { UnloadShader(lightingShader_); lightingShader_ = Shader{}; shaderLoaded_    = false; }
    if (skyShaderLoaded_)  { UnloadShader(skyShader_);      skyShader_      = Shader{}; skyShaderLoaded_ = false; }
    uniformCacheReady_ = false;
}

// ============================================================================
// Deathmatch Cyberpunk Camera & World Renderer
// ============================================================================

namespace {

// Camera-facing primitives streamed through the rlgl batch (far cheaper than DrawSphere per particle)
struct DmBillboards {
    Vector3 eye{};
    Vector3 right{};
    Vector3 up{};
    const gfx::Frustum* view = nullptr; // What is entirely outside is not sent

    DmBillboards(const Camera3D& cam, const gfx::Frustum& seen) : view(&seen) {
        eye = cam.position;
        Vector3 f = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
        right = Vector3Normalize(Vector3CrossProduct(f, Vector3{ 0.0f, 1.0f, 0.0f }));
        up    = Vector3CrossProduct(right, f);
    }

    // Soft radial sprite: opaque center fading to nothing on an octagonal rim
    void Glow(Vector3 p, float r, Color c) const {
        if (!view->Sphere(p, std::fabs(r) * 1.1f + 2.0f)) return;
        struct Rim { float c0, s0, c1, s1; };
        static const std::array<Rim, 8> kRim = [] {
            std::array<Rim, 8> t{};
            for (int k = 0; k < 8; ++k) {
                const float a0 = static_cast<float>(k) * (PI / 4.0f), a1 = a0 + PI / 4.0f;
                t[static_cast<size_t>(k)] = { std::cos(a0), std::sin(a0), std::cos(a1), std::sin(a1) };
            }
            return t;
        }();
        rlCheckRenderBatchLimit(72);
        rlBegin(RL_TRIANGLES);
        // Two rings: bright heart, long faint skirt (a single cone of light reads as a disc)
        const unsigned char midA = static_cast<unsigned char>(c.a * 0.26f);
        for (const Rim& q : kRim) {
            const Vector3 v0 = Vector3Add(p, Vector3Add(Vector3Scale(right, q.c0 * r), Vector3Scale(up, q.s0 * r)));
            const Vector3 v1 = Vector3Add(p, Vector3Add(Vector3Scale(right, q.c1 * r), Vector3Scale(up, q.s1 * r)));
            const Vector3 m0 = Vector3Lerp(p, v0, 0.48f), m1 = Vector3Lerp(p, v1, 0.48f);
            rlColor4ub(c.r, c.g, c.b, c.a);
            rlVertex3f(p.x, p.y, p.z);
            rlColor4ub(c.r, c.g, c.b, midA);
            rlVertex3f(m0.x, m0.y, m0.z);
            rlVertex3f(m1.x, m1.y, m1.z);
            rlVertex3f(m0.x, m0.y, m0.z);
            rlColor4ub(c.r, c.g, c.b, 0);
            rlVertex3f(v0.x, v0.y, v0.z);
            rlVertex3f(v1.x, v1.y, v1.z);
            rlColor4ub(c.r, c.g, c.b, midA);
            rlVertex3f(m0.x, m0.y, m0.z);
            rlColor4ub(c.r, c.g, c.b, 0);
            rlVertex3f(v1.x, v1.y, v1.z);
            rlColor4ub(c.r, c.g, c.b, midA);
            rlVertex3f(m1.x, m1.y, m1.z);
        }
        rlEnd();
    }

    // Square carrying a seed for the noise shaders (fire, smoke, muzzle star)
    void Puff(Vector3 p, float r, float roll, float seed, Color c) const {
        const float cs = std::cos(roll) * r, sn = std::sin(roll) * r;
        const Vector3 ax = Vector3Add(Vector3Scale(right, cs), Vector3Scale(up, sn));
        const Vector3 ay = Vector3Subtract(Vector3Scale(up, cs), Vector3Scale(right, sn));
        // Fades out around the camera: driving through a blast never hides the road
        c.a = static_cast<unsigned char>(static_cast<float>(c.a) * std::clamp((Vector3Distance(p, eye) - r) / (r * 1.3f), 0.0f, 1.0f));
        if (c.a < 3) return;
        rlCheckRenderBatchLimit(4);
        rlBegin(RL_QUADS);
        rlColor4ub(c.r, c.g, c.b, c.a);
        const float sx[4] = { -1, 1, 1, -1 }, sy[4] = { -1, -1, 1, 1 };
        for (int k = 0; k < 4; ++k) {
            rlTexCoord2f(seed + (sx[k] > 0 ? 0.99f : 0.01f), seed + (sy[k] > 0 ? 0.99f : 0.01f));
            rlVertex3f(p.x + ax.x * sx[k] + ay.x * sy[k], p.y + ax.y * sx[k] + ay.y * sy[k], p.z + ax.z * sx[k] + ay.z * sy[k]);
        }
        rlEnd();
    }

    // Lightning between two points, redrawn differently at every tick
    void Bolt(Vector3 a, Vector3 b, float jag, float width, uint32_t seed, Color c) const {
        Vector3 prev = a;
        const int n = 7;
        for (int i = 1; i <= n; ++i) {
            Vector3 q = Vector3Lerp(a, b, static_cast<float>(i) / n);
            if (i < n) {
                seed = seed * 1664525u + 1013904223u; q.x += (static_cast<float>(seed >> 24) / 128.0f - 1.0f) * jag;
                seed = seed * 1664525u + 1013904223u; q.y += (static_cast<float>(seed >> 24) / 128.0f - 1.0f) * jag;
                seed = seed * 1664525u + 1013904223u; q.z += (static_cast<float>(seed >> 24) / 128.0f - 1.0f) * jag;
            }
            Beam(prev, q, width * 3.4f, { c.r, c.g, c.b, static_cast<unsigned char>(c.a / 4) }, { c.r, c.g, c.b, static_cast<unsigned char>(c.a / 4) });
            Beam(prev, q, width, Color{ 235, 250, 255, c.a }, Color{ 235, 250, 255, c.a });
            prev = q;
        }
    }

    // Ribbon between two points, always turned towards the camera
    void Beam(Vector3 a, Vector3 b, float width, Color ca, Color cb) const {
        Vector3 axis = Vector3Subtract(b, a);
        if (!view->Sphere(Vector3Lerp(a, b, 0.5f), 0.5f * Vector3Length(axis) + std::fabs(width) + 2.0f)) return;
        Vector3 side = Vector3CrossProduct(axis, Vector3Subtract(eye, a));
        if (Vector3LengthSqr(side) < 1e-6f) return;
        side = Vector3Scale(Vector3Normalize(side), width * 0.5f);
        Vector3 a0 = Vector3Subtract(a, side), a1 = Vector3Add(a, side);
        Vector3 b0 = Vector3Subtract(b, side), b1 = Vector3Add(b, side);
        rlCheckRenderBatchLimit(6);
        rlBegin(RL_TRIANGLES);
        rlColor4ub(ca.r, ca.g, ca.b, ca.a); rlVertex3f(a0.x, a0.y, a0.z);
        rlColor4ub(cb.r, cb.g, cb.b, cb.a); rlVertex3f(b0.x, b0.y, b0.z);
        rlVertex3f(b1.x, b1.y, b1.z);
        rlColor4ub(ca.r, ca.g, ca.b, ca.a); rlVertex3f(a0.x, a0.y, a0.z);
        rlColor4ub(cb.r, cb.g, cb.b, cb.a); rlVertex3f(b1.x, b1.y, b1.z);
        rlColor4ub(ca.r, ca.g, ca.b, ca.a); rlVertex3f(a1.x, a1.y, a1.z);
        rlEnd();
    }
};

// Cosine and sine all around a circle cut into segs parts, the first point given again at the end
const Vector2* Ring(int segs) {
    static std::vector<std::vector<Vector2>> rings;
    const size_t n = static_cast<size_t>(segs);
    if (rings.size() <= n) rings.resize(n + 1);
    std::vector<Vector2>& ring = rings[n];
    if (ring.empty()) for (int i = 0; i <= segs; ++i) {
        const float a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segs);
        ring.push_back({ std::cos(a), std::sin(a) });
    }
    return ring.data();
}

// Vertical wall of light around a circle, fading towards the top
void DrawLightWall(Vector3 base, float radius, float height, int segs, Color bottom, Color top) {
    const Vector2* ring = Ring(segs);
    for (int i = 0; i < segs; ++i) {
        const Vector3 p0{ base.x + ring[i].x * radius, base.y, base.z + ring[i].y * radius };
        const Vector3 p1{ base.x + ring[i + 1].x * radius, base.y, base.z + ring[i + 1].y * radius };
        rlCheckRenderBatchLimit(6);
        rlBegin(RL_TRIANGLES);
        rlColor4ub(bottom.r, bottom.g, bottom.b, bottom.a);
        rlVertex3f(p0.x, p0.y, p0.z);
        rlVertex3f(p1.x, p1.y, p1.z);
        rlColor4ub(top.r, top.g, top.b, top.a);
        rlVertex3f(p1.x, p1.y + height, p1.z);
        rlVertex3f(p1.x, p1.y + height, p1.z);
        rlVertex3f(p0.x, p0.y + height, p0.z);
        rlColor4ub(bottom.r, bottom.g, bottom.b, bottom.a);
        rlVertex3f(p0.x, p0.y, p0.z);
        rlEnd();
    }
}

// Volumetric cone under a street lamp: bright at the head, gone at the ground
void DrawLampCone(Vector3 head, float drop, float baseR, int segs, Color c) {
    rlCheckRenderBatchLimit(segs * 3);
    rlBegin(RL_TRIANGLES);
    const Vector2* ring = Ring(segs);
    for (int i = 0; i < segs; ++i) {
        rlColor4ub(c.r, c.g, c.b, c.a);
        rlVertex3f(head.x, head.y, head.z);
        rlColor4ub(c.r, c.g, c.b, 0);
        rlVertex3f(head.x + ring[i].x * baseR, head.y - drop, head.z + ring[i].y * baseR);
        rlVertex3f(head.x + ring[i + 1].x * baseR, head.y - drop, head.z + ring[i + 1].y * baseR);
    }
    rlEnd();
}

// Flat soft ellipse on the ground (contact shadow, blast ring core)
void DrawGroundBlob(Vector3 p, Vector3 fwd, float halfLen, float halfWid, Color c, Vector3 up = { 0, 1, 0 }) {
    const float sx = -up.x / std::max(0.3f, up.y), sz = -up.z / std::max(0.3f, up.y); // Laid on the slope of the street
    Vector3 side{ -fwd.z, 0.0f, fwd.x };
    static const std::array<Vector2, 24> kRim = [] { // Both ends of the twelve sides
        std::array<Vector2, 24> t{};
        for (int k = 0; k < 12; ++k) {
            const float a0 = static_cast<float>(k) * (PI / 6.0f), a1 = a0 + PI / 6.0f;
            t[static_cast<size_t>(k * 2)] = { std::cos(a0), std::sin(a0) }; t[static_cast<size_t>(k * 2 + 1)] = { std::cos(a1), std::sin(a1) };
        }
        return t;
    }();
    rlCheckRenderBatchLimit(36);
    rlBegin(RL_TRIANGLES);
    for (int k = 0; k < 12; ++k) {
        rlColor4ub(c.r, c.g, c.b, c.a);
        rlVertex3f(p.x, p.y, p.z);
        rlColor4ub(c.r, c.g, c.b, 0);
        for (int e = 0; e < 2; ++e) {
            const Vector2 q = kRim[static_cast<size_t>(k * 2 + e)];
            const float l = q.x * halfLen, w = q.y * halfWid;
            const float dx = fwd.x * l + side.x * w, dz = fwd.z * l + side.z * w;
            rlVertex3f(p.x + dx, p.y + dx * sx + dz * sz, p.z + dz);
        }
    }
    rlEnd();
}

// Fixed random numbers of the dust and of the rain
float Scatter(int i, float k) { const float h = std::sin(static_cast<float>(i) * k) * 43758.5453f; return h - std::floor(h); }
struct Drop { float x, y, z, speed, size, beat; };
const Drop& DropOf(int i) {
    static const std::array<Drop, 260> kDrops = [] {
        std::array<Drop, 260> t{};
        for (int k = 0; k < 260; ++k) t[static_cast<size_t>(k)] = { Scatter(k, 12.9898f), Scatter(k, 45.233f), Scatter(k, 78.233f), Scatter(k, 3.71f), Scatter(k, 9.17f), Scatter(k, 5.31f) };
        return t;
    }();
    return kDrops[static_cast<size_t>(i)];
}

inline Color FadeA(Color c, float a) {
    return Color{ c.r, c.g, c.b, static_cast<unsigned char>(std::clamp(static_cast<float>(c.a) * a, 0.0f, 255.0f)) };
}

} // namespace

void Renderer::UpdateDeathmatchCamera(float dt, const DeathmatchWorld& dm, const CityArena& arena,
                                      const VehicleAssets& vehicles, CameraMode camMode,
                                      bool attractMode, bool lookBack) {
    if (dm.GetCars().empty()) return;
    const DmCar& p = dm.GetPlayer();
    Vector3 fwd = p.GetForward();
    Vector3 desirePos{};
    Vector3 desireTgt{};
    float   desireFov = 68.0f;
    float   lerpRate  = 10.0f;
    bool    rigid     = false;     // Cockpit: bolted to the car, no smoothing lag
    int     view      = 0;         // Changing view = cut, never a long slide across the city
    Vector3 pivot{ p.pos.x, p.pos.y + 1.6f, p.pos.z };
    bool    keepClear = true;      // Pull the camera in front of any building in the way

    if (attractMode) {
        view = 1;
        float ang = static_cast<float>(GetTime()) * 0.10f;
        desirePos = { std::cos(ang) * 150.0f, 74.0f, std::sin(ang) * 150.0f };
        desireTgt = { 0.0f, 12.0f, 0.0f };
        desireFov = 60.0f;
        keepClear = false;
    } else if (const int kv = dm.GetKillcamView(); kv > 0) { // Until the car is back, never on the wreck in chase view
        if (kv == 1) {
            view = 2;
            float a = p.wreckTimer * 1.4f;
            desirePos = { p.pos.x + std::cos(a) * 14.0f, p.pos.y + 6.5f, p.pos.z + std::sin(a) * 14.0f };
            desireTgt = { p.pos.x, p.pos.y + 1.0f, p.pos.z };
        } else {
            view = 3;
            const DmCar& killer = dm.GetCars()[static_cast<size_t>(dm.GetKillcamKillerId())];
            Vector3 kfwd = killer.GetForward();
            pivot     = { killer.pos.x, killer.pos.y + 1.6f, killer.pos.z };
            desirePos = { killer.pos.x - kfwd.x * 11.0f, killer.pos.y + 4.8f, killer.pos.z - kfwd.z * 11.0f };
            desireTgt = { killer.pos.x, killer.pos.y + 1.2f, killer.pos.z };
        }
        desireFov = 58.0f;
    } else if (camMode == CameraMode::Cockpit && p.alive) {
        view = 4;
        rigid = true;
        keepClear = false;
        Matrix wm = p.BuildWorldMatrix();
        Vector3 eyeLocal = vehicles.GetCar(p.archetype, p.look).cockpitEyeOffset;
        Vector3 aim = Vector3Normalize(Vector3{ wm.m8, wm.m9, wm.m10 });
        desirePos = Vector3Transform(eyeLocal, wm);
        desireTgt = Vector3Add(desirePos, Vector3Scale(aim, lookBack ? -35.0f : 35.0f));
        desireFov = 74.0f + std::clamp(std::fabs(p.forwardSpeed) * 0.08f, 0.0f, 8.0f);
    } else {
        view = lookBack ? 6 : 5;
        const float dir  = lookBack ? -1.0f : 1.0f;
        const float dist = (camMode == CameraMode::ChaseClose) ? 7.4f : 10.6f;
        const float hgt  = (camMode == CameraMode::ChaseClose) ? 3.2f : 4.6f;
        desirePos = { p.pos.x - fwd.x * dist * dir, p.pos.y + hgt, p.pos.z - fwd.z * dist * dir };
        desireTgt = { p.pos.x + fwd.x * 12.0f * dir, p.pos.y + 1.4f, p.pos.z + fwd.z * 12.0f * dir };
        desireFov = 66.0f + std::clamp(std::fabs(p.forwardSpeed) * 0.14f, 0.0f, 14.0f) + (p.nitroRamTimer > 0.0f ? 8.0f : (p.nitroOn ? 5.0f : 0.0f));
    }

    // Respawn, new match or new view: cut instead of flying across the map
    const bool jumped = Vector3DistanceSqr(camSmoothPos_, desirePos) > 60.0f * 60.0f;
    if (!camInitialized_ || rigid || view != dmCamView_ || jumped) {
        camSmoothPos_    = desirePos;
        camSmoothTarget_ = desireTgt;
        camSmoothFov_    = desireFov;
        camInitialized_  = true;
    } else {
        float lerpT = 1.0f - std::exp(-lerpRate * dt);
        // Exact answer to a goal moving at constant speed: the distance to the car no longer depends on the frame rate
        const float keep = 1.0f - lerpT, lag = 1.0f / (lerpRate * std::max(dt, 1.0e-5f));
        auto follow = [&](Vector3 cur, Vector3 from, Vector3 to) {
            const Vector3 behind = Vector3Scale(Vector3Subtract(to, from), lag);
            return Vector3Add(Vector3Subtract(to, behind), Vector3Scale(Vector3Add(Vector3Subtract(cur, from), behind), keep));
        };
        if (dt > 1.0e-5f) {
            camSmoothPos_    = follow(camSmoothPos_, camGoalPos_, desirePos);
            camSmoothTarget_ = follow(camSmoothTarget_, camGoalTarget_, desireTgt);
        }
        camSmoothFov_   += (desireFov - camSmoothFov_) * lerpT;
    }
    camGoalPos_    = desirePos;
    camGoalTarget_ = desireTgt;
    dmCamView_ = view;

    Vector3 finalPos = camSmoothPos_;
    if (keepClear) {
        float hitDist = 0.0f;
        int   hitIdx  = -1;
        if (arena.RaycastLOS(pivot, finalPos, hitDist, hitIdx)) {
            Vector3 dir = Vector3Normalize(Vector3Subtract(finalPos, pivot));
            finalPos = Vector3Add(pivot, Vector3Scale(dir, std::max(1.8f, hitDist - 0.6f)));
        }
    }

    // Directional distance-scaled screen shake
    const DmPostFxState& fx = dm.GetPostFx();
    Vector3 shakeOff{ 0.0f, 0.0f, 0.0f };
    if (fx.shakeIntensity > 0.01f && !attractMode) {
        float t = dm.GetMatchTime() * 55.0f;
        float amp = fx.shakeIntensity * (rigid ? 0.22f : 0.72f);
        shakeOff.x = (std::sin(t) * 0.6f + fx.shakeDir.x * 0.4f) * amp;
        shakeOff.y = std::cos(t * 1.37f) * amp * 0.75f;
        shakeOff.z = (std::sin(t * 0.83f) * 0.5f + fx.shakeDir.z * 0.5f) * amp;
    }

    camera_.position   = Vector3Add(finalPos, shakeOff);
    camera_.target     = camSmoothTarget_;
    camera_.up         = Vector3{ 0.0f, 1.0f, 0.0f };
    camera_.fovy       = camSmoothFov_;
    camera_.projection = CAMERA_PERSPECTIVE;
}

bool Renderer::PhotosReady(const Settings& settings) const { return settings.visualQuality != VisualQuality::Realistic || !real_.Ready() || real_.HasPhotos(); }

void Renderer::DrawDeathmatchWorld(const DeathmatchWorld& dm, const CityArena& arena,
                                   const VehicleAssets& vehicles, const Settings& asked,
                                   CameraMode camMode, bool attractMode) {
    if (dm.GetCars().empty()) return;
    arena.PrepareRuins();
    // The game started without the photographs and now needs them: standard rendering until they are read
    Settings settings = asked;
    if (!PhotosReady(asked)) { real_.NeedPhotos(); if (!real_.HasPhotos()) settings.visualQuality = VisualQuality::Standard; }
    const DmSky sky = dm.GetSky();
    const Color clearCol = DeathmatchClearColor(dm);

    // The mirror is only drawn when the HUD shows it
    const DmCar& self = dm.GetPlayer();
    mirrorVisible_ = !attractMode && self.alive && mirrorReady_ &&
                     (camMode == CameraMode::Cockpit || settings.chaseRearviewMirror);
    if (mirrorVisible_) { blackbox::Draw("retroviseur"); RenderDeathmatchMirror(dm, arena, vehicles, settings); }
    blackbox::Draw("preparation du monde");

    bool usePost = settings.postProcessing && postShaderLoaded_;
    const int  scale  = std::clamp(std::min(settings.renderScale, autoScale_), kGfx.scaleMin, 100);
    const int  sceneW = GetScreenWidth() * scale / 100, sceneH = GetScreenHeight() * scale / 100;
    const bool plainScaled = !usePost && scale < 100 && postShaderLoaded_; // Without post-processing: only resized to the screen
    if (usePost || plainScaled) {
        EnsurePostTargets(sceneW, sceneH, settings.lightMode || (plainScaled && settings.antialiasing == AntiAliasing::FXAA) ? AntiAliasing::Off : settings.antialiasing);
        usePost = usePost && sceneReady_;
    }
    const bool advanced = usePost && real_.Ready() && settings.visualQuality == VisualQuality::Realistic;
    if (advanced) real_.EnsureTargets(sceneRTWidth_, sceneRTHeight_);
    depthCopyOn_ = advanced && real_.AuxReady();

    if (!usePost && !(plainScaled && sceneReady_)) {
        if (settings.antialiasing == AntiAliasing::Off) glDisable(GL_MULTISAMPLE);
        else glEnable(GL_MULTISAMPLE);
        ClearBackground(clearCol);
        RenderDeathmatchScene(dm, arena, vehicles, settings, camMode, attractMode, clearCol);
        glEnable(GL_MULTISAMPLE);
    } else {
        const bool useMsaa = !settings.lightMode && settings.antialiasing == AntiAliasing::MSAA && msaaReady_;
        if (useMsaa) {
            RenderTexture2D msaaTarget{};
            msaaTarget.id = msaaFbo_;
            msaaTarget.texture.width  = sceneRTWidth_;
            msaaTarget.texture.height = sceneRTHeight_;
            glEnable(GL_MULTISAMPLE);
            BeginTextureMode(msaaTarget);
        } else {
            BeginTextureMode(sceneRT_);
        }
        ClearBackground(clearCol);
        RenderDeathmatchScene(dm, arena, vehicles, settings, camMode, attractMode, clearCol);
        EndTextureMode();
        if (useMsaa) {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, msaaFbo_);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sceneRT_.id);
            glBlitFramebuffer(0, 0, sceneRTWidth_, sceneRTHeight_, 0, 0, sceneRTWidth_, sceneRTHeight_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
        if (!usePost) {
            BeginBlendMode(BLEND_CUSTOM); // The alpha of the scene has no meaning here
            rlSetBlendFactors(RL_ONE, RL_ZERO, RL_FUNC_ADD);
            DrawTexturePro(sceneRT_.texture, { 0.0f, 0.0f, static_cast<float>(sceneRTWidth_), -static_cast<float>(sceneRTHeight_) },
                           { 0.0f, 0.0f, static_cast<float>(GetScreenWidth()), static_cast<float>(GetScreenHeight()) }, { 0.0f, 0.0f }, 0.0f, WHITE);
            EndBlendMode();
        }

        const DmPostFxState& fx = dm.GetPostFx();
        const DmCar& p = dm.GetPlayer();
        const float topSpeed = std::max(1.0f, kDM.archetypes[static_cast<int>(p.archetype)].topSpeed);
        PostPassParams pp{};
        float speedNorm = attractMode ? 0.0f : std::clamp(std::fabs(p.forwardSpeed) / topSpeed, 0.0f, 1.0f);
        pp.boost    = std::clamp((speedNorm - kPost.speedFxStart) / std::max(0.01f, 1.0f - kPost.speedFxStart), 0.0f, 1.0f);
        if (p.nitroRamTimer > 0.0f || p.nitroOn) pp.boost = 1.0f;
        pp.vignette = kPost.vignetteBase + 0.08f + pp.boost * kPost.vignetteBoost;
        pp.chroma   = kPost.chromaBase + pp.boost * kPost.chromaBoost + fx.chromaSpike * 2.5f;
        pp.bloom    = kPost.bloomIntensity * sky.Mix(0.55f, 1.6f, 1.6f, 1.9f) + fx.bloomFlash * 0.35f;
        pp.time     = dm.GetMatchTime();
        pp.sat      = kPost.saturation * 1.08f;
        pp.tint[0]  = sky.Mix(1.03f, 1.06f, 0.98f, 0.98f);
        pp.tint[1]  = 0.99f;
        pp.tint[2]  = sky.Mix(0.98f, 1.00f, 1.06f, 1.06f);
        if (depthCopyOn_) {
            // Colour grading of each mood
            pp.aux = true;
            pp.grain = sky.Mix(0.012f, 0.022f, 0.022f, 0.022f);
            pp.contrast = 0.16f;
            pp.vignette *= sky.Mix(0.35f, 1.0f, 1.0f, 1.0f);
            pp.chroma *= 0.5f;
            const Vector3 dark   = sky.Mix3({ -0.006f, 0.004f, 0.012f }, { 0.004f, 0.000f, 0.016f }, { -0.004f, 0.003f, 0.012f }, { -0.004f, 0.003f, 0.012f });
            const Vector3 bright = sky.Mix3({ 0.026f, 0.012f, -0.016f }, { 0.045f, 0.012f, -0.030f }, { 0.018f, 0.006f, -0.008f }, { 0.018f, 0.006f, -0.008f });
            pp.shadowTint[0] = dark.x;  pp.shadowTint[1] = dark.y;  pp.shadowTint[2] = dark.z;
            pp.highTint[0] = bright.x;  pp.highTint[1] = bright.y;  pp.highTint[2] = bright.z;
        }
        if (grey_ > 0.0f) { // Colours leave, the light goes down a little
            pp.sat *= 1.0f - 0.94f * grey_;
            for (float& c : pp.tint) c += (0.80f - c) * grey_;
            for (float& c : pp.shadowTint) c *= 1.0f - grey_;
            for (float& c : pp.highTint)   c *= 1.0f - grey_;
            pp.bloom *= 1.0f - 0.75f * grey_;
        }
        blackbox::Draw("finition de l'image");
        if (usePost) RunPostPasses(pp, settings);
        real_.UnbindShadows();
    }

    // Screen-space feedback (blast flash, low HP, outside the overtime zone)
    if (attractMode) return;
    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();
    const DmPostFxState& fx = dm.GetPostFx();
    if (fx.bloomFlash > 0.02f) {
        DrawRectangle(0, 0, sw, sh, Color{ 255, 224, 160, static_cast<unsigned char>(std::clamp(fx.bloomFlash, 0.0f, 1.0f) * 46.0f) });
    }
    auto edgeGlow = [&](Color c, float strength) {
        const int t = std::max(24, sh / 7);
        Color a = FadeA(c, std::clamp(strength, 0.0f, 1.0f));
        Color z{ c.r, c.g, c.b, 0 };
        DrawRectangleGradientV(0, 0, sw, t, a, z);
        DrawRectangleGradientV(0, sh - t, sw, t, z, a);
        DrawRectangleGradientH(0, 0, t, sh, a, z);
        DrawRectangleGradientH(sw - t, 0, t, sh, z, a);
    };
    if (fx.hitFlash > 0.02f)     edgeGlow(Color{ 255, 20, 30, 150 }, fx.hitFlash);
    if (fx.lowHpPulse > 0.05f)   edgeGlow(Color{ 255, 24, 40, 105 }, fx.lowHpPulse);
    if (fx.outOfZoneArc > 0.05f) edgeGlow(Color{ 255, 48, 198, 140 }, fx.outOfZoneArc);
}


void Renderer::DrawGarage(const VehicleAssets& vehicles, DmArchetype arch, LookCode look, float time) {
    if (!shaderLoaded_) return;
    blackbox::Draw("garage");
    if (garageRT_.id == 0) {
        garageRT_ = LoadRenderTexture(1280, 620); // Twice the displayed size: smooth edges
        SetTextureFilter(garageRT_.texture, TEXTURE_FILTER_BILINEAR);
    }
    Camera3D cam{};
    const float a = 0.75f + time * 0.45f;
    const float far = arch == DmArchetype::Juggernaut ? 8.5f : 7.5f; // Leaves room for what hangs at the back
    cam.position   = { std::sin(a) * far, 0.35f * far, std::cos(a) * far };
    cam.target     = { 0.0f, 0.78f, 0.0f };
    cam.up         = { 0.0f, 1.0f, 0.0f };
    cam.fovy       = 32.0f;
    cam.projection = CAMERA_PERSPECTIVE;

    // Neutral studio: soft key light, two coloured lamps, no weather and no fog
    const float zero4[4] = {}, style[4] = { 0.0f, 0.0f, kCel.halftoneScale, kCel.halftoneStrength }, clock4[4] = { time, 0.0f, 0.0f, 0.0f };
    const float day[4] = { 0.55f, 0.10f, 0.45f, 1.0f }, fog[3] = { 0.03f, 0.04f, 0.08f }, light[3] = { 0.55f, 0.75f, 0.40f };
    const float off[4] = { 0.0f, -100.0f, 0.0f, 0.0f }, noLamps[64] = {};
    const float fp[16] = { -4.5f, 2.6f, 2.0f, 13.0f, 4.5f, 2.2f, -3.0f, 13.0f, 0.0f, 5.5f, 0.0f, 14.0f }, fc[12] = { 0.9f, 0.25f, 0.7f, 0.2f, 0.75f, 1.0f, 0.75f, 0.75f, 0.8f };
    gfx::SetLit(locLightDir_,     light, SHADER_UNIFORM_VEC3);
    gfx::SetLit(locCamPos_,       &cam.position.x, SHADER_UNIFORM_VEC3);
    gfx::SetLit(locFogColor_,     fog,   SHADER_UNIFORM_VEC3);
    gfx::SetLit(locWeather_,      zero4, SHADER_UNIFORM_VEC4);
    gfx::SetLit(locWeatherExtra_, clock4, SHADER_UNIFORM_VEC4); // Paints that move
    gfx::SetLit(locDayNight_,     day,   SHADER_UNIFORM_VEC4);
    gfx::SetLit(locStyle_,        style, SHADER_UNIFORM_VEC4);
    gfx::SetLit(locPlayerTail_,   off,   SHADER_UNIFORM_VEC4);
    gfx::SetLit(locAheadTail_,    off,   SHADER_UNIFORM_VEC4);
    if (locHeadlightState_ >= 0) gfx::SetLit(locHeadlightState_, zero4, SHADER_UNIFORM_VEC4);
    gfx::SetLit(locStreetLights_, noLamps, SHADER_UNIFORM_VEC4, 16);
    gfx::SetLit(locFlashPos_, fp, SHADER_UNIFORM_VEC4, 4);
    gfx::SetLit(locFlashCol_, fc, SHADER_UNIFORM_VEC3, 4);
    uniformCacheReady_ = false;
    SetCarDamageUniform(nullptr);
    const int noOcc = 0;
    gfx::SetLit(locShadow_, zero4, SHADER_UNIFORM_VEC4);
    gfx::SetLit(locReal_,   zero4, SHADER_UNIFORM_VEC4);
    gfx::SetLit(locOccN_,   &noOcc, SHADER_UNIFORM_INT);

    gfx::SetFamily(false, false);
    BeginTextureMode(garageRT_);
    ClearBackground(Color{ 11, 14, 27, 255 });
    BeginMode3D(cam);
    const Color ring = MakeCarLook(arch, look).glow;
    DrawCylinder({ 0.0f, -0.12f, 0.0f }, 3.05f, 3.15f, 0.10f, 64, Color{ 24, 29, 46, 255 });
    DrawCylinder({ 0.0f, -0.16f, 0.0f }, 3.24f, 3.24f, 0.08f, 64, ring);
    CarDrawState st{};
    st.arch = arch; st.look = look; st.world = MatrixIdentity();
    st.time = time; st.sinceKill = std::fmod(time, 3.5f); // The accessories move here too
    DrawCarShaded(vehicles, st, true);
    EndMode3D();
    EndTextureMode();
    uniformCacheReady_ = false;
}

Color Renderer::DeathmatchClearColor(const DeathmatchWorld& dm) {
    const DmSky sky = dm.GetSky();
    const Vector3 day = Vector3Lerp({ 170, 204, 226 }, { 96, 108, 124 }, sky.rain); // Low grey clouds when it rains
    const Vector3 c   = sky.Mix3(day, Vector3Lerp({ 56, 30, 58 }, { 44, 34, 50 }, sky.rain), { 8, 12, 26 }, { 3, 4, 8 });
    return Color{ static_cast<unsigned char>(c.x + 0.5f), static_cast<unsigned char>(c.y + 0.5f), static_cast<unsigned char>(c.z + 0.5f), 255 };
}

// Rear-view mirror: the scene seen from the roof, looking back, with the costly decor switched off
void Renderer::RenderDeathmatchMirror(const DeathmatchWorld& dm, const CityArena& arena,
                                      const VehicleAssets& vehicles, const Settings& settings) {
    if (!mirrorReady_ || dm.GetCars().empty()) return;
    const DmCar& player = dm.GetPlayer();
    const Camera3D saved = camera_;
    const Vector3 eye = Vector3Transform(vehicles.GetCar(player.archetype, player.look).mirrorEyeOffset, player.BuildWorldMatrix());
    camera_.position   = eye;
    camera_.target     = Vector3Add(eye, Vector3Add(Vector3Scale(player.GetForward(), -35.0f), Vector3{ 0.0f, -0.35f, 0.0f }));
    camera_.up         = Vector3{ 0.0f, 1.0f, 0.0f };
    camera_.fovy       = 36.0f;
    camera_.projection = CAMERA_PERSPECTIVE;

    const Color clearCol = DeathmatchClearColor(dm);
    Settings light = settings;
    light.inkOutlines = false;
    light.postProcessing = false; // No tone mapping behind the mirror pass
    BeginTextureMode(mirrorRT_);
    ClearBackground(clearCol);
    RenderDeathmatchScene(dm, arena, vehicles, light, CameraMode::Cockpit, false, clearCol, true);
    EndTextureMode();
    camera_ = saved;
}

// Ink outlines (inverted hulls) around the cars close to the camera
void Renderer::DrawInkPass(const DeathmatchWorld& dm, const VehicleAssets& vehicles, CameraMode camMode, bool attractMode) {
    if (!inkShaderLoaded_) return;
    static const float ink[4] = { kCel.inkR / 255.0f, kCel.inkG / 255.0f, kCel.inkB / 255.0f, 1.0f };
    BeginOutline(ink, { kCel.inkThickness, kCel.inkDistRef, kCel.inkMinScale, kCel.inkMaxScale }, { kCel.inkFadeStart, kCel.inkFadeEnd, kCel.inkAlpha, 1.0f });
    const Vector3 fwd = Vector3Normalize(Vector3Subtract(camera_.target, camera_.position));
    for (const auto& c : dm.GetCars()) {
        if (!c.alive || (c.isPlayer && camMode == CameraMode::Cockpit && !attractMode)) continue;
        if (!c.isPlayer && !attractMode && !dm.IsMatchOver()) continue; // Has its coloured one
        const Vector3 d = Vector3Subtract(c.pos, camera_.position);
        if (Vector3LengthSqr(d) > kCel.inkFadeEnd * kCel.inkFadeEnd || Vector3DotProduct(d, fwd) < -8.0f) continue;
        VehicleVisualDamage vd = c.BuildVisualDamage(dm.GetMatchTime());
        vehicles.DrawCarInk(MakeDrawState(c, vd, false, false), inkShader_);
    }
    EndOutline();
}

// Outline of an opponent, whatever the drawing style: red, gold for the most wanted one. Drawn just before the car,
// which then covers everything but the edge
void Renderer::DrawRivalOutline(const DmCar& c, const CarDrawState& st, const VehicleAssets& vehicles) {
    static const float red[4] = { 1.0f, 0.06f, 0.05f, 1.0f }, gold[4] = { 1.0f, 0.72f, 0.05f, 1.0f };
    if (!inkShaderLoaded_ || Vector3DistanceSqr(c.pos, camera_.position) > kCel.rivalFadeEnd * kCel.rivalFadeEnd) return;
    BeginOutline(c.mostWanted ? gold : red, { kCel.rivalThickness, kCel.inkDistRef, kCel.rivalMinScale, kCel.rivalMaxScale }, { kCel.rivalFadeStart, kCel.rivalFadeEnd, 1.0f, 1.0f });
    vehicles.DrawCarInk(st, inkShader_);
    EndOutline();
}

void Renderer::BeginOutline(const float* color, Vector4 width, Vector4 fade) {
    rlDrawRenderBatchActive();
    rlSetCullFace(RL_CULL_FACE_FRONT);
    rlDisableDepthMask();
    BeginShaderMode(inkShader_);
    SetShaderValue(inkShader_, locInkCamPos_, &camera_.position, SHADER_UNIFORM_VEC3);
    SetShaderValue(inkShader_, locInkColor_,  color,  SHADER_UNIFORM_VEC4);
    SetShaderValue(inkShader_, locInkParams_, &width, SHADER_UNIFORM_VEC4);
    SetShaderValue(inkShader_, locInkFade_,   &fade,  SHADER_UNIFORM_VEC4);
}

void Renderer::EndOutline() {
    EndShaderMode();
    rlEnableDepthMask();
    rlSetCullFace(RL_CULL_FACE_BACK);
    rlDrawRenderBatchActive();
}

void Renderer::RenderDeathmatchScene(const DeathmatchWorld& dm, const CityArena& arena,
                                     const VehicleAssets& vehicles, const Settings& settings,
                                     CameraMode camMode, bool attractMode, Color fogColor, bool mirrorPass) {
    const DmSky sky       = dm.GetSky();
    const bool  blackout  = sky.black > 0.99f, sunny = sky.day > 0.99f; // Fully settled: some passes are useless
    const float rainK     = sky.rain;
    const float lampK     = 1.0f - sky.day;              // Artificial lights only show when the sun goes down
    const float glowK     = 0.30f + 0.70f * lampK;
    auto        lerp      = [](float a, float b, float k) { return a + (b - a) * k; };
    // The sun goes down, the light dies, then the moon takes over: the shadows never sweep across the city
    const Vector3 sunDay  = Vector3Normalize({ 0.62f, 0.78f, 0.40f }), sunDusk = Vector3Normalize({ 0.85f, 0.27f, 0.42f }), moonDir = Vector3Normalize({ -0.45f, 0.50f, 0.55f });
    const float sunUp     = sky.day + sky.dusk, lowSun = sunUp > 0.001f ? sky.dusk / sunUp : 1.0f;
    const bool  moonLit   = sunUp < 0.5f;
    const float lightOff  = 1.0f - std::clamp(std::fabs(sunUp - 0.5f) / 0.45f, 0.0f, 1.0f);
    const Vector3 keyDir  = moonLit ? moonDir : Vector3Normalize(Vector3Lerp(sunDay, sunDusk, lowSun));
    const Vector3 sunSeen = Vector3Normalize(Vector3Lerp(Vector3Lerp(sunDay, Vector3Normalize({ 0.85f, 0.11f, 0.42f }), lowSun), Vector3Normalize({ 0.85f, -0.55f, 0.42f }),
                                                         sky.night * sky.night * (1.0f - sky.black)));
    // Changes of light: what is drawn from time to time (sky map, far shadows) follows closely
    const int   skyKey    = static_cast<int>((sky.day * 3.0f + sky.dusk * 7.0f + sky.black * 13.0f + sky.rain * 5.0f + sky.wet) * 24.0f) * 2 + (moonLit ? 1 : 0);
    const float wTime     = dm.GetMatchTime();
    const bool  realistic = (settings.visualQuality == VisualQuality::Realistic);
    const DmCar& player   = dm.GetPlayer();
    const Vector3 camFwd  = Vector3Normalize(Vector3Subtract(camera_.target, camera_.position));
    const int   detail    = std::clamp(settings.cityDetail, 0, 3);
    const float cityDist  = mirrorPass ? std::min(420.0f, kGfx.viewDist[detail]) : kGfx.viewDist[detail];
    const float lodDist   = mirrorPass ? 60.0f : kGfx.lodDist[detail];
    const int   reflQuality = std::clamp(settings.reflections, 0, 2);
    // Simplified copy of a building beyond a distance
    auto isFar = [&](const CityBuilding& b, float limit) {
        const float dx = b.center.x - camera_.position.x, dz = b.center.z - camera_.position.z, r = limit + b.halfW + b.halfD;
        return dx * dx + dz * dz > r * r;
    };

    // Outside the view, or too far away. Where the view is not known yet (shadows): only what is behind the camera
    gfx::Frustum view;
    bool inView = false;
    auto visible = [&](Vector3 c, float radius, float maxDist) {
        Vector3 d = Vector3Subtract(c, camera_.position);
        if (Vector3LengthSqr(d) > (maxDist + radius) * (maxDist + radius)) return false;
        return Vector3DotProduct(d, camFwd) > -radius && (!inView || view.Sphere(c, radius * 1.3f + 2.0f));
    };

    auto dark = [](const CityBuilding& b) { return b.stage >= 2 || (b.state != CityBuildingState::Intact && b.collapseTimer > 0.25f); }; // Signs and screens go out first
    auto powerOf = [&](const CityBuilding& b) { return sky.Power(b.seed | 1u); };
    auto lampPower = [&](const CityLightProp& lp) { return lampK * sky.Power(static_cast<uint32_t>(lp.pos.x * 7.0f + lp.pos.z * 131.0f) | 1u); };
    auto grey    = [](float k) { const auto v = static_cast<unsigned char>(255.0f * std::clamp(k, 0.0f, 1.0f)); return Color{ v, v, v, 255 }; };
    // Building in place, or cut into sections while it falls
    auto placeAt = [](const Matrix& m) { rlMultMatrixf(MatrixToFloat(m)); };
    auto drawBuilding = [&](const CityBuilding& b, const gfx::CityMesh& m, bool mirrored, bool floors, Color tint = WHITE, bool neon = false) {
        const bool hurt = shaderLoaded_ && b.hp < b.maxHp;
        gfx::SetDamaged(hurt || b.state != CityBuildingState::Intact);
        if (hurt) {
            float holes[16 * 4];
            const int n = std::min(16, static_cast<int>(b.holes.size()));
            for (int i = 0; i < n; ++i) {
                const FacadeHole& h = b.holes[static_cast<size_t>(i)];
                holes[i * 4] = h.u; holes[i * 4 + 1] = h.y; holes[i * 4 + 2] = h.side; holes[i * 4 + 3] = h.r;
            }
            const float bite[4] = { b.biteX, b.biteY, b.biteZ, b.biteSize }, st[4] = { 1.0f - std::max(0.0f, b.hp) / b.maxHp, 0.0f, 0.0f, 0.0f };
            if (n > 0) gfx::SetLit(locHoles_, holes, SHADER_UNIFORM_VEC4, n);
            gfx::SetLit(locHoleN_, &n, SHADER_UNIFORM_INT);
            gfx::SetLit(locBite_, bite, SHADER_UNIFORM_VEC4);
            gfx::SetLit(locFacade_, st, SHADER_UNIFORM_VEC4);
        }
        auto healthy = [&]() { // Before anything else is drawn
            if (!hurt) return;
            const float zero[4] = {}; const int none = 0;
            gfx::SetLit(locHoleN_, &none, SHADER_UNIFORM_INT);
            gfx::SetLit(locBite_, zero, SHADER_UNIFORM_VEC4);
            gfx::SetLit(locFacade_, zero, SHADER_UNIFORM_VEC4);
        };
        rlPushMatrix();
        if (mirrored) { rlTranslatef(0.0f, 2.0f * b.center.y, 0.0f); rlScalef(1.0f, -1.0f, 1.0f); } // Hangs under its own street level
        if (b.state != CityBuildingState::Collapsing || !shaderLoaded_) {
            placeAt(b.CollapseMatrix(0));
            gfx::DrawCity(m, tint, neon);
            gfx::SetDamaged(false);
            healthy();
            if (floors && b.biteSize > 0.0f) { // Floors laid bare by the missing corner, in front of the inner walls
                const float sx = b.biteX > 0.0f ? 1.0f : -1.0f, sz = b.biteZ > 0.0f ? 1.0f : -1.0f, cut = b.biteSize * 0.72f, in = b.biteSize * 1.25f;
                auto box = [&](float x0, float x1, float y0, float y1, float z0, float z1, Color c) {
                    rlPushMatrix();
                    rlTranslatef(0.5f * (x0 + x1), 0.5f * (y0 + y1), 0.5f * (z0 + z1));
                    rlScalef(std::fabs(x1 - x0), (y1 - y0) / 0.8f, std::fabs(z1 - z0));
                    DrawShadedBlock(1.0f, c);
                    rlPopMatrix();
                };
                const float ex = sx * (b.halfW - 0.5f), ez = sz * (b.halfD - 0.5f);
                for (float y = b.biteY - 0.3f; y < b.height - 1.5f; y += 3.6f) {
                    const float step = 0.5f * std::fmod(y * 0.7f, 1.6f); // Each floor broken at another place
                    box(-ex, ex, y, y + 0.35f, -ez, ez - sz * (cut + step), Color{ 112, 104, 96, 255 });
                    box(-ex, ex - sx * (cut + 0.8f - step), y, y + 0.35f, ez - sz * (cut + step), ez, Color{ 112, 104, 96, 255 });
                }
                box(ex - sx * in, ex - sx * (in + 0.4f), b.biteY - 1.0f, b.height - 0.6f, -ez, ez, Color{ 74, 66, 62, 255 });
                box(-ex, ex, b.biteY - 1.0f, b.height - 0.6f, ez - sz * in, ez - sz * (in + 0.4f), Color{ 82, 72, 66, 255 });
            }
        } else {
            const int n = b.CollapseSections();
            float clip[4] = { 0.0f, 1.0f, 0.0f, -1e6f };
            if (!mirrored) {
                const Vector4 plane = arena.CollapseClip(b);
                clip[0] = plane.x; clip[1] = plane.y; clip[2] = plane.z; clip[3] = plane.w;
            }
            gfx::SetLit(locClip_, clip, SHADER_UNIFORM_VEC4);
            for (int i = 0; i < n; ++i) {
                const float y0 = b.height * static_cast<float>(i) / static_cast<float>(n), y1 = b.height * static_cast<float>(i + 1) / static_cast<float>(n);
                const float slice[4] = { i == 0 ? -100.0f : y0, i == n - 1 ? 1000.0f : y1, 1.0f, 0.0f };
                gfx::SetLit(locSlice_, slice, SHADER_UNIFORM_VEC4);
                rlPushMatrix();
                placeAt(b.CollapseMatrix(i));
                gfx::DrawCity(m, tint, neon);
                if (floors && b.collapseTimer > 0.4f) { // Broken floors seen through the cuts
                    for (int e = 0; e < 2; ++e) {
                        if ((e == 0 && i == 0) || (e == 1 && i == n - 1)) continue;
                        rlPushMatrix();
                        rlTranslatef(0.0f, e == 0 ? y0 + 0.3f : y1 - 0.3f, 0.0f);
                        rlScalef(b.halfW * 1.92f, 0.6f, b.halfD * 1.75f);
                        DrawShadedBlock(1.0f, Color{ 58, 55, 54, 255 });
                        rlPopMatrix();
                    }
                }
                rlPopMatrix();
            }
            rlDrawRenderBatchActive();
            const float off[4] = {};
            gfx::SetLit(locSlice_, off, SHADER_UNIFORM_VEC4);
            gfx::SetDamaged(false);
            healthy();
        }
        rlPopMatrix();
    };
    // Cranes: they fall with the top of their building. The ball hangs over the avenue, or rolls
    auto drawCranes = [&](float maxDist) {
        const auto& cranes = arena.GetCranes();
        for (size_t i = 0; i < cranes.size() && arena.IsGpuReady(); ++i) {
            const CityCrane& c = cranes[i];
            const CityBuilding& home = arena.GetBuildings()[static_cast<size_t>(c.buildingIdx)];
            if (home.state != CityBuildingState::Rubble && visible(c.mast, c.jib + 20.0f, maxDist)) {
                rlPushMatrix();
                placeAt(home.CollapseMatrix(home.CollapseSections() - 1));
                gfx::DrawModel(arena.GetCraneModel(c.id), { 0, 0, 0 }, 1.0f, WHITE);
                rlPopMatrix();
            }
            if (i >= dm.GetBalls().size()) continue;
            const DmWreckingBall& b = dm.GetBalls()[i];
            if (b.state == DmWreckingBall::State::Gone || !visible(b.pos, 30.0f, maxDist)) continue;
            rlPushMatrix();
            rlTranslatef(b.pos.x, b.pos.y, b.pos.z);
            if (b.state == DmWreckingBall::State::Rolling) { // Around the axis across its path
                const float l = std::max(0.01f, std::hypot(b.vel.x, b.vel.z));
                rlRotatef(b.roll * RAD2DEG, b.vel.z / l, 0.0f, -b.vel.x / l);
            }
            gfx::DrawModel(arena.GetBallModel(), { 0, 0, 0 }, 1.0f, WHITE);
            rlPopMatrix();
            if (b.state == DmWreckingBall::State::Hanging) {
                const float y0 = b.pos.y + kDM.craneBallRadius, y1 = c.mast.y + c.mastH - 0.6f;
                rlPushMatrix();
                rlTranslatef(b.pos.x, 0.5f * (y0 + y1), b.pos.z);
                rlScalef(0.13f, (y1 - y0) / 0.8f, 0.13f);
                DrawShadedBlock(1.0f, Color{ 40, 42, 48, 255 });
                rlPopMatrix();
            }
        }
        rlDrawRenderBatchActive();
    };
    auto drawHazard = [&](const ExplosiveProp& ep) { // Laid along the street, on its slope
        const Vector3 up = arena.TerrainNormal(ep.pos.x, ep.pos.z);
        rlPushMatrix();
        rlTranslatef(ep.pos.x, ep.pos.y, ep.pos.z);
        if (std::fabs(arena.RelativeY(ep.pos)) < 1.0f) rlRotatef(std::acos(std::clamp(up.y, -1.0f, 1.0f)) * RAD2DEG, up.z + 1e-5f, 0.0f, -up.x);
        rlRotatef(static_cast<float>((ep.id * 37) % 12) * 30.0f, 0.0f, 1.0f, 0.0f);
        gfx::DrawModel(arena.GetPropModel(ep.kind), { 0, 0, 0 }, 1.0f, WHITE);
        rlPopMatrix();
    };
    // Trees and furniture far away: simplified copies. Beyond propDist they are no longer drawn
    const float propLod = kGfx.propLod[detail], propDist = settings.lightMode ? kGfx.propDistLight : kGfx.propDist;
    auto isDistant = [&](Vector3 p) { return gfx::savings.farProps && Vector3DistanceSqr(p, camera_.position) > propLod * propLod; };
    auto drawStreetProp = [&](const CityLightProp& lp, bool distant) {
        if (lp.kind == CityLightPropKind::ParkedCar || lp.kind == CityLightPropKind::ParkedVan) {
            vehicles.DrawCivilian(lp.kind == CityLightPropKind::ParkedVan, MatrixIdentity(), lp.neonCol);
        } else gfx::DrawModel(arena.GetStreetPropModel(lp.kind, distant), { 0, 0, 0 }, 1.0f, WHITE);
    };
    auto placeStreetProp = [&](const CityLightProp& lp, bool distant) { // Standing, or knocked over by a car
        rlPushMatrix();
        rlTranslatef(lp.pos.x, lp.pos.y, lp.pos.z);
        rlRotatef(lp.yaw * RAD2DEG, 0.0f, 1.0f, 0.0f);
        if (lp.pitch != 0.0f) rlRotatef(lp.pitch * RAD2DEG, 1.0f, 0.0f, 0.0f);
        if (lp.roll != 0.0f)  rlRotatef(lp.roll * RAD2DEG, 0.0f, 0.0f, 1.0f);
        drawStreetProp(lp, distant);
        rlPopMatrix();
    };
    auto drawBit = [&](const SceneBit& b) {
        const float k = b.size * std::clamp(b.life * 1.5f, 0.0f, 1.0f);
        rlPushMatrix();
        rlTranslatef(b.pos.x, b.pos.y, b.pos.z);
        rlRotatef(b.rot.y * RAD2DEG, 0.0f, 1.0f, 0.0f);
        rlRotatef(b.rot.z * RAD2DEG, 0.0f, 0.0f, 1.0f);
        rlRotatef(b.rot.x * RAD2DEG, 1.0f, 0.0f, 0.0f);
        rlScalef(k, k, k);
        if (b.kind >= kBitRuin)            gfx::DrawModel(arena.GetRuinModel(b.kind - kBitRuin), { 0, 0, 0 }, 1.0f, WHITE);
        else if (b.kind < kCarBitModels)   gfx::DrawModel(arena.GetCarBitModel(b.kind), { 0, 0, 0 }, 1.0f, b.color);
        else if (b.kind == kBitTurret)     { gfx::DrawModel(vehicles.Weapons().turretBase, { 0, 0, 0 }, 1.0f, Color{ 120, 116, 112, 255 }); gfx::DrawModel(vehicles.Weapons().turretBarrel, { 0, kGatlingAxisY, 0 }, 1.0f, Color{ 120, 116, 112, 255 }); }
        else if (b.kind == kBitDuck || b.kind == kBitPopcorn) gfx::DrawModel(b.kind == kBitDuck ? vehicles.Weapons().accessory[1] : vehicles.Weapons().popcorn, { 0, 0, 0 }, 1.0f, WHITE);
        else { const VehicleModelSet& v = vehicles.GetCar(b.archetype, b.look); gfx::DrawModel(b.kind == kBitFrontWheel ? v.frontWheel : v.rearWheel, { 0, 0, 0 }, 1.0f, WHITE); }
        rlPopMatrix();
    };
    auto drawWreck = [&](const CarWreck& w) {
        CarDrawState st{};
        static VehicleVisualDamage vd{};
        vd.frontDetached = vd.mirrorLDetached = vd.mirrorRDetached = true;
        st.arch = w.archetype; st.look = w.look; st.charred = true; st.damage = &vd;
        st.world = MatrixMultiply(MatrixMultiply(MatrixRotateZ(w.tilt), MatrixRotateY(w.yaw)), MatrixTranslate(w.pos.x, w.pos.y - 0.12f - 0.8f * std::clamp(1.0f - w.life, 0.0f, 1.0f), w.pos.z));
        return st;
    };
    auto drawTraffic = [&](const DmTrafficUnit& u) {
        const Matrix tm = MatrixMultiply(MatrixRotateY(u.yaw), MatrixTranslate(u.pos.x, u.pos.y, u.pos.z));
        if (u.isTanker) {
            rlPushMatrix(); placeAt(tm);
            gfx::DrawModel(arena.GetTankerModel(), { 0, 0, 0 }, 1.0f, u.carrier ? u.color : WHITE);
            rlPopMatrix();
        }
        else if (u.convoy == 2) { // Armoured truck, the super weapon on its back
            vehicles.DrawConvoyTruck(tm);
        }
        else if (u.isDrone) vehicles.DrawDrone(tm, wTime);
        else                vehicles.DrawCivilian(u.isVan, tm, u.color);
    };

    float fogCol[3] = { fogColor.r / 255.0f, fogColor.g / 255.0f, fogColor.b / 255.0f };
    const float groundWet = lerp(sky.Mix(0.0f, 0.30f, 0.46f, 0.46f), 0.80f, sky.wet); // Streets never fully dry out
    float wVec[4]   = { 0.80f * sky.wet, lerp(sky.Mix(0.05f, 0.10f, 0.10f, 0.10f), 0.10f, rainK), 0.55f * rainK, lerp(sky.Mix(0.08f, 0.15f, 0.15f, 0.15f), 0.70f, rainK) };
    float dnVec[4]  = { sky.Mix(1.0f, 0.12f, 0.0f, 0.0f), sky.Mix(0.0f, 0.88f, 0.0f, 0.0f), sky.Mix(0.0f, 0.25f, 1.0f, 1.0f), sky.Mix(0.0f, 1.0f, 1.0f, 0.0f) };
    const bool adv = realistic && shaderLoaded_ && real_.Ready(); // Shadow maps, sky map, relief textures, planar reflection
    // The light comes from the sun or the moon drawn in the sky, so that the shadows agree with it
    float lDir[3]   = { keyDir.x, keyDir.y, keyDir.z };
    float zero4[4]  = { 0.0f, 0.0f, 0.0f, 0.0f };
    gfx::SetFamily(adv, settings.celShading);

    if (shaderLoaded_) {
        float stVec[4]     = { settings.celShading ? 1.0f : 0.0f, settings.postProcessing ? 1.0f : 0.0f,
                               kCel.halftoneScale, kCel.halftoneStrength };
        float roadExtra[4] = { wTime, 0.0f, 0.0f, 1.0f };
        float offTail[4]   = { 0.0f, -100.0f, 0.0f, 0.0f };
        gfx::SetLit(locLightDir_,     lDir,  SHADER_UNIFORM_VEC3);
        gfx::SetLit(locCamPos_,       &camera_.position.x, SHADER_UNIFORM_VEC3);
        gfx::SetLit(locFogColor_,     fogCol, SHADER_UNIFORM_VEC3);
        gfx::SetLit(locWeather_,      wVec,   SHADER_UNIFORM_VEC4);
        gfx::SetLit(locWeatherExtra_, roadExtra, SHADER_UNIFORM_VEC4);
        gfx::SetLit(locDayNight_,     dnVec,  SHADER_UNIFORM_VEC4);
        gfx::SetLit(locStyle_,        stVec,  SHADER_UNIFORM_VEC4);
        if (locSnow_ >= 0) gfx::SetLit(locSnow_, zero4, SHADER_UNIFORM_VEC4);
        gfx::SetLit(locPlayerTail_,   offTail, SHADER_UNIFORM_VEC4);
        gfx::SetLit(locAheadTail_,    offTail, SHADER_UNIFORM_VEC4);

        // 16 nearest street lamps still standing light the road (none during a Blackout)
        constexpr int kMaxLamps = 16;
        float slData[kMaxLamps * 4] = {};
        if (!blackout && !sunny) {
            const Vector3 focus = attractMode ? camera_.target
                : Vector3Add(player.pos, Vector3Scale(player.GetForward(), 30.0f));
            float bestD2[kMaxLamps];
            int   count = 0;
            for (const auto& lp : arena.GetLightProps()) {
                if (lp.knocked || lp.kind != CityLightPropKind::StreetLamp) continue;
                float dx = lp.pos.x - focus.x, dz = lp.pos.z - focus.z;
                float d2 = dx * dx + dz * dz;
                if (d2 > 200.0f * 200.0f) continue;
                int slot = count;
                if (count < kMaxLamps) {
                    ++count;
                } else {
                    slot = 0;
                    for (int k = 1; k < kMaxLamps; ++k) if (bestD2[k] > bestD2[slot]) slot = k;
                    if (d2 >= bestD2[slot]) continue;
                }
                bestD2[slot] = d2;
                slData[slot * 4 + 0] = lp.pos.x;
                slData[slot * 4 + 1] = lp.pos.y + 6.2f;
                slData[slot * 4 + 2] = lp.pos.z;
                slData[slot * 4 + 3] = 0.62f * lampK * sky.Power(static_cast<uint32_t>(lp.pos.x * 7.0f + lp.pos.z * 131.0f) | 1u) * std::clamp((200.0f - std::sqrt(d2)) / 60.0f, 0.0f, 1.0f);
            }
        }
        float slCol[4] = { 1.10f, 1.00f, 0.86f, 17.0f }; // Many lamps: tight pools with darkness in between
        gfx::SetLit(locStreetLights_, slData, SHADER_UNIFORM_VEC4, kMaxLamps);
        gfx::SetLit(locStreetLightColor_, slCol, SHADER_UNIFORM_VEC4);

        // Player headlights
        Vector3 hlPos{ 0.0f, -100.0f, 0.0f };
        Vector3 hlDir{ 0.0f, 0.0f, 1.0f };
        float   hlSt[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        if (player.alive && !attractMode && !sunny) {
            Matrix wm = player.BuildWorldMatrix();
            hlDir = Vector3Normalize(Vector3{ wm.m8, wm.m9, wm.m10 });
            hlPos = Vector3Add(player.pos, Vector3Add(Vector3Scale(hlDir, 2.0f), Vector3{ 0.0f, 0.75f, 0.0f }));
            hlSt[0] = player.visHlLBroken ? 0.0f : 1.0f;
            hlSt[1] = player.visHlRBroken ? 0.0f : 1.0f;
            hlSt[2] = 0.5f * (hlSt[0] + hlSt[1]) * lampK;
        }
        gfx::SetLit(locHeadlightPos_, &hlPos, SHADER_UNIFORM_VEC3);
        gfx::SetLit(locHeadlightDir_, &hlDir, SHADER_UNIFORM_VEC3);
        if (locHeadlightState_ >= 0) gfx::SetLit(locHeadlightState_, hlSt, SHADER_UNIFORM_VEC4);
        uniformCacheReady_ = false;
        SetCarDamageUniform(nullptr);

        // The four strongest flashes seen from the camera become real lights
        struct Flash { Vector3 p; float range; Vector3 c; float score; };
        std::vector<Flash> fl;
        auto flash = [&](Vector3 p, float range, Color c, float power) {
            const float d = Vector3Distance(p, camera_.position);
            if (power < 0.02f || d > 260.0f) return;
            fl.push_back({ p, range, { c.r / 255.0f * power, c.g / 255.0f * power, c.b / 255.0f * power }, power * range / (20.0f + d) });
        };
        for (const auto& sw : dm.GetShockwaves()) {
            const float a = std::clamp(sw.life / std::max(0.01f, sw.maxLife), 0.0f, 1.0f);
            flash({ sw.pos.x, sw.pos.y + 1.8f, sw.pos.z }, 12.0f + sw.maxRadius * 1.9f, sw.color, 3.6f * a * a);
        }
        for (const auto& pr : dm.GetProjectiles()) {
            const Color pc = pr.kind == DmWeaponKind::HomingMissiles ? Color{ 255, 90, 190, 255 } : Color{ 255, 170, 70, 255 };
            flash(pr.DrawPos(), 17.0f, pc, 2.2f);
        }
        for (const auto& c : dm.GetCars()) {
            if (!c.alive) continue;
            const Vector3 f = c.GetForward();
            if (c.sinceShot < 0.045f)   flash({ c.pos.x + f.x * 2.4f, c.pos.y + 1.7f, c.pos.z + f.z * 2.4f }, 11.0f, Color{ 255, 196, 96, 255 }, 1.9f);
            if (c.nitroOn)              flash({ c.pos.x - f.x * 3.2f, c.pos.y + 0.7f, c.pos.z - f.z * 3.2f }, 9.0f, Color{ 255, 140, 60, 255 }, 1.1f);
            if (c.nitroRamTimer > 0.0f) flash({ c.pos.x - f.x * 3.4f, c.pos.y + 0.7f, c.pos.z - f.z * 3.4f }, 13.0f, Color{ 70, 160, 255, 255 }, 1.8f);
        }
        for (const auto& f : dm.GetFlares()) flash(f.pos, 12.0f, Color{ 255, 190, 110, 255 }, 0.8f);
        std::sort(fl.begin(), fl.end(), [](const Flash& a, const Flash& b) { return a.score > b.score; });
        float fp[16] = {}, fc[12] = {};
        for (size_t i = 0; i < std::min<size_t>(4, fl.size()); ++i) {
            fp[i * 4] = fl[i].p.x; fp[i * 4 + 1] = fl[i].p.y; fp[i * 4 + 2] = fl[i].p.z; fp[i * 4 + 3] = fl[i].range;
            fc[i * 3] = fl[i].c.x; fc[i * 3 + 1] = fl[i].c.y; fc[i * 3 + 2] = fl[i].c.z;
        }
        gfx::SetLit(locFlashPos_, fp, SHADER_UNIFORM_VEC4, 4);
        gfx::SetLit(locFlashCol_, fc, SHADER_UNIFORM_VEC3, 4);

        // Same lights for the haze
        gather_.light     = { lDir[0], lDir[1], lDir[2] };
        gather_.sunColor  = moonLit ? Vector3{ 0.42f, 0.54f, 0.85f } : Vector3Lerp({ 1.0f, 0.93f, 0.80f }, { 1.0f, 0.52f, 0.26f }, lowSun);
        gather_.sunPower  = (moonLit ? lerp(0.35f, 0.10f, rainK) : lerp(lerp(0.85f, 1.5f, lowSun), 0.12f, rainK)) * (1.0f - lightOff);
        gather_.haze      = lerp(sky.Mix(0.0035f, 0.0065f, 0.0065f, 0.0065f), 0.011f, rainK);
        gather_.lampPower = 3.2f;
        gather_.headPos   = hlPos;
        gather_.headDir   = hlDir;
        gather_.headPower = hlSt[2] * 1.5f;
        gather_.time      = wTime;
        gather_.ao        = sky.Mix(0.62f, 0.75f, 0.90f, 0.90f); // The open sky fills the corners by day
        std::memcpy(gather_.lamps, slData, sizeof(slData));
        std::memcpy(gather_.flashPos, fp, sizeof(fp));
        std::memcpy(gather_.flashCol, fc, sizeof(fc));
    }

    auto drawSky = [&](float flipY) {
        if (!skyShaderLoaded_) return;
        const float realF = realistic ? 1.0f : 0.0f;
        const Vector3 sunVis = sunSeen;
        float   cel[4]  = { (kDayNight.nightHour / 24.0f) * 2.0f * PI + kSky.starPhaseOffsetRad, kSky.moonPhase, kSky.starBrightness, kSky.milkyWayStrength };
        float   skyW[4] = { wVec[0], 0.10f, wVec[2], lerp(sky.Mix(0.30f, 0.12f, 0.12f, 0.12f), 0.82f, rainK) };
        SetShaderValue(skyShader_, locSkyLightDir_,   lDir,    SHADER_UNIFORM_VEC3);
        SetShaderValue(skyShader_, locSkySunTrueDir_, &sunVis, SHADER_UNIFORM_VEC3);
        if (locSkyMoonDir_ >= 0)   SetShaderValue(skyShader_, locSkyMoonDir_,   &moonDir, SHADER_UNIFORM_VEC3);
        if (locSkyCelestial_ >= 0) SetShaderValue(skyShader_, locSkyCelestial_, cel,      SHADER_UNIFORM_VEC4);
        SetShaderValue(skyShader_, locSkyFogColor_,  fogCol, SHADER_UNIFORM_VEC3);
        SetShaderValue(skyShader_, locSkyWeather_,   skyW,   SHADER_UNIFORM_VEC4);
        SetShaderValue(skyShader_, locSkyDayNight_,  dnVec,  SHADER_UNIFORM_VEC4);
        SetShaderValue(skyShader_, locSkyTime_,      &wTime, SHADER_UNIFORM_FLOAT);
        SetShaderValue(skyShader_, locSkyRealistic_, &realF, SHADER_UNIFORM_FLOAT);
        if (locSkySnow_ >= 0) SetShaderValue(skyShader_, locSkySnow_, zero4, SHADER_UNIFORM_VEC4);
        rlDisableBackfaceCulling();
        rlDisableDepthMask();
        rlPushMatrix();
        rlTranslatef(camera_.position.x, camera_.position.y, camera_.position.z);
        rlScalef(kSky.skyDomeRadius, flipY * kSky.skyDomeRadius, kSky.skyDomeRadius);
        gfx::DrawModel(skyDomeModel_, { 0, 0, 0 }, 1.0f, WHITE);
        rlPopMatrix();
        rlEnableDepthMask();
        rlEnableBackfaceCulling();
    };
    // Seen from close: jointed bodies, with knees, elbows, real clothes and a walk that plants its feet
    const bool realPeople = settings.cityDetail >= 1;
    auto drawPerson = [&](const DmPedestrian& p, int i, const Matrix& base, float legL, float legR, float armL, float armR, float spd, bool panic, bool flying) {
        static const Color kTop[10] = { { 46, 58, 82, 255 }, { 40, 42, 46, 255 }, { 176, 158, 130, 255 }, { 206, 204, 198, 255 }, { 84, 90, 62, 255 }, { 112, 40, 44, 255 }, { 72, 104, 140, 255 }, { 150, 92, 52, 255 }, { 118, 124, 130, 255 }, { 196, 150, 60, 255 } };
        static const Color kLeg[6] = { { 48, 62, 92, 255 }, { 34, 35, 40, 255 }, { 128, 114, 92, 255 }, { 74, 92, 122, 255 }, { 88, 88, 92, 255 }, { 58, 52, 46, 255 } };
        static const Color kSkinR[4] = { { 222, 172, 144, 255 }, { 196, 142, 110, 255 }, { 138, 92, 66, 255 }, { 88, 58, 44, 255 } };
        static const Color kHairR[5] = { { 32, 24, 20, 255 }, { 66, 44, 30, 255 }, { 150, 112, 66, 255 }, { 120, 118, 116, 255 }, { 22, 20, 22, 255 } };
        const uint32_t h = static_cast<uint32_t>(i) * 2654435761u;
        const bool woman = (h >> 7) & 1u, coat = ((h >> 9) % 4u) == 0u, skirt = woman && !coat && ((h >> 11) % 3u) == 0u, bag = ((h >> 13) % 4u) == 0u, cap = !woman && ((h >> 15) % 4u) == 0u, bare = ((h >> 17) % 3u) == 0u && !coat && rainK < 0.3f;
        const Color top = kTop[(h >> 19) % 10u], leg = kLeg[(h >> 23) % 6u], skin = kSkinR[(h >> 5) % 4u], hair = kHairR[(h >> 3) % 5u], shoe = (h & 64u) ? Color{ 205, 203, 198, 255 } : Color{ 44, 38, 36, 255 };
        const float size = (woman ? 0.95f : 1.02f) * (0.96f + 0.08f * static_cast<float>((h >> 26) & 15u) / 15.0f), wide = (woman ? 0.90f : 1.0f) * (0.95f + 0.22f * static_cast<float>((h >> 21) & 7u) / 7.0f);
        const bool walking = p.state == PedState::Walk && !panic && !flying;
        const float ph = walking ? wTime * 5.6f + static_cast<float>(i) * 1.7f : wTime * 13.0f + static_cast<float>(i) * 1.7f;
        float kneeL = 0.0f, kneeR = 0.0f, elbowL = 18.0f, elbowR = 18.0f, twist = 0.0f, lean = 0.0f, bob = 0.0f;
        if (walking) {
            const float a = std::clamp(spd * 17.0f, 0.0f, 27.0f), k = a / 27.0f;
            legL = a * std::sin(ph) + 3.0f * k; legR = -a * std::sin(ph) + 3.0f * k;
            kneeL = 5.0f + 52.0f * k * std::pow(std::max(0.0f, std::cos(ph - 0.35f)), 1.6f); kneeR = 5.0f + 52.0f * k * std::pow(std::max(0.0f, -std::cos(ph - 0.35f)), 1.6f);
            armL = -0.85f * a * std::sin(ph); armR = -armL; elbowL = 14.0f + 0.7f * std::max(0.0f, armL); elbowR = 14.0f + 0.7f * std::max(0.0f, armR);
            twist = 6.0f * k * std::sin(ph); lean = 2.0f * k; bob = -0.022f * k * std::fabs(std::sin(ph)) - 0.004f;
            if (spd < 0.2f) { bob = 0.0f; armL = armR = 2.0f; lean = 1.2f * std::sin(wTime * 0.9f + static_cast<float>(i)); if (h & 32u) { armR = 32.0f; elbowR = 105.0f; } } // Waiting, some on the phone
        } else if (panic) {
            kneeL = 20.0f + 70.0f * std::max(0.0f, std::cos(ph - 0.3f)); kneeR = 20.0f + 70.0f * std::max(0.0f, -std::cos(ph - 0.3f));
            elbowL = elbowR = 34.0f; lean = 12.0f; twist = 8.0f * std::sin(ph);
        } else { kneeL = 25.0f + 20.0f * std::sin(ph); kneeR = 25.0f - 20.0f * std::sin(ph); }
        const bool umbrella = rainK > 0.35f && i % 4 != 0 && walking;
        if (umbrella) { armR = 38.0f; elbowR = 88.0f; }
        auto put = [&](int part, const Matrix& m, Color c) { rlPushMatrix(); rlMultMatrixf(MatrixToFloatV(m).v); gfx::DrawModel(arena.GetPersonModel(part), { 0, 0, 0 }, 1.0f, c); rlPopMatrix(); };
        const Matrix root = MatrixMultiply(MatrixMultiply(MatrixScale(size, size, size), MatrixTranslate(0.0f, bob, 0.0f)), base);
        const Matrix hip = MatrixMultiply(MatrixMultiply(MatrixScale(wide, 1.0f, wide), MatrixMultiply(MatrixRotateY(twist * DEG2RAD), MatrixTranslate(0.0f, 0.935f, 0.0f))), root);
        const Matrix chest = MatrixMultiply(MatrixMultiply(MatrixRotateX(lean * DEG2RAD), MatrixMultiply(MatrixRotateY(-twist * DEG2RAD), MatrixTranslate(0.0f, 0.985f, 0.0f))), root);
        const Matrix chestW = MatrixMultiply(MatrixScale(wide, 1.0f, wide), chest);
        const Color low = skirt ? skin : leg;
        put(kPersonPelvis, hip, skirt ? top : leg);
        for (float s : { 1.0f, -1.0f }) {
            const float a = s > 0.0f ? legL : legR, k = s > 0.0f ? kneeL : kneeR;
            const Matrix th = MatrixMultiply(MatrixMultiply(MatrixRotateX(-a * DEG2RAD), MatrixTranslate(s * 0.088f * wide, 0.900f, 0.0f)), root);
            const Matrix sh = MatrixMultiply(MatrixMultiply(MatrixRotateX(k * DEG2RAD), MatrixTranslate(0.0f, -0.43f, 0.0f)), th);
            const float thin = skirt ? 0.82f : 1.0f;
            put(kPersonThigh, MatrixMultiply(MatrixScale(thin * wide, 1.0f, thin * wide), th), low);
            put(kPersonShin, MatrixMultiply(MatrixScale(thin, 1.0f, thin), sh), low);
            put(kPersonShoe, sh, shoe);
        }
        put(kPersonTorso, chestW, top);
        if (coat)  put(kPersonCoat, hip, top);
        if (skirt) put(kPersonSkirt, hip, kLeg[(h >> 25) % 6u]);
        if (bag)   put(kPersonBag, chestW, kTop[(h >> 12) % 10u]);
        for (float s : { 1.0f, -1.0f }) {
            const float a = s > 0.0f ? armL : armR, k = s > 0.0f ? elbowL : elbowR;
            const Matrix up = MatrixMultiply(MatrixMultiply(MatrixMultiply(MatrixRotateX(-a * DEG2RAD), MatrixRotateZ(s * 5.0f * DEG2RAD)), MatrixTranslate(s * (0.172f * wide + 0.016f), 0.405f, -0.004f)), chest);
            const Matrix fo = MatrixMultiply(MatrixMultiply(MatrixRotateX(-k * DEG2RAD), MatrixTranslate(0.0f, -0.285f, 0.0f)), up);
            put(kPersonUpperArm, up, top); put(kPersonForearm, bare ? MatrixMultiply(MatrixScale(0.80f, 1.0f, 0.80f), fo) : fo, bare ? skin : top); put(kPersonHand, fo, skin);
            if (umbrella && s < 0.0f) put(kPersonUmbrella, MatrixMultiply(MatrixTranslate(-0.02f, 0.62f, 0.02f), MatrixMultiply(MatrixRotateX((a + k - 4.0f) * DEG2RAD), MatrixMultiply(MatrixTranslate(0.0f, -0.29f, 0.0f), fo))), kTop[(h >> 14) % 10u]);
        }
        const Matrix head = MatrixMultiply(MatrixMultiply(MatrixRotateX((walking && spd < 0.2f && (h & 32u) ? 18.0f : -0.6f * lean) * DEG2RAD), MatrixTranslate(0.0f, 0.497f, -0.004f)), chest);
        put(kPersonHead, head, skin);
        put(cap ? kPersonCap : (woman ? kPersonHairLong : kPersonHairShort), head, cap ? kTop[(h >> 16) % 10u] : hair);
    };
    // Pedestrians: big-headed puppets, waving their arms when they run away and tumbling when they fly
    auto drawPeople = [&]() {
        if (mirrorPass || !arena.IsGpuReady()) return;
        static const Color kCloth[8] = { Color{ 214, 84, 74, 255 }, Color{ 62, 118, 178, 255 }, Color{ 236, 206, 110, 255 }, Color{ 236, 236, 230, 255 },
                                         Color{ 74, 150, 116, 255 }, Color{ 50, 54, 66, 255 }, Color{ 206, 130, 170, 255 }, Color{ 110, 88, 150, 255 } };
        static const Color kSkin[3] = { Color{ 224, 176, 142, 255 }, Color{ 176, 122, 86, 255 }, Color{ 112, 76, 54, 255 } };
        const auto& peds = dm.GetPeds();
        for (size_t idx = 0; idx < peds.size(); ++idx) {
            const DmPedestrian& p = peds[idx];
            const int i = static_cast<int>(idx);
            if (p.state == PedState::Hidden || !visible(p.pos, 3.0f, p.state == PedState::Impaled ? 220.0f : 120.0f)) continue;
            const float phase = static_cast<float>(i) * 1.7f, spd = std::hypot(p.vel.x, p.vel.z);
            const bool  flying = p.state == PedState::Flying, panic = p.state == PedState::Panic || (p.state == PedState::Walk && spd > 3.5f);
            float legL = 0.0f, legR = 0.0f, armL = 0.0f, armR = 0.0f; // Degrees
            Matrix base;
            if (p.state == PedState::Impaled) {
                if (p.carId < 0 || p.carId >= static_cast<int>(dm.GetCars().size())) continue;
                const DmCar& c = dm.GetCars()[static_cast<size_t>(p.carId)];
                if (c.isPlayer && camMode == CameraMode::Cockpit && !attractMode && p.slot >= 4) continue; // Never in front of the eyes
                const float sway = std::sin(wTime * 7.0f + phase) * std::min(1.0f, 0.25f + c.forwardSpeed / 50.0f);
                const float x = -0.90f + 0.60f * static_cast<float>(p.slot % 4), y = 0.62f + 0.42f * static_cast<float>(p.slot / 4);
                base = MatrixMultiply(MatrixMultiply(MatrixTranslate(0.0f, -0.98f, 0.0f), MatrixMultiply(MatrixRotateX(-1.05f + 0.10f * sway), MatrixRotateZ(0.30f * sway + 0.15f * std::sin(phase)))),
                                      MatrixMultiply(MatrixTranslate(x, y, 2.72f - 0.22f * static_cast<float>(p.slot / 4)), c.BuildWorldMatrix()));
                legL = 62.0f + 22.0f * sway; legR = 50.0f - 24.0f * sway; armL = 150.0f + 30.0f * sway; armR = 140.0f - 34.0f * sway;
            } else {
                const float hop = panic ? 0.14f * std::fabs(std::sin(wTime * 11.0f + phase)) : 0.0f;
                base = MatrixMultiply(MatrixRotateY(p.yaw), MatrixTranslate(p.pos.x, p.pos.y + hop, p.pos.z));
                if (flying) {
                    base = MatrixMultiply(MatrixMultiply(MatrixTranslate(0.0f, -0.95f, 0.0f), MatrixRotateX(p.pitch)), MatrixMultiply(MatrixRotateY(p.yaw), MatrixTranslate(p.pos.x, p.pos.y + (p.resting ? 0.02f : 0.5f), p.pos.z)));
                    const float f = p.resting ? 0.0f : 1.0f;
                    legL = 45.0f * f * std::sin(wTime * 17.0f + phase); legR = -legL; armL = 150.0f + 40.0f * f * std::sin(wTime * 21.0f + phase); armR = 150.0f - 40.0f * f * std::sin(wTime * 19.0f + phase);
                } else if (panic) {
                    legL = 52.0f * std::sin(wTime * 13.0f + phase); legR = -legL;
                    armL = 165.0f + 24.0f * std::sin(wTime * 17.0f + phase); armR = 165.0f - 24.0f * std::sin(wTime * 17.0f + phase);
                } else {
                    legL = (spd > 0.2f ? 26.0f : 0.0f) * std::sin(wTime * 5.6f + phase); legR = -legL;
                    armL = -0.8f * legL; armR = 0.8f * legL;
                }
            }
            if (!gfx::BoxInView(MatrixMultiply(base, gfx::ViewProjection()), { -2.5f, -2.5f, -2.5f }, { 2.5f, 4.0f, 2.5f }, true)) continue; // Beside the view, or beside the shadow map
            if (adv && realPeople && Vector3DistanceSqr(p.pos, camera_.position) < 55.0f * 55.0f) { drawPerson(p, i, base, legL, legR, armL, armR, spd, panic, flying); continue; }
            const bool umbrella = rainK > 0.35f && i % 4 != 0 && p.state == PedState::Walk && !panic;
            if (umbrella) armR = -120.0f;
            rlPushMatrix();
            placeAt(base);
            auto part = [&](float x, float y, float z, float w, float h, float d, float swing, Color c) {
                rlPushMatrix();
                rlTranslatef(x, y, z);
                rlRotatef(swing, 1.0f, 0.0f, 0.0f);
                rlTranslatef(0.0f, swing != 0.0f ? -h * 0.5f : 0.0f, 0.0f);
                rlScalef(w, h * 1.25f, d / 1.1f);
                DrawSoftPart(c);
                rlPopMatrix();
            };
            rlCheckRenderBatchLimit(240 * 14);
            const Color top = kCloth[(i * 5) % 8], legs = kCloth[(i * 3 + 5) % 8], skin = kSkin[i % 3], hair = (i % 5 == 0) ? Color{ 206, 172, 96, 255 } : Color{ 48, 36, 30, 255 };
            part(-0.10f, 0.84f, 0.0f, 0.155f, 0.86f, 0.17f, -legL + 0.01f, legs);
            part(0.10f, 0.84f, 0.0f, 0.155f, 0.86f, 0.17f, -legR + 0.01f, legs);
            part(0.0f, 1.14f, 0.0f, 0.42f, 0.56f, 0.24f, 0.0f, top);
            part(0.0f, 0.86f, 0.0f, 0.36f, 0.22f, 0.23f, 0.0f, legs);
            part(-0.25f, 1.37f, 0.0f, 0.10f, 0.66f, 0.11f, -armL + 0.01f, skin);
            part(0.25f, 1.37f, 0.0f, 0.10f, 0.66f, 0.11f, umbrella ? armR : -armR + 0.01f, skin);
            part(0.0f, 1.42f, 0.0f, 0.13f, 0.16f, 0.13f, 0.0f, skin);
            part(0.0f, 1.60f, 0.02f, 0.23f, 0.29f, 0.25f, 0.0f, skin);
            part(0.0f, 1.67f, -0.015f, 0.25f, 0.20f, 0.27f, 0.0f, hair);
            if (umbrella) {
                const Color um = kCloth[(i * 7 + 2) % 8];
                part(0.12f, 2.20f, 0.05f, 1.15f, 0.06f, 1.15f, 0.0f, um);
                part(0.12f, 2.27f, 0.05f, 0.70f, 0.08f, 0.70f, 0.0f, um);
            }
            rlPopMatrix();
        }
    };

    auto drawCables = [&](bool lights) {
        if (arena.GetStreetCables().empty()) return;
        SetRenderFlagsUniform(realistic, 0.0f, lights ? (blackout ? 0.0f : 2.0f) : 0.0f, 0.0f);
        const auto& bl = arena.GetBuildings();
        for (const auto& c : arena.GetStreetCables()) {
            if (bl[static_cast<size_t>(c.a)].state != CityBuildingState::Intact || bl[static_cast<size_t>(c.b)].state != CityBuildingState::Intact || !visible(c.pos, 18.0f, 200.0f)) continue;
            rlPushMatrix();
            rlTranslatef(c.pos.x, c.pos.y, c.pos.z);
            rlRotatef(c.yaw * RAD2DEG, 0.0f, 1.0f, 0.0f);
            rlRotatef(c.pitch * RAD2DEG, 0.0f, 0.0f, 1.0f);
            rlRotatef(2.2f * std::sin(wTime * 0.9f + c.pos.x), 1.0f, 0.0f, 0.0f); // The wind
            rlScalef(c.stretch, 1.0f, 1.0f);
            gfx::DrawModel(arena.GetCableModel(c.size, lights), { 0, 0, 0 }, 1.0f, WHITE);
            rlPopMatrix();
        }
    };
    const float zeroN[4] = {};
    float realV[4] = { adv ? 1.0f : 0.0f, 0.0f, static_cast<float>(static_cast<int>(arena.GetCity())), 0.0f };
    float shadowV[4] = { 0.0f, real_.Ready() ? (settings.shadows == 0 ? 0.0f : (realistic && !mirrorPass && settings.shadows == 2 ? 2.0f : 1.0f)) : 0.0f, 0.45f * sky.day, lightOff };
    if (shaderLoaded_) {
        int view[4] = {};
        glGetIntegerv(GL_VIEWPORT, view);
        const float scr[4] = { 1.0f / static_cast<float>(std::max(1, view[2])), 1.0f / static_cast<float>(std::max(1, view[3])), 0.0f, 0.0f };
        gfx::SetLit(locScreen_, scr, SHADER_UNIFORM_VEC4);
        gfx::SetLit(locReal_, realV, SHADER_UNIFORM_VEC4);

        // The eight closest cars hide the lamps, the headlights and the explosions behind them
        struct Occ { float d2; Vector3 p, f, u, h; };
        std::vector<Occ> occ;
        for (const auto& c : dm.GetCars()) {
            const float d2 = Vector3DistanceSqr(c.pos, camera_.position);
            if (d2 > 110.0f * 110.0f || (!c.alive && c.wreckTimer > 5.0f)) continue;
            const Matrix m = c.BuildWorldMatrix();
            const Vector3 u = Vector3Normalize({ m.m4, m.m5, m.m6 });
            occ.push_back({ d2, Vector3Add(c.pos, Vector3Scale(u, 0.80f)), Vector3Normalize({ m.m8, m.m9, m.m10 }), u, { 0.95f, 0.52f, 2.15f } });
        }
        for (const auto& t : dm.GetTraffic()) {
            const float d2 = Vector3DistanceSqr(t.pos, camera_.position);
            if (!t.alive || t.isDrone || d2 > 90.0f * 90.0f) continue;
            occ.push_back({ d2, { t.pos.x, t.pos.y + 0.85f, t.pos.z }, { std::sin(t.yaw), 0.0f, std::cos(t.yaw) }, { 0, 1, 0 }, { 0.92f, t.isVan ? 0.80f : 0.55f, 2.1f } });
        }
        std::sort(occ.begin(), occ.end(), [](const Occ& a, const Occ& b) { return a.d2 < b.d2; });
        const int n = static_cast<int>(std::min<size_t>(8, occ.size()));
        float oc[32] = {}, of[32] = {}, ou[32] = {};
        for (int i = 0; i < n; ++i) {
            const Occ& o = occ[static_cast<size_t>(i)];
            const float c4[4] = { o.p.x, o.p.y, o.p.z, o.h.x }, f4[4] = { o.f.x, o.f.y, o.f.z, o.h.z }, u4[4] = { o.u.x, o.u.y, o.u.z, o.h.y };
            std::memcpy(oc + i * 4, c4, sizeof(c4)); std::memcpy(of + i * 4, f4, sizeof(f4)); std::memcpy(ou + i * 4, u4, sizeof(u4));
        }
        gfx::SetLit(locOccC_, oc, SHADER_UNIFORM_VEC4, 8);
        gfx::SetLit(locOccF_, of, SHADER_UNIFORM_VEC4, 8);
        gfx::SetLit(locOccU_, ou, SHADER_UNIFORM_VEC4, 8);
        gfx::SetLit(locOccN_, &n, SHADER_UNIFORM_INT);
    }

    // ---------------------------------------------------------------- Shadow maps of the sun or the moon
    if (real_.Ready() && shaderLoaded_ && !mirrorPass && arena.IsGpuReady() && settings.shadows > 0) {
        // The far map covers the whole district: one frame out of four is enough, unless the view or the city changes
        const int farKey = static_cast<int>(arena.GetSeed()) * 64 + static_cast<int>(arena.GetCity()) * 16 + static_cast<int>(moonLit);
        const bool drawFar = farShadowKey_ != farKey || --farShadowWait_ <= 0 || Vector3Distance(camera_.position, farShadowEye_) > kGfx.farShadowJump
                          || Vector3DotProduct(camFwd, farShadowFwd_) < 0.80f;
        if (drawFar) {
            farShadowKey_ = farKey; farShadowEye_ = camera_.position; farShadowFwd_ = camFwd;
            farShadowWait_ = kGfx.farShadowPeriod * (settings.shadows == 1 ? 2 : 1);
        }
        const float depthOnly[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
        real_.UnbindShadows();
        gfx::SetLit(locShadow_, depthOnly, SHADER_UNIFORM_VEC4);
        gfx::SetPass(gfx::Pass::Shadow);
        blackbox::Draw("ombres");
        // What stands still: the streets, the untouched buildings, the furniture in place
        auto still = [](const CityBuilding& b) { return b.state == CityBuildingState::Intact && b.hp >= b.maxHp && b.collapseTimer <= 0.0f; };
        auto drawBuildings = [&](int c, bool fixed) {
            for (const auto& b : arena.GetBuildings()) {
                if (b.state == CityBuildingState::Rubble || still(b) != fixed || !real_.InCascade(c, b.center, b.halfW + b.halfD + (c == 0 ? b.height * 0.6f : 0.0f))) continue;
                drawBuilding(b, arena.GetBuildingBodyModel(b.id, c == 1 || isFar(b, lodDist)), false, false);
            }
        };
        auto drawProps = [&](int c, bool fixed) {
            SetRenderFlagsUniform(false, 0.0f, 0.0f, 0.3f); // Leaves are cut out in the shadows too
            if (fixed) for (const auto& ep : arena.GetExplosiveProps())
                if (ep.state != ExplosivePropState::Exploded && real_.InCascade(c, ep.pos, 0.0f)) drawHazard(ep);
            for (const auto& lp : arena.GetLightProps()) {
                if (lp.knocked == fixed || (lp.knocked && lp.life <= 0.0f) || !real_.InCascade(c, lp.pos, c == 0 ? 0.0f : -140.0f)) continue;
                placeStreetProp(lp, c == 1 || isDistant(lp.pos));
            }
            SetRenderFlagsUniform(false, 0.0f, 0.0f, 0.0f);
        };
        auto drawFixed = [&](int c) {
            gfx::DrawCity(arena.GetGroundModel(), WHITE);
            drawBuildings(c, true);
            drawProps(c, true);
        };
        const Vector3 toLight{ lDir[0], lDir[1], lDir[2] };
        for (int c = 0; c < (drawFar ? 2 : 1); ++c) {
            Realism::Fixed fixed = Realism::Fixed::Direct;
            if (gfx::savings.keepShadows) fixed = real_.AskFixed(c, camera_, toLight, [&]() { // Who stands in this map?
                uint32_t h = 2166136261u ^ static_cast<uint32_t>(farKey);
                auto add = [&](uint32_t v) { h = (h ^ v) * 16777619u; };
                for (const auto& b : arena.GetBuildings()) if (still(b) && real_.InCascade(c, b.center, b.halfW + b.halfD + (c == 0 ? b.height * 0.6f : 0.0f))) add(static_cast<uint32_t>(b.id));
                for (const auto& ep : arena.GetExplosiveProps()) if (ep.state != ExplosivePropState::Exploded && real_.InCascade(c, ep.pos, 0.0f)) add(0x10000u + static_cast<uint32_t>(ep.id));
                const auto& lps = arena.GetLightProps();
                for (size_t i = 0; i < lps.size(); ++i) if (!lps[i].knocked && real_.InCascade(c, lps[i].pos, c == 0 ? 0.0f : -140.0f)) add(0x20000u + static_cast<uint32_t>(i));
                return h;
            });
            if (fixed == Realism::Fixed::ToDraw) {
                real_.BeginFixed(c, camera_);
                drawFixed(c);
                real_.EndShadow();
            }
            if (fixed == Realism::Fixed::Direct) { real_.BeginShadow(c, camera_, toLight); drawFixed(c); }
            else                                 real_.BeginShadowOver(c, camera_, toLight);
            drawBuildings(c, false);
            if (c == 0) drawCranes(220.0f);
            drawProps(c, false);
            for (const auto& car : dm.GetCars()) {
                if ((!car.alive && car.wreckTimer > 5.0f) || !real_.InCascade(c, car.pos, 0.0f)) continue;
                VehicleVisualDamage vd = car.BuildVisualDamage(wTime);
                vehicles.DrawCar(MakeDrawState(car, vd, false, c == 1));
            }
            for (const auto& w : dm.GetWrecks()) if (real_.InCascade(c, w.pos, 0.0f)) vehicles.DrawCar(drawWreck(w));
            if (c == 0) for (const auto& b : dm.GetBits()) if (b.size > 0.7f && real_.InCascade(c, b.pos, 0.0f)) drawBit(b);
            for (const auto& u : dm.GetTraffic()) {
                if (!u.alive || !real_.InCascade(c, u.pos, 0.0f)) continue;
                drawTraffic(u);
            }
            if (c == 0) drawPeople();
            real_.EndShadow();
        }
        gfx::SetPass(gfx::Pass::Main);
    }

    // Buildings of the view, the closest first: they hide the others before those are computed
    std::vector<int> order;
    auto nearFirst = [&](auto wanted) {
        order.clear();
        const auto& all = arena.GetBuildings();
        static std::vector<float> dist;
        dist.resize(all.size());
        for (size_t i = 0; i < all.size(); ++i) {
            if (!wanted(all[i])) continue;
            dist[i] = all[i].DistanceTo(camera_.position.x, camera_.position.z);
            order.push_back(static_cast<int>(i));
        }
        std::sort(order.begin(), order.end(), [&](int a, int b) { return dist[static_cast<size_t>(a)] < dist[static_cast<size_t>(b)]; });
    };
    // Asks the graphics card which buildings are hidden behind the ones just drawn. The answer serves a few frames later
    const int  cityKey     = static_cast<int>(arena.GetSeed()) * 4 + static_cast<int>(arena.GetCity());
    const bool cityChanged = !mirrorPass && cityKey != hiddenKey_;
    if (!mirrorPass) hiddenKey_ = cityKey;
    auto askHidden = [&](gfx::Occlusion& hidden, bool mirrored, bool neon) {
        const auto& all = arena.GetBuildings();
        static std::vector<uint8_t> asked;
        asked.assign(all.size(), 0);
        const float  pad = hidden.Margin();
        const Matrix vp  = gfx::ViewProjection();
        hidden.BeginTests();
        for (const int i : order) {
            const CityBuilding& b = all[static_cast<size_t>(i)];
            if (b.state != CityBuildingState::Intact || b.DistanceTo(camera_.position.x, camera_.position.z) < 25.0f + 2.0f * pad) continue;
            const gfx::CityMesh& m = arena.GetBuildingBodyModel(b.id, false);
            const gfx::CityMesh& n = arena.GetBuildingNeonModel(b.id, false);
            Vector3 lo = m.lo, hi = m.hi;
            if (neon && !n.Empty()) { lo = Vector3Min(lo, n.lo); hi = Vector3Max(hi, n.hi); }
            Matrix place = b.CollapseMatrix(0);
            if (mirrored) place = MatrixMultiply(place, MatrixMultiply(MatrixScale(1.0f, -1.0f, 1.0f), MatrixTranslate(0.0f, 2.0f * b.center.y, 0.0f)));
            hidden.Test(static_cast<size_t>(i), MatrixMultiply(place, vp), Vector3SubtractValue(lo, pad), Vector3AddValue(hi, pad));
            asked[static_cast<size_t>(i)] = 1;
        }
        hidden.EndTests();
        for (size_t i = 0; i < all.size(); ++i) if (!asked[i]) hidden.Skip(i);
    };

    // ---------------------------------------------------------------- Sky map and mirrored city
    bool planar = false;
    auto stage = [mirrorPass](const char* name) { if (!mirrorPass) blackbox::Draw(name); };
    stage("ciel");
    const bool steady = depthCopyOn_ && !mirrorPass && settings.steadyImage && settings.antialiasing != AntiAliasing::Off;
    if (adv) {
        if (!mirrorPass) {
            Realism::SkyState st;
            st.light = { lDir[0], lDir[1], lDir[2] };
            st.sun   = sunSeen;
            st.moon  = Vector3Normalize({ -0.45f, 0.50f, 0.55f });
            st.fog   = { fogCol[0], fogCol[1], fogCol[2] };
            const float sw4[4] = { wVec[0], 0.10f, wVec[2], lerp(sky.Mix(0.30f, 0.12f, 0.12f, 0.12f), 0.82f, rainK) };
            st.sunFade = std::clamp((1.0f - dnVec[2]) / 0.3f, 0.0f, 1.0f);
            const float ce4[4] = { 0.0f, kSky.moonPhase, kSky.starBrightness, kSky.milkyWayStrength };
            std::memcpy(st.weather, sw4, sizeof(sw4)); std::memcpy(st.dayNight, dnVec, sizeof(dnVec)); std::memcpy(st.celestial, ce4, sizeof(ce4));
            const Vector3 g = sky.Mix3(Vector3Lerp({ 0.52f, 0.49f, 0.44f }, { 0.24f, 0.25f, 0.27f }, rainK), { 0.26f, 0.19f, 0.19f }, { 0.11f, 0.11f, 0.17f }, { 0.02f, 0.025f, 0.04f });
            st.ground[0] = g.x; st.ground[1] = g.y; st.ground[2] = g.z;
            st.time = wTime;
            st.key  = static_cast<int>(arena.GetCity()) * 100000 + skyKey;
            real_.BakeSky(st);
        }
        real_.BindForLighting();
        planar = reflQuality > 0 && !mirrorPass && arena.IsGpuReady() && arena.RelativeY(camera_.position) > 0.4f && (!sunny || sky.wet > 0.02f || !arena.GetWaterModel().Empty());
        // Dry street: only the water mirrors the city. No need when none of it was seen for a while
        if (planar && sunny && sky.wet <= 0.02f && gfx::savings.seenWater && !cityChanged) planar = waterSeen_.Lately();
    }
    int target[4] = {};
    glGetIntegerv(GL_VIEWPORT, target);
    if (planar && real_.BeginReflection(target[2], target[3], reflQuality == 2 ? 2 : 3)) {
        const float mirrored[4] = { 1.0f, 0.0f, realV[2], 1.0f };
        const int noOcc = 0;
        int occN = 0;
        gfx::GetLit(locOccN_, &occN, sizeof(occN));
        gfx::SetLit(locShadow_, zeroN, SHADER_UNIFORM_VEC4);
        gfx::SetLit(locReal_, mirrored, SHADER_UNIFORM_VEC4);
        gfx::SetLit(locOccN_, &noOcc, SHADER_UNIFORM_INT);
        uniformCacheReady_ = false;
        SetCarDamageUniform(nullptr);
        gfx::SetPass(gfx::Pass::Mirror);
        blackbox::Draw("reflets");
        BeginMode3D(camera_);
        view.Set(gfx::ViewProjection()); inView = true;
        rlSetCullFace(RL_CULL_FACE_FRONT);
        nearFirst([&](const CityBuilding& b) { return b.state != CityBuildingState::Rubble && visible({ b.center.x, b.center.y - b.height * 0.5f, b.center.z }, b.height * 0.5f + b.halfW + b.halfD, std::min(kGfx.reflDist[reflQuality], cityDist)); });
        hiddenRefl_.Begin(arena.GetBuildings().size(), camera_.position, cityChanged);
        for (int pass = 0; pass < (blackout || sunny ? 1 : 2); ++pass) {
            SetRenderFlagsUniform(realistic, 0.0f, pass == 0 ? 8.0f : 2.0f, 0.0f);
            for (const int i : order) {
                const CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(i)];
                if (!hiddenRefl_.Visible(static_cast<size_t>(i))) continue;
                if (pass == 1 && (dark(b) || powerOf(b) <= 0.0f)) continue;
                drawBuilding(b, pass == 0 ? arena.GetBuildingBodyModel(b.id, isFar(b, kGfx.lodDistRefl)) : arena.GetBuildingNeonModel(b.id, isFar(b, kGfx.lodDistRefl)), true, false, pass == 0 ? WHITE : grey(powerOf(b)), pass == 1);
            }
        }
        askHidden(hiddenRefl_, true, !(blackout || sunny));
        drawSky(-1.0f);
        rlSetCullFace(RL_CULL_FACE_FRONT);
        SetRenderFlagsUniform(realistic, 0.0f, 0.0f, 0.3f);
        for (const auto& lp : arena.GetLightProps()) {
            if (lp.knocked || !visible({ lp.pos.x, lp.pos.y - 4.0f, lp.pos.z }, 10.0f, 170.0f)) continue;
            rlPushMatrix();
            rlTranslatef(lp.pos.x, lp.pos.y, lp.pos.z);
            rlScalef(1.0f, -1.0f, 1.0f);
            rlRotatef(lp.yaw * RAD2DEG, 0.0f, 1.0f, 0.0f);
            drawStreetProp(lp, isDistant(lp.pos));
            rlPopMatrix();
        }
        for (const auto& c : dm.GetCars()) {
            const float ry = arena.RelativeY({ c.pos.x, c.groundY, c.pos.z });
            if ((!c.alive && c.wreckTimer > 5.0f) || std::fabs(ry) > 0.6f || !visible(c.pos, 6.0f, 200.0f)) continue;
            VehicleVisualDamage vd = c.BuildVisualDamage(wTime);
            SetCarDamageUniform(&c);
            rlPushMatrix();
            rlTranslatef(0.0f, 2.0f * c.groundY, 0.0f);
            rlScalef(1.0f, -1.0f, 1.0f);
            DrawCarShaded(vehicles, MakeDrawState(c, vd, false, Vector3DistanceSqr(c.pos, camera_.position) > 70.0f * 70.0f), realistic);
            rlPopMatrix();
        }
        SetCarDamageUniform(nullptr);
        rlDrawRenderBatchActive();
        rlSetCullFace(RL_CULL_FACE_BACK);

        inView = false;
        // Lamps, headlights and explosions leave long streaks on the wet road
        const DmBillboards rb(camera_, view);
        rlDisableDepthMask();
        rlDisableBackfaceCulling();
        BeginBlendMode(BLEND_ADDITIVE);
        if (!blackout && !sunny) {
            for (const auto& lp : arena.GetLightProps()) {
                if (lp.knocked || lp.kind != CityLightPropKind::StreetLamp || !visible(lp.pos, 10.0f, 300.0f)) continue;
                rb.Beam({ lp.pos.x, lp.pos.y - 3.0f, lp.pos.z }, { lp.pos.x, lp.pos.y - 7.0f, lp.pos.z }, 0.7f, FadeA(lp.neonCol, 0.05f * lampPower(lp)), FadeA(lp.neonCol, 0.9f * lampPower(lp)));
                rb.Glow({ lp.pos.x, lp.pos.y - 6.4f, lp.pos.z }, 1.8f, FadeA(lp.neonCol, 0.95f * lampPower(lp)));
            }
        }
        for (const auto& c : dm.GetCars()) {
            if (!c.alive || sunny || !visible(c.pos, 6.0f, 240.0f)) continue;
            const Vector3 f = c.GetForward();
            rb.Glow({ c.pos.x + f.x * 2.3f, 2.0f * c.groundY - c.pos.y - 0.75f, c.pos.z + f.z * 2.3f }, 1.1f, FadeA(Color{ 220, 236, 255, 210 }, lampK));
            rb.Glow({ c.pos.x - f.x * 2.3f, 2.0f * c.groundY - c.pos.y - 0.75f, c.pos.z - f.z * 2.3f }, 1.1f, FadeA(Color{ 255, 34, 40, 230 }, lampK));
        }
        for (const auto& sw : dm.GetShockwaves()) {
            const float a = std::clamp(sw.life / std::max(0.01f, sw.maxLife), 0.0f, 1.0f);
            rb.Glow({ sw.pos.x, 2.0f * arena.TerrainY(sw.pos.x, sw.pos.z) - sw.pos.y - 1.5f, sw.pos.z }, sw.maxRadius * 0.8f, FadeA(sw.color, a * a));
        }
        EndBlendMode();
        rlDrawRenderBatchActive();
        rlEnableBackfaceCulling();
        rlEnableDepthMask();
        EndMode3D();
        real_.EndReflection();
        gfx::SetPass(gfx::Pass::Main);
        gfx::SetLit(locOccN_, &occN, SHADER_UNIFORM_INT);
    }
    if (shaderLoaded_) {
        real_.SetGlowMap(arena.GetGlowMap().id);
        real_.BindForLighting();
        const float glowP[4] = { kGlowHalf, arena.GetGlowHeights().x, arena.GetGlowHeights().y, (arena.IsGpuReady() ? 1.0f : 0.0f) * sky.Mix(0.0f, 0.55f, 1.0f, 1.0f) * (1.0f - sky.black) };
        gfx::SetLit(locGlowP_, glowP, SHADER_UNIFORM_VEC4);
        gfx::SetLitMatrix(locShVP_[0], real_.ShadowMatrix(0));
        gfx::SetLitMatrix(locShVP_[1], real_.ShadowMatrix(1));
        if (shadowV[1] > 1.5f && steady && gfx::savings.fewReads) { shadowStep_ = (shadowStep_ + 1) % 64; shadowV[1] = 3.0f + static_cast<float>(shadowStep_) / 128.0f; }
        gfx::SetLit(locShadow_, shadowV, SHADER_UNIFORM_VEC4);
        realV[1] = planar ? 1.0f : 0.0f;
        gfx::SetLit(locReal_, realV, SHADER_UNIFORM_VEC4);
        uniformCacheReady_ = false;
        SetCarDamageUniform(nullptr);
    }

    BeginMode3D(camera_);
    const Matrix fixedPrj = rlGetMatrixProjection();
    if (steady) {
        float jx = 0.0f, jy = 0.0f;
        real_.Jitter(jx, jy);
        Matrix pm = fixedPrj;
        pm.m8 += jx; pm.m9 += jy;
        rlSetMatrixProjection(pm);
    }

    view.Set(gfx::ViewProjection()); inView = true;
    bool skyDone = false;

    // ---------------------------------------------------------------- Opaque
    stage("ville");
    const DmBillboards bb(camera_, view);
    if (arena.IsGpuReady()) {
        // Mirrored city under the street, seen through the wet ground (useless from inside a tunnel)
        const bool mirror = reflQuality > 0 && shaderLoaded_ && !adv && !mirrorPass && !sunny && arena.RelativeY(camera_.position) > 0.4f;
        if (mirror) {
            inView = false;
            drawSky(1.0f); // The see-through street needs it first
            skyDone = true;
            rlSetCullFace(RL_CULL_FACE_FRONT);
            for (int pass = 0; pass < (blackout ? 1 : 2); ++pass) {
                SetRenderFlagsUniform(realistic, 0.0f, pass == 0 ? 8.0f : 2.0f, 0.0f);
                for (const auto& b : arena.GetBuildings()) {
                    if (b.state == CityBuildingState::Rubble || (pass == 1 && dark(b))) continue;
                    if (!visible(b.center, b.height + b.halfW + b.halfD, reflQuality == 2 ? 420.0f : kGfx.reflDist[1])) continue;
                    if (pass == 1 && powerOf(b) <= 0.0f) continue;
                    drawBuilding(b, pass == 0 ? arena.GetBuildingBodyModel(b.id, isFar(b, kGfx.lodDistRefl)) : arena.GetBuildingNeonModel(b.id, isFar(b, kGfx.lodDistRefl)), true, false, pass == 0 ? WHITE : grey(powerOf(b)), pass == 1);
                }
            }
            rlSetCullFace(RL_CULL_FACE_BACK);

            // Reflected lamps: vertical streaks, as on real wet asphalt
            rlDisableDepthMask();
            rlDisableBackfaceCulling();
            BeginBlendMode(BLEND_ADDITIVE);
            if (!blackout) {
                for (const auto& lp : arena.GetLightProps()) {
                    if (lp.knocked || lp.kind != CityLightPropKind::StreetLamp || !visible(lp.pos, 10.0f, 260.0f)) continue;
                    bb.Beam({ lp.pos.x, lp.pos.y - 2.0f, lp.pos.z }, { lp.pos.x, lp.pos.y - 7.0f, lp.pos.z }, 1.1f, FadeA(lp.neonCol, 0.10f * lampPower(lp)), FadeA(lp.neonCol, 0.95f * lampPower(lp)));
                    bb.Glow({ lp.pos.x, lp.pos.y - 6.6f, lp.pos.z }, 2.4f, FadeA(lp.neonCol, 0.9f * lampPower(lp)));
                }
            }
            for (const auto& c : dm.GetCars()) {
                const float ry = arena.RelativeY(c.pos);
                if (!c.alive || ry > 1.5f || ry < -0.5f || !visible(c.pos, 6.0f, 240.0f)) continue;
                const Vector3 f = c.GetForward();
                bb.Glow({ c.pos.x + f.x * 2.3f, c.pos.y - 0.8f, c.pos.z + f.z * 2.3f }, 1.5f, Color{ 220, 236, 255, 210 });
                bb.Glow({ c.pos.x - f.x * 2.3f, c.pos.y - 0.8f, c.pos.z - f.z * 2.3f }, 1.5f, Color{ 255, 34, 40, 230 });
            }
            EndBlendMode();
            rlDrawRenderBatchActive();
            rlEnableBackfaceCulling();
            rlEnableDepthMask();
            glClear(GL_DEPTH_BUFFER_BIT); // The mirrored world must never hide the real one
            inView = true;
        }

        auto drawStreets = [&]() {
        if (shaderLoaded_) {
            float gw[4] = { groundWet, wVec[1], wVec[2], wVec[3] };
            float ge[4] = { wTime, 1.0f, 0.0f, 1.0f };
            gfx::SetLit(locWeather_,      gw, SHADER_UNIFORM_VEC4);
            gfx::SetLit(locWeatherExtra_, ge, SHADER_UNIFORM_VEC4);
        }
        SetRenderFlagsUniform(realistic, 0.0f, 7.0f, (mirror || (planar && (!sunny || sky.wet > 0.02f))) ? lerp(sky.Mix(0.0f, 0.55f, 0.78f, 0.78f), 0.95f, sky.wet) : 0.0f);
        if (mirror) {
            rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ONE, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD, RL_FUNC_ADD);
            BeginBlendMode(BLEND_CUSTOM_SEPARATE);
        }
        if (gfx::savings.streetOnce && adv && !mirrorPass && !mirror) { // The expensive street shader only runs on what stays visible
            rlDrawRenderBatchActive();
            gfx::SetPass(gfx::Pass::Shadow);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            gfx::DrawCity(arena.GetGroundModel(), WHITE);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            gfx::SetPass(gfx::Pass::Main);
        }
        gfx::DrawCity(arena.GetGroundModel(), WHITE);
        if (mirror) EndBlendMode();
        if (shaderLoaded_) {
            float ge[4] = { wTime, 0.0f, 0.0f, 1.0f };
            gfx::SetLit(locWeather_,      wVec, SHADER_UNIFORM_VEC4);
            gfx::SetLit(locWeatherExtra_, ge,   SHADER_UNIFORM_VEC4);
        }
        if (!arena.GetWaterModel().Empty()) {
            SetRenderFlagsUniform(realistic, 0.0f, 3.0f, 0.0f);
            const bool ask = !mirrorPass && waterSeen_.Begin();
            gfx::DrawCity(arena.GetWaterModel(), WHITE);
            if (ask) waterSeen_.End();
        }
        };
        // Walls first, the closest ones ahead of the others, then the street, then the sky: each pixel is computed about once
        if (mirror) drawStreets();
        gfx::Occlusion& hidden = mirrorPass ? hiddenMirror_ : hidden_;
        nearFirst([&](const CityBuilding& b) { return visible({ b.center.x, b.center.y + b.height * 0.5f, b.center.z }, b.height * 0.5f + b.halfW + b.halfD, cityDist); });
        hidden.Begin(arena.GetBuildings().size(), camera_.position, cityChanged);
        SetRenderFlagsUniform(realistic, 0.0f, 8.0f, 0.0f);
        for (const int bi : order) {
            const CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(bi)];
            if (!hidden.Visible(static_cast<size_t>(bi))) continue;
            if (b.state == CityBuildingState::Rubble) {
                SetRenderFlagsUniform(realistic, 0.0f, 0.0f, 0.0f); // Broken concrete, not windows
                rlPushMatrix();
                rlTranslatef(b.center.x, b.center.y, b.center.z);
                rlRotatef(b.yaw * RAD2DEG, 0.0f, 1.0f, 0.0f);
                gfx::DrawModel(arena.GetRuinHeap(bi), { 0, 0, 0 }, 1.0f, WHITE);
                rlPopMatrix();
                // Slabs, columns and stairs standing in the heap, then what is left in the street along the fall
                uint32_t h = b.seed | 1u;
                auto r01 = [&]() { h ^= h << 13; h ^= h >> 17; h ^= h << 5; return static_cast<float>(h & 0xFFFFu) / 65535.0f; };
                const int heap = settings.cityDetail >= 2 ? 38 : 12, street = settings.cityDetail >= 2 ? 26 : 10;
                for (int k = 0; k < heap + street && visible(b.center, 60.0f, 260.0f); ++k) {
                    const bool in = k < heap;
                    float x, z, y, sz;
                    bool  wet = false;
                    if (in) {
                        const float u = (r01() * 1.7f - 0.85f), v = (r01() * 1.7f - 0.85f), d = std::max(std::fabs(u), std::fabs(v));
                        const Vector3 p = b.PointToWorld(u * b.halfW, 0.0f, v * b.halfD);
                        x = p.x; z = p.z; sz = 0.8f + 1.5f * r01() * r01(); y = arena.TerrainY(x, z) + kDM.rubbleHeight * 0.85f * (1.0f - std::pow(d / 1.12f, 1.5f));
                    } else {
                        const float al = std::max(b.halfW, b.halfD) + r01() * b.FallLength(), si = (r01() * 2.0f - 1.0f) * std::min(b.halfW, b.halfD);
                        x = b.center.x + b.fallDir.x * al - b.fallDir.y * si; z = b.center.z + b.fallDir.y * al + b.fallDir.x * si;
                        sz = 0.22f + 0.38f * r01(); y = arena.TerrainY(x, z);
                        const CityArena::Ground on = arena.GroundKindAt(x, z);
                        if (on == CityArena::Ground::Trench) y = arena.GroundHeightAt({ x, y + kDM.tunnelY, z }); // Rolled down to the bottom of the access ramp
                        wet = on == CityArena::Ground::Water;
                        y += 0.10f * sz;
                    }
                    const float turn = r01() * 360.0f, lean = in ? (r01() * 2.0f - 1.0f) * 55.0f : (r01() * 2.0f - 1.0f) * 14.0f;
                    const int   kind = static_cast<int>(r01() * 4.99f);
                    if (wet) continue; // Sunk
                    rlPushMatrix();
                    rlTranslatef(x, y, z);
                    rlRotatef(turn, 0.0f, 1.0f, 0.0f);
                    rlRotatef(lean, 1.0f, 0.0f, 0.35f);
                    rlScalef(sz, sz, sz);
                    gfx::DrawModel(arena.GetRuinModel(kind), { 0, 0, 0 }, 1.0f, WHITE);
                    rlPopMatrix();
                }
                SetRenderFlagsUniform(realistic, 0.0f, 8.0f, 0.0f);
            } else {
                drawBuilding(b, arena.GetBuildingBodyModel(b.id, isFar(b, lodDist)), false, true);
                if (b.collapseTimer > 0.40f && b.state != CityBuildingState::Intact) {
                    SetRenderFlagsUniform(realistic, 0.0f, 0.0f, 0.0f);
                    const int n = b.CollapseSections();
                    for (int i = 1; i < n; ++i) for (int s = i - 1; s <= i; ++s) {
                        rlPushMatrix();
                        placeAt(b.CollapseMatrix(s));
                        rlTranslatef(0.0f, b.height * static_cast<float>(i) / static_cast<float>(n) + (s < i ? -0.2f : 0.2f), 0.0f);
                        if (s >= i) rlRotatef(180.0f, 1.0f, 0.0f, 0.0f);
                        rlScalef(b.halfW * 0.99f, 1.0f, b.halfD * 0.99f);
                        gfx::DrawModel(arena.GetFloorModel(), { 0, 0, 0 }, 1.0f, WHITE);
                        rlPopMatrix();
                    }
                    SetRenderFlagsUniform(realistic, 0.0f, 8.0f, 0.0f);
                }
            }
        }
        rlDrawRenderBatchActive();
        if (!mirror) drawStreets();
        askHidden(hidden, false, !blackout);
        if (!skyDone) { drawSky(1.0f); skyDone = true; }
        SetRenderFlagsUniform(realistic, 0.35f, 0.0f, 0.0f);
        drawCranes(420.0f);
        SetRenderFlagsUniform(realistic, 0.0f, 0.0f, 0.3f); // Street furniture: leaves let the light through
        for (const auto& ep : arena.GetExplosiveProps()) {
            if (ep.state == ExplosivePropState::Exploded || !visible(ep.pos, 6.0f, 500.0f)) continue;
            SetRenderFlagsUniform(realistic, 0.30f, 0.0f, kWornMetal);
            drawHazard(ep);
        }
        drawCables(false); drawCables(true);
        SetRenderFlagsUniform(realistic, 0.0f, 0.0f, 0.3f);
        for (const auto& lp : arena.GetLightProps()) {
            if ((lp.knocked && lp.life <= 0.0f) || !visible(lp.pos, 8.0f, propDist)) continue;
            placeStreetProp(lp, isDistant(lp.pos));
        }

        // Neon meshes are pre-lit: emissive material, switched off by the Blackout
        if (!blackout) {
            SetRenderFlagsUniform(realistic, 0.0f, 2.0f, 0.0f);
            if (!arena.GetGroundNeonModel().Empty()) gfx::DrawCity(arena.GetGroundNeonModel(), grey(1.0f - sky.black), true);
            for (const int bi : order) {
                const CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(bi)];
                const float power = powerOf(b);
                if (dark(b) || power <= 0.0f || !hidden.Visible(static_cast<size_t>(bi))) continue;
                drawBuilding(b, arena.GetBuildingNeonModel(b.id, isFar(b, lodDist)), false, false, grey(power * (adv ? sky.Mix(0.45f, 0.9f, 1.0f, 1.0f) : 1.0f)), true); // Tubes look off in full daylight
            }
            SetRenderFlagsUniform(realistic, 0.0f, 0.0f, 0.0f);
        }
    }

    if (!skyDone) drawSky(1.0f);

    // Flying cars: endless lanes above the avenues, positions derived from the match clock only
    struct SkyCar { Vector3 pos; float yaw; };
    std::vector<SkyCar> skyCars;
    if (arena.IsGpuReady() && !mirrorPass && arena.GetCity() == DmCity::Neon) {
        const float span = 2.0f * kDM.arenaHalfExtent + 160.0f;
        for (int i = 0; i < 132; ++i) {
            const int   lane = i % 16, ave = lane % 8;
            const float dirS = ((i / 16) & 1) ? 1.0f : -1.0f;
            const float spd  = 24.0f + static_cast<float>((i * 7) % 11);
            const float run  = std::fmod(static_cast<float>(i) * 97.31f + (wTime + 40.0f) * (22.0f + static_cast<float>(ave)), span) - span * 0.5f;
            const float alt  = 33.0f + 11.0f * static_cast<float>((i / 16) % 4) + 0.6f * std::sin(wTime * 0.9f + spd * static_cast<float>(i));
            const float lat  = CityArena::AvenueCenterCoord(ave) + dirS * 4.5f;
            const bool  onX  = lane >= 8;
            SkyCar s{ onX ? arena.ToWorld(run * dirS, lat, alt + 5.0f) : arena.ToWorld(lat, run * dirS, alt), 0.0f };
            if (!visible(s.pos, 5.0f, 430.0f)) continue;
            const Vector3 ahead = onX ? arena.ToWorld((run + 2.0f) * dirS, lat, alt) : arena.ToWorld(lat, (run + 2.0f) * dirS, alt);
            s.yaw = std::atan2(ahead.x - s.pos.x, ahead.z - s.pos.z); // Follows the bends of the avenue below
            skyCars.push_back(s);
            gfx::DrawModelEx(arena.GetSkyCarModel(), s.pos, { 0, 1, 0 }, s.yaw * RAD2DEG, { 1.25f, 1.25f, 1.25f }, WHITE);
        }
    }

    const float civilGloss = 0.30f; // Less shine than the cars of the match
    SetRenderFlagsUniform(realistic, civilGloss, 0.0f, 0.0f);
    for (const auto& u : dm.GetTraffic()) {
        if (!u.alive || !visible(u.pos, 6.0f, 500.0f)) continue;
        if (u.convoy) SetRenderFlagsUniform(realistic, 0.16f, 0.0f, u.convoy == 2 ? kWornMetal : 0.0f);
        drawTraffic(u);
        if (u.convoy) SetRenderFlagsUniform(realistic, civilGloss, 0.0f, 0.0f);
    }
    stage("voitures");
    // From far to near: the outline of a car goes over everything behind it, the other cars included
    std::vector<const DmCar*> carsBack;
    for (const auto& c : dm.GetCars()) carsBack.push_back(&c);
    std::sort(carsBack.begin(), carsBack.end(), [&](const DmCar* a, const DmCar* b) { return Vector3DistanceSqr(a->pos, camera_.position) > Vector3DistanceSqr(b->pos, camera_.position); });
    const bool outlined = !attractMode && !dm.IsMatchOver() && !(mirrorPass && settings.lightMode);
    for (const DmCar* car : carsBack) {
        const DmCar& c = *car;
        if (!c.alive && c.wreckTimer > 5.0f) continue;
        if (!visible(c.pos, 6.0f, 700.0f) || (mirrorPass && c.isPlayer)) continue;
        const bool isSelfCockpit = (c.isPlayer && camMode == CameraMode::Cockpit && !attractMode && c.alive);
        SetCarDamageUniform(&c);
        VehicleVisualDamage vd = c.BuildVisualDamage(wTime);
        const CarDrawState st = MakeDrawState(c, vd, isSelfCockpit, Vector3DistanceSqr(c.pos, camera_.position) > 130.0f * 130.0f);
        if (outlined && c.alive && !c.isPlayer && c.ghostTimer <= 0.0f) DrawRivalOutline(c, st, vehicles);
        DrawCarShaded(vehicles, st, realistic);
    }
    for (const auto& w : dm.GetWrecks()) if (visible(w.pos, 6.0f, 320.0f)) DrawCarShaded(vehicles, drawWreck(w), realistic);
    for (const auto& b : dm.GetBits()) {
        if (!visible(b.pos, 3.0f, b.size < 0.8f ? 90.0f : 240.0f)) continue;
        if (b.kind >= kBitRuin)                                              SetRenderFlagsUniform(realistic, 0.0f, 0.0f, 0.0f);
        else if (b.kind == kBitFrontWheel || b.kind == kBitRearWheel)        SetRenderFlagsUniform(realistic, 0.0f, 5.0f, 0.0f);
        else if (b.kind == kBitTurret)                                       SetRenderFlagsUniform(realistic, 0.0f, 6.0f, 0.0f);
        else if (b.kind == kBitDuck || b.kind == kBitPopcorn)                SetRenderFlagsUniform(realistic, 0.30f, 0.0f, 0.0f);
        else                                                                 SetRenderFlagsUniform(realistic, 0.35f, 0.0f, kWornMetal);
        drawBit(b);
    }
    SetCarDamageUniform(nullptr);
    if (settings.inkOutlines) DrawInkPass(dm, vehicles, camMode, attractMode);
    for (const auto& dp : dm.GetDetachedParts()) {
        Matrix dmM = MatrixMultiply(MatrixMultiply(MatrixMultiply(MatrixRotateX(dp.pitch), MatrixRotateZ(dp.roll)),
                                                   MatrixRotateY(dp.yaw)),
                                    MatrixTranslate(dp.pos.x, dp.pos.y, dp.pos.z));
        vehicles.DrawDetachedPart(dp.archetype, dp.look, dp.kind, dmM);
    }

    stage("projectiles, bornes et gravats");
    // Rounds in flight, mines and supply crates
    SetRenderFlagsUniform(realistic, 0.0f, 6.0f, 0.0f);
    const WeaponModelSet& wm3 = vehicles.Weapons();
    auto placed = [&](const Model& m, Vector3 p, float yawDeg, float pitchDeg, float rollDeg, float scale) {
        rlPushMatrix();
        rlTranslatef(p.x, p.y, p.z);
        rlRotatef(yawDeg, 0.0f, 1.0f, 0.0f);
        rlRotatef(pitchDeg, 1.0f, 0.0f, 0.0f);
        rlRotatef(rollDeg, 0.0f, 0.0f, 1.0f);
        gfx::DrawModel(m, { 0, 0, 0 }, scale, WHITE);
        rlPopMatrix();
    };
    for (const auto& pr : dm.GetProjectiles()) {
        if (!visible(pr.pos, 3.0f, 420.0f)) continue;
        const Vector3 d = pr.DrawDir();
        const Model& m = pr.kind == DmWeaponKind::HomingMissiles ? wm3.missile : (pr.kind == DmWeaponKind::SuperOrbital ? wm3.microRocket : wm3.rocket);
        placed(m, pr.DrawPos(), std::atan2(d.x, d.z) * RAD2DEG, -std::asin(std::clamp(d.y, -1.0f, 1.0f)) * RAD2DEG, wTime * 420.0f, 1.2f + 2.0f * std::min(1.0f, pr.age / 0.22f));
    }
    for (const auto& m : dm.GetMines()) {
        if (!visible(m.pos, 3.0f, 260.0f)) continue;
        const Vector3 mp = m.DrawPos();
        const float roll = std::clamp(1.0f - m.age / 0.45f, 0.0f, 1.0f); // Tumbles out of the dispenser
        placed(wm3.mine, { mp.x, mp.y - 0.10f, mp.z }, static_cast<float>(m.id * 47), roll * 360.0f, 0.0f, 0.75f + 0.75f * (1.0f - roll));
    }
    // The weapon itself turns above its pad: known from the other end of the street
    auto showWeapon = [&](DmWeaponKind w, Vector3 p, float yawDeg, float k) {
        const float a = yawDeg * DEG2RAD;
        const Vector3 side{ std::cos(a) * 0.30f * k, 0.0f, -std::sin(a) * 0.30f * k };
        switch (w) {
            case DmWeaponKind::HomingMissiles: placed(wm3.missile, p, yawDeg, -18.0f, 0.0f, 2.1f * k); break;
            case DmWeaponKind::Mines:          placed(wm3.mine, { p.x, p.y - 0.15f, p.z }, yawDeg, 24.0f, 0.0f, 2.3f * k); break;
            case DmWeaponKind::Emp:            placed(wm3.empCoil, { p.x, p.y - 0.75f * k, p.z }, yawDeg, 0.0f, 0.0f, 2.7f * k); break;
            case DmWeaponKind::Switch:         placed(wm3.switchCore, { p.x, p.y - 0.85f * k, p.z }, yawDeg, 0.0f, 0.0f, 2.5f * k); break;
            case DmWeaponKind::HotPotato:      placed(wm3.hotPotato, { p.x, p.y - 0.70f * k, p.z }, yawDeg, 0.0f, 0.0f, 2.6f * k); break;
            case DmWeaponKind::BlackHole:      placed(wm3.vortexCore, { p.x, p.y - 0.85f * k, p.z }, yawDeg, 0.0f, 0.0f, 2.5f * k); break;
            case DmWeaponKind::Ghost:          placed(wm3.ghostCore, { p.x, p.y - 0.85f * k, p.z }, yawDeg, 0.0f, 0.0f, 2.5f * k); break;
            case DmWeaponKind::OrbitalStrike:  placed(wm3.strikeDish, { p.x, p.y - 0.70f * k, p.z }, yawDeg, 0.0f, 0.0f, 2.8f * k); break;
            case DmWeaponKind::NitroRam:       placed(wm3.nitroRig, { p.x, p.y - 0.3f * k, p.z }, yawDeg, -14.0f, 0.0f, 2.3f * k); break;
            case DmWeaponKind::SuperOrbital:   placed(wm3.orbitalPod[1], p, yawDeg, -55.0f, 0.0f, 3.0f * k); break;
            default:
                placed(wm3.rocket, Vector3Add(p, side), yawDeg, -18.0f, 0.0f, 2.1f * k);
                placed(wm3.rocket, Vector3Subtract(p, side), yawDeg, -18.0f, 0.0f, 2.1f * k);
                break;
        }
    };
    for (const auto& pd : arena.GetPads()) {
        if (pd.cooldown > 0.0f || !visible(pd.pos, 3.0f, 220.0f)) continue;
        const Vector3 p{ pd.pos.x, pd.pos.y + 1.45f + 0.16f * std::sin(wTime * 2.2f + pd.pos.x), pd.pos.z };
        if (pd.kind == CityPadKind::Weapon) showWeapon(pd.weapon, p, wTime * 55.0f, 1.0f);
        else                                placed(wm3.repairKit, p, wTime * 55.0f, 0.0f, 9.0f, 1.25f);
    }
    for (const auto& orb : dm.GetWreckOrbs()) { // Weapon left by a wreck
        if (orb.weapon == DmWeaponKind::None || !visible(orb.pos, 3.0f, 220.0f)) continue;
        showWeapon(orb.weapon, { orb.pos.x, orb.pos.y + 1.05f + 0.16f * std::sin(wTime * 2.6f + orb.pos.x), orb.pos.z }, wTime * 90.0f, 0.85f);
    }
    if (dm.IsOrbitalDropActive()) {
        const Vector3 op = dm.GetOrbitalDropPos();
        if (dm.GetOrbitalWeapon() == DmWeaponKind::OrbitalStrike) placed(wm3.strikeDish, { op.x, op.y + 0.5f, op.z }, wTime * 70.0f, 0.0f, 0.0f, 4.4f);
        else placed(wm3.orbitalPod[1], { op.x, op.y + 1.8f, op.z }, wTime * 70.0f, -55.0f, 0.0f, 4.0f);
    }
    for (const auto& c : dm.GetCars()) if (c.potatoTimer > 0.0f && c.alive && visible(c.pos, 6.0f, 420.0f) && !(c.isPlayer && camMode == CameraMode::Cockpit)) { // The bomb on the roof
        const float  pulse = 1.0f + 0.12f * std::max(0.0f, std::sin(c.potatoTimer * (c.potatoTimer < 3.0f ? 25.1f : 12.6f)));
        const Vector3 at = Vector3Transform({ 0.0f, vehicles.GetCar(c.archetype, c.look).mountTop.y + 0.25f, -0.4f }, c.BuildWorldMatrix());
        placed(wm3.hotPotato, at, c.yaw * RAD2DEG, 0.0f, 0.0f, 2.4f * pulse);
    }
    SetRenderFlagsUniform(realistic, 0.0f, 0.0f, 0.0f);
    for (const auto& m : dm.GetMines()) { // Solid lamp on its mast: the light alone fades away on sunny ground
        if (!visible(m.pos, 5.0f, kDM.mineSeenAt)) continue;
        const float dist = Vector3Distance(camera_.position, m.pos), high = kDM.mineLightHeight * std::min(1.0f, m.age / 0.5f);
        const Vector3 top{ m.pos.x, m.pos.y + high, m.pos.z };
        const Color c = m.armTimer > 0.0f ? Color{ 255, 176, 20, 255 } : Color{ 255, 16, 26, 255 };
        DrawCylinderEx({ m.pos.x, m.pos.y + 0.15f, m.pos.z }, top, 0.05f + 0.0012f * dist, 0.05f + 0.0012f * dist, 6, c);
        DrawSphereEx(top, (0.26f + 0.0036f * dist) * (0.88f + 0.12f * std::sin(wTime * 5.0f + static_cast<float>(m.id) * 1.3f)), 8, 10, c);
    }
    for (const auto& v : dm.GetVortices()) { // Heart of the black hole
        const float in = std::clamp((kDM.vortexSec - v.left) / 0.35f, 0.0f, 1.0f), last = std::clamp(1.0f - v.left / 0.5f, 0.0f, 1.0f);
        DrawSphereEx({ v.pos.x, v.pos.y + 3.2f, v.pos.z }, 2.4f * in * (1.0f - 0.55f * last), 14, 20, Color{ 3, 1, 8, 255 });
    }

    for (const auto& db : dm.GetDebris()) {
        if (!view.Sphere(db.pos, db.size * 2.0f + 2.0f)) continue;
        rlPushMatrix();
        rlTranslatef(db.pos.x, db.pos.y, db.pos.z);
        rlRotatef(db.rot.x * RAD2DEG, 1.0f, 0.0f, 0.0f);
        rlRotatef(db.rot.y * RAD2DEG, 0.0f, 1.0f, 0.0f);
        rlCheckRenderBatchLimit(4 * 35);
        DrawRubble(db.size * 1.5f * std::clamp(db.life * 2.0f, 0.0f, 1.0f), db.color, static_cast<size_t>(&db - dm.GetDebris().data()));
        rlPopMatrix();
    }
    rlDrawRenderBatchActive();
    if (adv) { gLitBlocks = true; gfx::FlushBase(); BeginShaderMode(lightingShader_); }
    drawPeople();
    if (adv) { gfx::FlushBase(); EndShaderMode(); gLitBlocks = false; }

    // Brass cases thrown out by the cannon
    for (const auto& pt : dm.GetParticles()) {
        if (pt.kind != ParticleKind::Casing || !visible(pt.pos, 1.0f, 60.0f)) continue;
        rlPushMatrix();
        rlTranslatef(pt.pos.x, pt.pos.y, pt.pos.z);
        rlRotatef(pt.life * 1400.0f + pt.size * 9000.0f, 0.4f, 1.0f, 0.3f);
        rlScalef(0.42f, 0.42f, 1.5f);
        DrawShadedBlock(pt.size, pt.color);
        rlPopMatrix();
    }

    // ----------------------------------------------------------- Transparent
    inView = false; // Halos and beams reach further than their source
    rlDrawRenderBatchActive();
    if (depthCopyOn_ && !mirrorPass) {
        blackbox::Draw("occlusion et image stable");
        real_.CopyDepth(sceneRTWidth_, sceneRTHeight_);
        real_.Gather(camera_, gather_);
        real_.ApplyOcclusion();
        // Before the rain, the shots and the smoke: they move too fast to be blended with the previous frames
        if (steady) {
            real_.Steady(sceneRT_.texture.id, sceneRT_.id, camera_, player.BuildWorldMatrix(), GetFrameTime());
            rlSetMatrixProjection(fixedPrj);
        } else real_.ForgetSteady();
    }
    if (fxShaderLoaded_) {
        const bool soft = depthCopyOn_ && !mirrorPass;
        const float softV[4] = { soft ? 1.0f : 0.0f, static_cast<float>(rlGetCullDistanceNear()), static_cast<float>(rlGetCullDistanceFar()), 0.0f };
        const float scr[4] = { 1.0f / static_cast<float>(std::max(1, sceneRTWidth_)), 1.0f / static_cast<float>(std::max(1, sceneRTHeight_)), 0.0f, 0.0f };
        const Vector3 L{ lDir[0], lDir[1], lDir[2] };
        const float light[4] = { Vector3DotProduct(L, bb.right), Vector3DotProduct(L, bb.up), -Vector3DotProduct(L, camFwd), adv ? sky.Mix(1.0f, 0.75f, 0.22f, 0.22f) : 0.0f };
        SetShaderValue(fxShader_, locFxSoft_,     softV, SHADER_UNIFORM_VEC4);
        SetShaderValue(fxShader_, locFxScreen_,   scr,   SHADER_UNIFORM_VEC4);
        SetShaderValue(fxShader_, locFxLight_,    light, SHADER_UNIFORM_VEC4);
        SetShaderValue(fxShader_, locFxLightCol_, &gather_.sunColor, SHADER_UNIFORM_VEC3);
    }
    rlDisableDepthMask();
    rlDisableBackfaceCulling();

    stage("ecrans, zones et fumee");
    // Animated advertising screens (dead during a Blackout)
    if (fxShaderLoaded_ && !blackout && arena.IsGpuReady()) {
        const float modeScreen = 3.0f;
        SetShaderValue(fxShader_, locFxTime_, &wTime,      SHADER_UNIFORM_FLOAT);
        SetShaderValue(fxShader_, locFxMode_, &modeScreen, SHADER_UNIFORM_FLOAT);
        BeginShaderMode(fxShader_);
        for (const auto& s : arena.GetScreens()) {
            const CityBuilding& b = arena.GetBuildings()[static_cast<size_t>(s.buildingIdx)];
            const float power = powerOf(b);
            if (dark(b) || power <= 0.0f) continue;
            const Matrix tilt = MatrixRotateY(b.yaw);
            const Vector3 o = b.center;
            const Vector3 c = Vector3Add(o, Vector3Transform(s.center, tilt));
            if (!visible(c, s.halfW + s.halfH, 520.0f)) continue;
            const Vector3 ax = Vector3Scale(Vector3Transform(s.right, tilt), s.halfW);
            const Vector3 ay = Vector3Scale(Vector3Transform({ 0, 1, 0 }, tilt), s.halfH);
            rlCheckRenderBatchLimit(4);
            rlBegin(RL_QUADS);
            rlColor4ub(s.tint.r, s.tint.g, s.tint.b, static_cast<unsigned char>(255.0f * power));
            const float u[4] = { 0.0f, 0.998f, 0.998f, 0.0f }, v[4] = { 0.0f, 0.0f, 0.998f, 0.998f };
            const float sx[4] = { -1, 1, 1, -1 }, sy[4] = { -1, -1, 1, 1 };
            for (int k = 0; k < 4; ++k) {
                const Vector3 q = Vector3Add(c, Vector3Add(Vector3Scale(ax, sx[k]), Vector3Scale(ay, sy[k])));
                rlTexCoord2f(s.seed + u[k], v[k]);
                rlVertex3f(q.x, q.y, q.z);
            }
            rlEnd();
        }
        EndShaderMode();
        rlDrawRenderBatchActive();
    }

    // Where a shaking building is about to land
    if (fxShaderLoaded_) {
        for (const auto& b : arena.GetBuildings()) {
            const float k = b.FallWarning();
            if (k <= 0.0f || !visible(b.center, 60.0f + b.height, 420.0f)) continue;
            float len = 0.0f, half = 0.0f;
            b.FallRect(len, half);
            const float zone[4] = { len, half, k, 0.0f }, mode = 6.0f;
            SetShaderValue(fxShader_, locFxZone_, zone, SHADER_UNIFORM_VEC4);
            SetShaderValue(fxShader_, locFxTime_, &wTime, SHADER_UNIFORM_FLOAT);
            SetShaderValue(fxShader_, locFxMode_, &mode,  SHADER_UNIFORM_FLOAT);
            BeginShaderMode(fxShader_);
            const int nu = std::max(4, static_cast<int>(len / 3.0f)), nv = std::max(4, static_cast<int>(half * 2.0f / 3.0f));
            auto at = [&](int i, int j) {
                const float al = len * static_cast<float>(i) / static_cast<float>(nu), si = half * (2.0f * static_cast<float>(j) / static_cast<float>(nv) - 1.0f);
                const float x = b.center.x + b.fallDir.x * al - b.fallDir.y * si, z = b.center.z + b.fallDir.y * al + b.fallDir.x * si;
                rlTexCoord2f(al, si);
                rlVertex3f(x, arena.TerrainY(x, z) + 0.24f, z);
            };
            for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
                rlCheckRenderBatchLimit(4);
                rlBegin(RL_QUADS);
                rlColor4ub(255, 255, 255, 255);
                at(i, j); at(i + 1, j); at(i + 1, j + 1); at(i, j + 1);
                rlEnd();
            }
            EndShaderMode();
            rlDrawRenderBatchActive();
            // Low curtain of light around it, seen from the driver's seat
            BeginBlendMode(BLEND_ADDITIVE);
            const float  hgt = 1.4f + 1.6f * k, pw = (0.35f + 0.4f * k) * (0.8f + 0.2f * std::sin(wTime * (6.0f + 9.0f * k)));
            const Vector2 cn[5] = { { 0, -half }, { len, -half }, { len, half }, { 0, half }, { 0, -half } };
            for (int e = 0; e < 3; ++e) for (int q = 0; q < 10; ++q) {
                Vector3 g[2];
                for (int m = 0; m < 2; ++m) {
                    const Vector2 l = Vector2Lerp(cn[e], cn[e + 1], static_cast<float>(q + m) / 10.0f);
                    g[m].x = b.center.x + b.fallDir.x * l.x - b.fallDir.y * l.y; g[m].z = b.center.z + b.fallDir.y * l.x + b.fallDir.x * l.y;
                    g[m].y = arena.TerrainY(g[m].x, g[m].z) + 0.15f;
                }
                rlCheckRenderBatchLimit(4);
                rlBegin(RL_QUADS);
                rlColor4ub(255, 60, 20, static_cast<unsigned char>(255.0f * std::min(1.0f, pw)));
                rlVertex3f(g[0].x, g[0].y, g[0].z); rlVertex3f(g[1].x, g[1].y, g[1].z);
                rlColor4ub(255, 40, 10, 0);
                rlVertex3f(g[1].x, g[1].y + hgt, g[1].z); rlVertex3f(g[0].x, g[0].y + hgt, g[0].z);
                rlEnd();
            }
            rlDrawRenderBatchActive();
            EndBlendMode();
        }
    }

    // Orbital strike: same hatching and same curtain of light, all around the circle
    auto redCircle = [&](Vector3 at, float R, float k) {
        const bool  deck = at.y > arena.TerrainY(at.x, at.z) + 3.0f; // On the ring road
        const float zone[4] = { R, 0.0f, k, 1.0f }, mode = 6.0f;
        auto floorAt = [&](float x, float z) { return deck ? at.y : arena.TerrainY(x, z); };
        SetShaderValue(fxShader_, locFxZone_, zone, SHADER_UNIFORM_VEC4);
        SetShaderValue(fxShader_, locFxTime_, &wTime, SHADER_UNIFORM_FLOAT);
        SetShaderValue(fxShader_, locFxMode_, &mode,  SHADER_UNIFORM_FLOAT);
        BeginShaderMode(fxShader_);
        auto put = [&](int i, int j) {
            const float x = R * (static_cast<float>(i) / 6.0f - 1.0f), y = R * (static_cast<float>(j) / 6.0f - 1.0f);
            rlTexCoord2f(x, y);
            rlVertex3f(at.x + x, floorAt(at.x + x, at.z + y) + 0.25f, at.z + y);
        };
        for (int i = 0; i < 12; ++i) for (int j = 0; j < 12; ++j) {
            rlCheckRenderBatchLimit(4);
            rlBegin(RL_QUADS);
            rlColor4ub(255, 255, 255, 255);
            put(i, j); put(i, j + 1); put(i + 1, j + 1); put(i + 1, j);
            rlEnd();
        }
        EndShaderMode();
        rlDrawRenderBatchActive();
        BeginBlendMode(BLEND_ADDITIVE);
        const float hgt = 3.2f + 2.4f * k, pw = (0.40f + 0.4f * k) * (0.8f + 0.2f * std::sin(wTime * (6.0f + 9.0f * k)));
        for (int q = 0; q < 40; ++q) {
            Vector3 g[2];
            for (int m = 0; m < 2; ++m) {
                const float a = 2.0f * PI * static_cast<float>(q + m) / 40.0f;
                g[m] = { at.x + std::cos(a) * R, 0.0f, at.z + std::sin(a) * R };
                g[m].y = floorAt(g[m].x, g[m].z) + 0.15f;
            }
            rlCheckRenderBatchLimit(4);
            rlBegin(RL_QUADS);
            rlColor4ub(255, 60, 20, static_cast<unsigned char>(255.0f * std::min(1.0f, pw)));
            rlVertex3f(g[0].x, g[0].y, g[0].z); rlVertex3f(g[1].x, g[1].y, g[1].z);
            rlColor4ub(255, 40, 10, 0);
            rlVertex3f(g[1].x, g[1].y + hgt, g[1].z); rlVertex3f(g[0].x, g[0].y + hgt, g[0].z);
            rlEnd();
        }
        rlDrawRenderBatchActive();
        EndBlendMode();
    };
    if (fxShaderLoaded_) {
        for (const auto& z : dm.GetStrike()) {
            if (!z.done && visible(z.pos, kDM.strikeRadius + 40.0f, 700.0f)) redCircle(z.pos, kDM.strikeRadius, std::clamp(1.0f - (z.at - dm.GetStrikeTime()) / std::max(0.1f, z.at), 0.0f, 1.0f));
        }
        for (const auto& pr : dm.GetProjectiles()) { // Mortar: it follows its car, then stays where the shell falls
            if (pr.active && pr.picked && pr.shell >= 0 && visible(pr.goal, 30.0f, 500.0f)) redCircle(pr.goal, kDM.mortarKillRadius, std::clamp((pr.clock - kDM.mortarRiseSec) / (kDM.mortarFollowSec + kDM.mortarFrozenSec), 0.0f, 1.0f));
        }
    }

    // Without shadow maps: simple dark disc under the cars
    if (!real_.Ready() || settings.shadows == 0) for (const auto& c : dm.GetCars()) {
        if (!visible(c.pos, 6.0f, 220.0f) || (!c.alive && c.wreckTimer > 5.0f)) continue;
        float h = std::max(0.0f, c.pos.y - c.groundY);
        float a = std::clamp(1.0f - h / 6.0f, 0.0f, 1.0f);
        if (a > 0.05f) DrawGroundBlob({ c.pos.x, c.groundY + 0.06f, c.pos.z }, c.GetForward(), 3.4f, 1.9f, FadeA(Color{ 0, 0, 0, 190 }, a), c.surfaceUp);
    }
    rlDrawRenderBatchActive();
    if (fxShaderLoaded_) {
        // Billowing smoke puffs (procedural noise), each one with its own stable seed
        const float modeSmoke = 2.0f;
        SetShaderValue(fxShader_, locFxTime_, &wTime,     SHADER_UNIFORM_FLOAT);
        SetShaderValue(fxShader_, locFxMode_, &modeSmoke, SHADER_UNIFORM_FLOAT);
        BeginShaderMode(fxShader_);
    }
    for (const auto& d : dm.GetScorches()) {
        // Burnt ground left by the explosions (same noise as the smoke, laid flat)
        if (!visible(d.pos, d.radius, 200.0f)) continue;
        const float a = std::clamp(d.life / 4.0f, 0.0f, 1.0f);
        if (!fxShaderLoaded_) { DrawGroundBlob(d.pos, { 0, 0, 1 }, d.radius, d.radius, FadeA(Color{ 0, 0, 0, 200 }, a)); continue; }
        const Vector3 up = arena.TerrainNormal(d.pos.x, d.pos.z);
        rlCheckRenderBatchLimit(4);
        rlBegin(RL_QUADS);
        rlColor4ub(8, 7, 7, static_cast<unsigned char>(240.0f * a));
        const float sx[4] = { -1, 1, 1, -1 }, sz[4] = { -1, -1, 1, 1 };
        for (int k = 0; k < 4; ++k) {
            rlTexCoord2f(d.seed + (sx[k] > 0 ? 0.99f : 0.01f), d.seed + (sz[k] > 0 ? 0.99f : 0.01f));
            rlVertex3f(d.pos.x + sx[k] * d.radius, d.pos.y - (up.x * sx[k] + up.z * sz[k]) * d.radius / up.y, d.pos.z + sz[k] * d.radius);
        }
        rlEnd();
    }
    // Fires close to the smoke colour it from inside; the brightest ones only
    struct Ember { Vector3 p; float r, k; };
    std::vector<Ember> embers;
    if (settings.cityDetail >= 1 && !mirrorPass) {
        int step = 0;
        for (const auto& pt : dm.GetParticles()) {
            if (pt.kind != ParticleKind::Fire || pt.size < 0.4f || !visible(pt.pos, 8.0f, 200.0f) || (step++ % 3) != 0) continue;
            embers.push_back({ pt.pos, 3.0f + 4.0f * pt.size, std::clamp(pt.life / std::max(0.01f, pt.maxLife), 0.0f, 1.0f) * std::min(1.0f, pt.size) });
            if (embers.size() >= 32) break;
        }
    }
    for (const auto& pt : dm.GetParticles()) {
        if (pt.kind != ParticleKind::Smoke || !visible(pt.pos, 6.0f, 380.0f)) continue;
        const float a = std::clamp(pt.life / std::max(0.01f, pt.maxLife), 0.0f, 1.0f);
        const float rad = pt.size * (1.0f + pt.grow * (1.0f - a));
        Color pc = FadeA(pt.color, std::min(1.0f, a * 1.6f) * std::min(1.0f, (1.0f - a) * 9.0f + 0.25f));
        if (!fxShaderLoaded_) { bb.Glow(pt.pos, rad, pc); continue; }
        if (!embers.empty()) {
            float hot = 0.0f;
            for (const auto& e : embers) { const float d2 = Vector3DistanceSqr(e.p, pt.pos), r = e.r + rad; if (d2 < r * r) hot += e.k * (1.0f - d2 / (r * r)); }
            hot = std::min(1.0f, hot * 0.45f);
            auto up = [&](unsigned char v, float add) { return static_cast<unsigned char>(std::min(255.0f, static_cast<float>(v) + add * hot)); };
            pc.r = up(pc.r, 190.0f); pc.g = up(pc.g, 84.0f); pc.b = up(pc.b, 22.0f);
        }
        const float sd = std::floor(std::fmod(pt.maxLife * 971.0f + pt.size * 313.0f, 29.0f));
        bb.Puff(pt.pos, rad * 1.5f, sd + (1.0f - a) * 0.7f, sd, pc);
    }
    // Steam rising from the manholes, lit by the neon signs
    if (fxShaderLoaded_) {
        for (int i = 0; i < (mirrorPass || arena.GetCity() == DmCity::Miami ? 0 : 64); ++i) {
            const int ax = i % 8, az = i / 8;
            if (((ax * 3 + az * 5) % 3) == 0) continue;
            const float mu = CityArena::AvenueCenterCoord(ax) + 6.5f, mv = CityArena::AvenueCenterCoord(az) + ((ax & 1) ? 21.0f : -21.0f);
            const Vector3 v0 = arena.ToWorld(mu, mv);
            if (!visible(v0, 6.0f, 130.0f) || arena.SurfaceAt(mu, mv) != CityArena::Surface::Asphalt || std::fabs(arena.GroundHeightAt({ v0.x, v0.y + 1.0f, v0.z }) - v0.y) > 0.3f) continue;
            for (int k = 0; k < 5; ++k) {
                const float age = std::fmod(wTime * 0.22f + static_cast<float>(k) * 0.2f + static_cast<float>(i) * 0.37f, 1.0f);
                const Vector3 pp{ v0.x + std::sin(age * 3.0f + static_cast<float>(i)) * age * 1.2f, v0.y + 0.4f + age * 6.0f, v0.z + age * 1.1f };
                const float rad = 0.6f + 2.3f * age, alpha = std::min(1.0f, age * 7.0f) * (1.0f - age) * 74.0f;
                const Vector3 bx = Vector3Scale(bb.right, rad), by = Vector3Scale(bb.up, rad);
                const float sd = static_cast<float>((i * 5 + k) % 23);
                rlCheckRenderBatchLimit(4);
                rlBegin(RL_QUADS);
                rlColor4ub(150, 164, 192, static_cast<unsigned char>(alpha));
                const float cu[4] = { 0.01f, 0.99f, 0.99f, 0.01f }, cv[4] = { 0.01f, 0.01f, 0.99f, 0.99f };
                for (int q = 0; q < 4; ++q) {
                    const float qx = (q == 1 || q == 2) ? 1.0f : -1.0f, qy = (q >= 2) ? 1.0f : -1.0f;
                    rlTexCoord2f(sd + cu[q], sd + cv[q]);
                    rlVertex3f(pp.x + bx.x * qx + by.x * qy, pp.y + bx.y * qx + by.y * qy, pp.z + bx.z * qx + by.z * qy);
                }
                rlEnd();
            }
        }
        EndShaderMode();
    }
    rlDrawRenderBatchActive();

    BeginBlendMode(BLEND_ADDITIVE);
    const float pulse = 0.5f + 0.5f * std::sin(wTime * 8.0f);
    for (const auto& s : skyCars) {
        const Vector3 f{ std::sin(s.yaw), 0.0f, std::cos(s.yaw) };
        bb.Glow(Vector3Add(s.pos, Vector3Scale(f, 3.6f)), 1.3f, Color{ 236, 244, 255, 220 });
        bb.Glow(Vector3Subtract(s.pos, Vector3Scale(f, 3.2f)), 1.2f, Color{ 255, 44, 48, 230 });
        bb.Beam(Vector3Subtract(s.pos, Vector3Scale(f, 3.2f)), Vector3Subtract(s.pos, Vector3Scale(f, 11.0f)), 0.8f, Color{ 255, 60, 60, 120 }, Color{ 255, 60, 60, 0 });
        bb.Glow({ s.pos.x, s.pos.y - 0.7f, s.pos.z }, 1.7f, Color{ 60, 190, 255, 120 });
    }
    stage("halos et enseignes");
    // Holographic passers-by strolling along the pavements: they scatter when a car comes close
    if (!blackout && !mirrorPass && arena.IsGpuReady() && arena.GetCity() == DmCity::Neon) {
        for (int i = 0; i < 220; ++i) {
            const int   ave  = i % 8, axis = (i / 8) & 1;
            const float side = ((i / 16) & 1) ? 1.0f : -1.0f, way = ((i / 32) & 1) ? 1.0f : -1.0f;
            const float spd  = 1.1f + 0.12f * static_cast<float>(i % 7), span = 940.0f;
            const float run  = way * (std::fmod(static_cast<float>(i) * 73.7f + wTime * spd, span) - span * 0.5f);
            const float lat  = CityArena::AvenueCenterCoord(ave) + side * (14.9f + 0.4f * static_cast<float>(i % 3));
            const Vector3 at = axis ? arena.ToWorld(run, lat, 0.16f) : arena.ToWorld(lat, run, 0.16f);
            if (!visible(at, 2.0f, 110.0f)) continue;
            const float cross = std::fabs(std::remainder(run, kDM.blockSize)); // 60 = middle of an avenue
            if (cross > 46.0f || arena.SurfaceAt(axis ? run : lat, axis ? lat : run) != CityArena::Surface::Paving) continue;
            float near = 1e9f;
            for (const auto& c : dm.GetCars()) if (c.alive) near = std::min(near, Vector3DistanceSqr(c.pos, at));
            const float fade = std::clamp((std::sqrt(near) - 5.0f) / 7.0f, 0.0f, 1.0f) * std::clamp((110.0f - Vector3Distance(camera_.position, at)) / 30.0f, 0.0f, 1.0f);
            const float burst = 1.0f - std::clamp((std::sqrt(near) - 5.0f) / 7.0f, 0.0f, 1.0f);
            if (fade < 0.03f) continue;
            const Color hc = FadeA((i % 3 == 0) ? Color{ 255, 110, 200, 235 } : ((i % 3 == 1) ? Color{ 90, 226, 255, 235 } : Color{ 160, 150, 255, 235 }), fade);
            const Vector3 nx = axis ? arena.ToWorld(run + way, lat, 0.16f) : arena.ToWorld(lat, run + way, 0.16f);
            const Vector3 fw = Vector3Normalize({ nx.x - at.x, 0.0f, nx.z - at.z }), rt{ fw.z, 0, -fw.x };
            const float sw = std::sin(wTime * spd * 4.4f + static_cast<float>(i)) * 0.30f, up = burst * 1.4f;
            auto pt3 = [&](float r, float y, float f) { return Vector3{ at.x + rt.x * r * (1.0f + burst) + fw.x * f, at.y + y + up, at.z + rt.z * r * (1.0f + burst) + fw.z * f }; };
            bb.Beam(pt3(0.10f, 0.86f, 0.0f), pt3(0.11f, 0.02f, sw),  0.15f, hc, hc);
            bb.Beam(pt3(-0.10f, 0.86f, 0.0f), pt3(-0.11f, 0.02f, -sw), 0.15f, hc, hc);
            bb.Beam(pt3(0.0f, 0.84f, 0.0f), pt3(0.0f, 1.46f, 0.04f), 0.40f, hc, hc);
            bb.Beam(pt3(0.24f, 1.42f, 0.0f), pt3(0.27f, 0.84f, -sw), 0.10f, hc, hc);
            bb.Beam(pt3(-0.24f, 1.42f, 0.0f), pt3(-0.27f, 0.84f, sw), 0.10f, hc, hc);
            bb.Glow(pt3(0.0f, 1.68f, 0.04f), 0.24f, hc);
            bb.Glow(pt3(0.0f, 1.68f, 0.04f), 0.15f, hc);
        }
    }
    for (const auto& ep : arena.GetExplosiveProps()) {
        if (ep.state == ExplosivePropState::Exploded || !visible(ep.pos, 6.0f, 320.0f)) continue;
        Color wc = (ep.state == ExplosivePropState::Fused) ? Color{ 255, 255, 120, 255 }
                                                           : Color{ 255, static_cast<unsigned char>(70 + 90 * pulse), 20, 210 };
        const float ly = ep.kind == ExplosivePropKind::FuelTanker ? 2.62f : (ep.kind == ExplosivePropKind::GasPump ? 2.52f : 2.56f);
        bb.Glow({ ep.pos.x, ep.pos.y + ly, ep.pos.z }, (ep.state == ExplosivePropState::Fused ? 1.1f : 0.35f) + 0.45f * pulse, wc);
    }
    if (!blackout && !sunny) {
        for (const auto& lp : arena.GetLightProps()) {
            if (lp.knocked || lp.kind == CityLightPropKind::RoadSign || !visible(lp.pos, 8.0f, 320.0f)) continue;
            const bool lamp = (lp.kind == CityLightPropKind::StreetLamp);
            const float pw  = lampPower(lp);
            if (pw <= 0.01f) continue;
            if (lp.kind == CityLightPropKind::Vending || lp.kind == CityLightPropKind::Stall) {
                // Warm stalls and cold vending machines light their own patch of pavement
                if (!visible(lp.pos, 6.0f, 150.0f)) continue;
                bb.Glow({ lp.pos.x, lp.pos.y + 1.5f, lp.pos.z }, 2.6f, FadeA(lp.neonCol, 0.34f * pw));
                DrawGroundBlob({ lp.pos.x, lp.pos.y + 0.10f, lp.pos.z }, { 0, 0, 1 }, 4.2f, 4.2f, FadeA(lp.neonCol, 0.34f * pw), arena.TerrainNormal(lp.pos.x, lp.pos.z));
                continue;
            }
            if (!lamp && lp.kind != CityLightPropKind::NeonBollard) continue;
            bb.Glow({ lp.pos.x, lp.pos.y + (lamp ? 6.2f : 1.0f), lp.pos.z }, lamp ? 2.0f : 0.8f, FadeA(lp.neonCol, (lamp ? 0.62f : 0.40f) * pw));
            if (lamp && visible(lp.pos, 8.0f, 170.0f)) {
                if (!depthCopyOn_ || mirrorPass) DrawLampCone({ lp.pos.x, lp.pos.y + 6.2f, lp.pos.z }, 6.0f, 3.6f, 12, FadeA(lp.neonCol, 0.13f * pw)); // Otherwise: real volumetric light
                if (!adv) DrawGroundBlob({ lp.pos.x, lp.pos.y + 0.10f, lp.pos.z }, { 0, 0, 1 }, 5.5f, 5.5f, FadeA(lp.neonCol, 0.20f * pw), arena.TerrainNormal(lp.pos.x, lp.pos.z));
            }
        }
    }
    for (const auto& pd : arena.GetPads()) {
        if (!visible({ pd.pos.x, pd.pos.y + 6.0f, pd.pos.z }, 14.0f, 480.0f)) continue;
        const bool ready = (pd.cooldown <= 0.0f);
        Color c = (pd.kind == CityPadKind::Weapon) ? Color{ 255, 92, 28, 255 } : Color{ 38, 238, 128, 255 };
        DrawGroundBlob({ pd.pos.x, pd.pos.y + 0.12f, pd.pos.z }, { 0, 0, 1 }, 3.6f, 3.6f, FadeA(c, ready ? 0.85f : 0.18f), arena.TerrainNormal(pd.pos.x, pd.pos.z));
        if (!ready) continue;
        if (pd.kind == CityPadKind::Weapon) c = DmWeaponTint(pd.weapon); // Orange on the ground, the colour of its weapon in the air
        // Underground pads: the beam stops at the tunnel ceiling
        const float beamH = (pd.level < 0) ? kDM.tunnelClearance - 1.0f : 12.0f;
        DrawLightWall({ pd.pos.x, pd.pos.y + 0.1f, pd.pos.z }, 2.2f, beamH, 14, FadeA(c, 0.16f + 0.26f * lampK), FadeA(c, 0.0f));
        bb.Glow({ pd.pos.x, pd.pos.y + 1.6f + 0.25f * std::sin(wTime * 3.0f), pd.pos.z }, pd.kind == CityPadKind::Weapon ? 1.9f : 1.5f, FadeA(c, pd.kind == CityPadKind::Weapon ? 0.38f : 0.85f));
    }
    for (const auto& orb : dm.GetWreckOrbs()) {
        if (orb.weapon != DmWeaponKind::None) {
            const Color wc = DmWeaponTint(orb.weapon);
            const float k = std::min(1.0f, orb.life * 0.5f);
            DrawLightWall({ orb.pos.x, orb.pos.y - 0.8f, orb.pos.z }, 1.3f, 7.0f, 12, FadeA(wc, 0.40f * k), FadeA(wc, 0.0f));
            bb.Glow({ orb.pos.x, orb.pos.y + 1.05f, orb.pos.z }, 1.7f, FadeA(wc, 0.40f * k));
            continue;
        }
        Vector3 op{ orb.pos.x, orb.pos.y + std::sin(wTime * 4.5f) * 0.35f, orb.pos.z };
        bb.Glow(op, 1.9f, Color{ 42, 255, 198, 190 });
        bb.Glow(op, 0.8f, Color{ 220, 255, 246, 255 });
    }
    if (dm.IsOrbitalDropActive()) {
        Vector3 op = dm.GetOrbitalDropPos();
        DrawLightWall(op, 3.4f, kDM.orbitalBeamHeight, 18, Color{ 255, 214, 52, 130 }, Color{ 255, 214, 52, 0 });
        DrawLightWall(op, 1.4f, kDM.orbitalBeamHeight, 12, Color{ 255, 240, 170, 150 }, Color{ 255, 240, 170, 10 });
        bb.Glow({ op.x, op.y + 1.5f, op.z }, 4.2f, Color{ 255, 200, 40, 170 });
    }

    for (const auto& c : dm.GetCars()) {
        if (!c.alive || !visible(c.pos, 6.0f, 420.0f)) continue;
        const bool isSelfCockpit = (c.isPlayer && camMode == CameraMode::Cockpit && !attractMode);
        Matrix wm = c.BuildWorldMatrix();
        const VehicleModelSet& vm = vehicles.GetCar(c.archetype, c.look);
        if (!isSelfCockpit) {
            // Head and tail lamps, readable even during a Blackout
            const float hl = (c.empTimer > 0.0f ? 0.25f : 1.0f) * glowK;
            const Vector3 f = c.GetForward(), toCam = Vector3Normalize(Vector3Subtract(camera_.position, c.pos));
            const float facing = Vector3DotProduct(f, toCam);
            for (int k = 0; k < 2; ++k) {
                if (!(k == 0 ? c.visHlLBroken : c.visHlRBroken) && facing > -0.15f)
                    bb.Glow(Vector3Transform(vm.headlights[static_cast<size_t>(k)].localPos, wm), 0.38f + 0.38f * std::max(0.0f, facing), FadeA(Color{ 230, 242, 255, 200 }, hl));
                if (facing < 0.25f)
                    bb.Glow(Vector3Transform(vm.taillights[static_cast<size_t>(k)].localPos, wm), 0.46f, FadeA(Color{ 255, 34, 40, 200 }, hl));
            }
            const float shimmer = 0.75f + 0.25f * std::sin(wTime * 18.0f);
            if (c.ghostTimer > 0.0f)    bb.Glow({ c.pos.x, c.pos.y + 1.0f, c.pos.z }, 2.8f, FadeA(Color{ 150, 226, 214, 46 }, shimmer));
            if (c.invulnTimer > 0.0f)   bb.Glow({ c.pos.x, c.pos.y + 1.0f, c.pos.z }, 3.4f, FadeA(Color{ 38, 220, 255, 90 }, shimmer));
            if (c.nitroRamTimer > 0.0f) {
                // Bow wave of plasma pushed by the ram
                for (int k = 0; k < 5; ++k) {
                    const float t = std::fmod(wTime * 3.2f + 0.2f * static_cast<float>(k), 1.0f), rr = 1.0f + 1.5f * t;
                    Vector3 prev{};
                    for (int j = 0; j <= 10; ++j) {
                        const float a = PI * static_cast<float>(j) / 10.0f;
                        const Vector3 q = Vector3Transform({ std::cos(a) * rr, 0.25f + std::sin(a) * rr * 0.85f, 3.1f - 3.6f * t }, wm);
                        if (j > 0) bb.Beam(prev, q, 0.16f, FadeA(Color{ 70, 180, 255, 210 }, 1.0f - t), FadeA(Color{ 70, 180, 255, 210 }, 1.0f - t));
                        prev = q;
                    }
                }
            }
            if (c.gatlingHeat > 45.0f) {
                // Barrels turning red hot
                const Vector3 mz = GatlingMuzzle(c, vehicles, false), pv = Vector3Transform(Vector3Add(vm.turretPivot, { 0.0f, kGatlingAxisY, 0.0f }), wm);
                const float heat = std::clamp((c.gatlingHeat - 45.0f) / 55.0f, 0.0f, 1.0f);
                bb.Beam(Vector3Lerp(pv, mz, 0.45f), mz, 0.20f, FadeA(Color{ 255, 60, 10, 0 }, heat), FadeA(Color{ 255, 96, 26, 220 }, heat));
            }
        }
        if (c.nitroRamTimer > 0.0f) {
            // Twin jets with shock diamonds
            for (float sx : { 1.0f, -1.0f }) {
                const Vector3 tail = Vector3Transform({ sx * vm.exhaustPos.x, vm.exhaustPos.y + 0.06f, vm.exhaustPos.z }, wm);
                const float len = 4.2f + 0.7f * std::sin(wTime * 71.0f + sx);
                const Vector3 back = Vector3Scale(c.GetForward(), -1.0f);
                bb.Beam(tail, Vector3Add(tail, Vector3Scale(back, len)), 0.62f, Color{ 70, 150, 255, 230 }, Color{ 40, 70, 255, 0 });
                bb.Beam(tail, Vector3Add(tail, Vector3Scale(back, len * 0.55f)), 0.26f, Color{ 240, 250, 255, 255 }, Color{ 150, 220, 255, 0 });
                for (int k = 1; k <= 4; ++k) bb.Glow(Vector3Add(tail, Vector3Scale(back, 0.62f * static_cast<float>(k))), 0.30f - 0.045f * static_cast<float>(k), Color{ 215, 242, 255, 230 });
            }
        }
        if (c.mountWeapon == DmWeaponKind::Emp && c.mountDeploy > 0.9f) {
            // Coil: a few lazy arcs, a storm while it loads up
            const Vector3 top = Vector3Transform({ vm.mountRear.x, vm.mountRear.y + 0.72f, vm.mountRear.z }, wm);
            const bool load = c.empCharge > 0.0f;
            const uint32_t tick = static_cast<uint32_t>(wTime * (load ? 34.0f : 13.0f));
            for (uint32_t k = 0; k < (load ? 9u : 2u); ++k) {
                const uint32_t h = (tick * 73856093u) ^ (k * 19349663u) ^ (static_cast<uint32_t>(c.id) * 83492791u);
                const float an = static_cast<float>(h % 628u) * 0.01f, len = load ? 2.2f : 0.7f;
                bb.Bolt(top, { top.x + std::cos(an) * len, top.y + (static_cast<float>((h >> 9) % 100u) * 0.01f - 0.4f) * len, top.z + std::sin(an) * len }, 0.20f, load ? 0.06f : 0.03f, h, Color{ 96, 210, 255, 255 });
            }
            bb.Glow(top, load ? 2.6f * (1.2f - c.empCharge / kDM.empChargeSec) : 0.45f, Color{ 80, 200, 255, 200 });
        }
        if (c.potatoTimer > 0.0f) { // Blinks faster and faster
            const float on = std::max(0.0f, std::sin(c.potatoTimer * (c.potatoTimer < 3.0f ? 25.1f : 12.6f)));
            const Vector3 at = Vector3Transform({ 0.0f, vm.mountTop.y + 1.0f, -0.4f }, wm);
            bb.Glow(at, 0.7f + 2.4f * on, Color{ 255, 70, 24, 220 });
            if (!isSelfCockpit) for (float wd : { 0.12f, 0.35f, 0.8f }) bb.Beam(at, { at.x, at.y + 15.0f, at.z }, wd, FadeA(Color{ 255, 110, 30, 120 }, 0.35f + 0.65f * on), Color{ 255, 90, 30, 0 });
        }
        const bool strong = c.abilityTell > 0.02f || c.bulldozeTimer > 0.0f || (c.nitroOn && c.abilityCd <= 0.0f && !c.isRemoteHuman);
        if (strong && c.archetype == DmArchetype::Interceptor) {
            // Blade of light at road level
            const float w0 = vm.mountFlank.x + 0.35f, p = 0.7f + 0.3f * std::sin(wTime * 40.0f);
            const Vector3 l0 = Vector3Transform({ w0, 0.22f, 1.7f }, wm), r0 = Vector3Transform({ -w0, 0.22f, 1.7f }, wm), n0 = Vector3Transform({ 0.0f, 0.16f, 3.3f }, wm);
            for (float th : { 0.42f, 0.13f }) { const Color bc = th > 0.2f ? FadeA(Color{ 60, 220, 255, 200 }, p) : Color{ 230, 252, 255, 255 }; bb.Beam(l0, n0, th, bc, bc); bb.Beam(r0, n0, th, bc, bc); }
            bb.Glow(n0, 0.8f, FadeA(Color{ 90, 230, 255, 220 }, p));
        } else if (strong && c.archetype == DmArchetype::Juggernaut) {
            // Bow wave of dust and fire
            for (int k = 0; k <= 8; ++k) {
                const float an = PI * static_cast<float>(k) / 8.0f, fl = 0.7f + 0.3f * std::sin(wTime * 47.0f + static_cast<float>(k) * 2.0f);
                bb.Glow(Vector3Transform({ std::cos(an) * 1.5f, 0.3f + std::sin(an) * 1.5f, 2.9f }, wm), 0.75f * fl, Color{ 255, 130, 36, 190 });
            }
        } else if (c.abilityTell > 0.02f) {
            bb.Glow(Vector3Transform({ 0.0f, 0.75f, 2.5f }, wm), 1.1f + 0.3f * std::sin(wTime * 40.0f), Color{ 255, 190, 80, 230 });
        }
        if (c.hookTarget >= 0 && c.hookTarget < static_cast<int>(dm.GetCars().size())) {
            // Harpoon: taut cable, bright enough to be read at speed
            const Vector3 a = Vector3Transform({ 0.0f, 0.75f, 2.2f }, wm), t = dm.GetCars()[static_cast<size_t>(c.hookTarget)].pos, b{ t.x, t.y + 0.9f, t.z };
            const float reach = std::clamp((kDM.hookSec - c.hookTimer) / 0.12f, 0.0f, 1.0f);
            const Vector3 e = Vector3Lerp(a, b, reach);
            bb.Beam(a, e, 0.24f, Color{ 255, 150, 40, 120 }, Color{ 255, 170, 60, 160 });
            bb.Beam(a, e, 0.08f, Color{ 255, 240, 210, 255 }, Color{ 255, 240, 210, 255 });
            for (int k = 1; k < 8; ++k) bb.Glow(Vector3Lerp(a, e, std::fmod(static_cast<float>(k) / 8.0f + 1.0f - std::fmod(wTime * 1.2f, 1.0f), 1.0f)), 0.22f, Color{ 255, 200, 110, 230 });
            bb.Glow(e, 0.9f, Color{ 255, 170, 60, 220 });
        }
        if (c.nitroOn && c.nitroRamTimer <= 0.0f) {
            // Flames of the nitro
            for (float sx : { 1.0f, -1.0f }) {
                const Vector3 tail = Vector3Transform({ sx * vm.exhaustPos.x, vm.exhaustPos.y + 0.06f, vm.exhaustPos.z }, wm);
                const Vector3 back = Vector3Scale(c.GetForward(), -1.0f);
                const float   len  = 2.3f + 0.6f * std::sin(wTime * 83.0f + sx * 2.0f);
                bb.Beam(tail, Vector3Add(tail, Vector3Scale(back, len)), 0.46f, Color{ 255, 130, 40, 220 }, Color{ 255, 40, 90, 0 });
                bb.Beam(tail, Vector3Add(tail, Vector3Scale(back, len * 0.5f)), 0.20f, Color{ 210, 236, 255, 255 }, Color{ 110, 170, 255, 0 });
                bb.Glow(tail, 0.42f, Color{ 255, 190, 120, 210 });
            }
        }
        if (c.empTimer > 0.0f) {
            // Crackling arcs around a stunned car
            const uint32_t tick = static_cast<uint32_t>(wTime * 24.0f);
            for (uint32_t k = 0; k < 6; ++k) {
                const uint32_t h = (tick * 73856093u) ^ (k * 19349663u) ^ (static_cast<uint32_t>(c.id) * 83492791u);
                const float a0 = static_cast<float>(h % 628u) * 0.01f, a1 = a0 + 1.0f + static_cast<float>((h >> 10) % 100u) * 0.012f;
                const Vector3 q0 = Vector3Transform({ std::cos(a0) * 1.15f, 0.35f + static_cast<float>((h >> 5) % 100u) * 0.012f, std::sin(a0) * 2.3f }, wm);
                const Vector3 q1 = Vector3Transform({ std::cos(a1) * 1.15f, 0.35f + static_cast<float>((h >> 15) % 100u) * 0.012f, std::sin(a1) * 2.3f }, wm);
                bb.Bolt(q0, q1, 0.22f, 0.045f, h, Color{ 80, 190, 255, 255 });
            }
        }
        if (c.mostWanted && c.ghostTimer <= 0.0f) {
            const Vector3 halo{ c.pos.x, c.pos.y + 3.2f, c.pos.z };
            if (c.isPlayer) DrawLightWall(halo, 1.5f, 0.14f, 20, Color{ 255, 198, 32, 95 }, Color{ 255, 236, 140, 20 }); // Never in the way of the one who drives
            else {
                DrawLightWall(halo, 1.5f, 0.45f, 14, Color{ 255, 198, 32, 255 }, Color{ 255, 236, 140, 60 });
                const float far = std::clamp((Vector3Distance(camera_.position, c.pos) - 40.0f) / 40.0f, 0.0f, 1.0f); // The beam is for finding them, not for the duel
                if (far > 0.01f) DrawLightWall(c.pos, 1.0f, 34.0f, 10, FadeA(Color{ 255, 190, 30, 60 }, far), Color{ 255, 190, 30, 0 });
            }
        }
    }
    stage("tirs, mortier et explosions");
    // Orbital strike: a thin beam marks each circle, then the column of fire comes down
    for (const auto& z : dm.GetStrike()) {
        const float age = dm.GetStrikeTime() - z.at, H = 190.0f;
        const Vector3 top{ z.pos.x, z.pos.y + H, z.pos.z }, low{ z.pos.x, z.pos.y + 0.2f, z.pos.z };
        if (!z.done) {
            const float in = std::clamp(dm.GetStrikeTime() / 0.35f, 0.0f, 1.0f), near01 = std::clamp(1.0f + age / 0.6f, 0.0f, 1.0f), fl = 0.8f + 0.2f * std::sin(wTime * 31.0f + z.pos.x);
            bb.Beam(low, top, 0.9f + 2.6f * near01, FadeA(Color{ 255, 70, 30, 110 }, in * fl), FadeA(Color{ 255, 70, 30, 60 }, in * fl));
            bb.Beam(low, top, 0.22f + 0.5f * near01, FadeA(Color{ 255, 226, 190, 255 }, in), FadeA(Color{ 255, 180, 120, 120 }, in));
            bb.Glow(low, 1.6f + 3.0f * near01, FadeA(Color{ 255, 90, 40, 200 }, in * fl));
            continue;
        }
        if (age > 1.1f) continue;
        const float k = 1.0f - age / 1.1f, burn = k * k, fl = 0.88f + 0.12f * std::sin(wTime * 71.0f + z.pos.z), W = kDM.strikeRadius * (0.55f + 0.75f * std::min(1.0f, age / 0.10f)) * (0.35f + 0.65f * k);
        for (int s = 0; s < 14; ++s) { // Thin layers: the edge of the column melts into the air
            const float u = static_cast<float>(s) / 13.0f, wd = W * (0.42f + 1.75f * u);
            bb.Beam(low, top, wd, FadeA(Color{ 255, static_cast<unsigned char>(150 - 92 * u), static_cast<unsigned char>(52 - 40 * u), 46 }, burn * fl * (1.15f - 0.75f * u)), FadeA(Color{ 255, static_cast<unsigned char>(130 - 84 * u), 26, 34 }, burn * fl * (1.15f - 0.75f * u)));
        }
        bb.Beam(low, top, W * 0.40f, FadeA(Color{ 255, 246, 220, 255 }, k), FadeA(Color{ 255, 214, 150, 220 }, k));
        bb.Glow({ low.x, low.y + 2.0f, low.z }, 26.0f * (0.5f + 0.5f * k), FadeA(Color{ 255, 140, 50, 255 }, burn));
    }
    for (const auto& v : dm.GetVortices()) {
        if (!visible(v.pos, 34.0f, 420.0f)) continue;
        const float in = std::clamp((kDM.vortexSec - v.left) / 0.35f, 0.0f, 1.0f), last = std::clamp(1.0f - v.left / 0.5f, 0.0f, 1.0f);
        const Vector3 c{ v.pos.x, v.pos.y + 3.2f, v.pos.z };
        const float r = 2.4f * in * (1.0f - 0.55f * last);
        for (int arm = 0; arm < 9; ++arm) { // Arms winding towards the heart
            Vector3 prev{};
            for (int s = 0; s <= 22; ++s) {
                const float t = static_cast<float>(s) / 22.0f, rr = r + (kDM.vortexRadius * 0.62f * in - r) * t * t, an = static_cast<float>(arm) * 2.0f * PI / 9.0f - wTime * 5.0f + 3.4f * t;
                const Vector3 q{ c.x + std::cos(an) * rr, c.y + (0.35f - c.y + v.pos.y) * t * t, c.z + std::sin(an) * rr };
                if (s > 0) { const float fade = 1.0f - t; bb.Beam(prev, q, 0.16f + 0.42f * t, FadeA(Color{ 150, 96, 255, 235 }, fade * in + 0.05f), FadeA(Color{ 110, 60, 255, 235 }, fade * in)); }
                prev = q;
            }
        }
        DrawLightWall({ v.pos.x, v.pos.y + 0.15f, v.pos.z }, kDM.vortexRadius * in, 1.1f, 48, FadeA(Color{ 142, 92, 255, 150 }, 0.7f), Color{ 142, 92, 255, 0 });
        bb.Glow(c, r * 2.4f + 9.0f * last, Color{ 132, 80, 255, 210 });
        for (int s = 0; s < 28; ++s) { // Bright rim of the hole
            const float a0 = 2.0f * PI * static_cast<float>(s) / 28.0f, a1 = 2.0f * PI * static_cast<float>(s + 1) / 28.0f;
            auto on = [&](float a) { return Vector3Add(c, Vector3Add(Vector3Scale(bb.right, std::cos(a) * r * 1.06f), Vector3Scale(bb.up, std::sin(a) * r * 1.06f))); };
            bb.Beam(on(a0), on(a1), 0.16f + 0.1f * std::sin(wTime * 20.0f + a0 * 3.0f), Color{ 206, 170, 255, 255 }, Color{ 206, 170, 255, 255 });
        }
    }
    for (const auto& u : dm.GetTraffic()) {
        if (!u.alive || !visible(u.pos, 6.0f, 320.0f)) continue;
        if (u.isDrone) {
            // Scan cone reaching the ground
            const float gy = u.pos.y - kDM.droneHeightY;
            DrawCylinder({ u.pos.x, gy + 0.1f, u.pos.z }, 0.2f, 2.2f, kDM.droneHeightY - 0.3f, 12, Color{ 255, 42, 92, 44 });
            bb.Glow(u.pos, 1.0f, Color{ 255, 48, 96, 160 });
        } else {
            Matrix tm = MatrixMultiply(MatrixRotateY(u.yaw), MatrixTranslate(u.pos.x, u.pos.y, u.pos.z));
            const float nose = u.isTanker ? 4.75f : (u.convoy == 2 ? 3.35f : 2.1f), rear = u.isTanker ? -4.95f : (u.convoy == 2 ? -3.36f : -2.1f);
            if (u.convoy) { // Red and gold beacons
                const float on = std::max(0.0f, std::sin(wTime * 9.0f + static_cast<float>(u.convoy)));
                bb.Glow(Vector3Transform({ 0.0f, u.convoy == 2 ? 3.2f : 2.1f, 1.2f }, tm), 0.4f + 1.4f * on, FadeA(u.convoy == 2 ? Color{ 255, 200, 40, 230 } : Color{ 255, 50, 40, 230 }, 0.25f + 0.75f * on));
            }
            if (u.carrier) { // Seen from afar, faint once beside the truck
            const float far = std::clamp((Vector3Distance(camera_.position, u.pos) - 25.0f) / 45.0f, 0.15f, 1.0f);
            DrawLightWall({ u.pos.x, u.pos.y + (u.isTanker ? 3.6f : 3.2f), u.pos.z }, 0.9f, 26.0f, 12, FadeA(Color{ 255, 206, 48, 80 }, far), Color{ 255, 206, 48, 0 });
        }
            if (u.isTanker) { // Warning beacons
                for (float sx : { 0.85f, -0.85f }) {
                    const float on = std::max(0.0f, std::sin(wTime * 11.0f + (sx > 0.0f ? 0.0f : PI)));
                    bb.Glow(Vector3Transform({ sx, 3.35f, 3.2f }, tm), 0.6f + 2.2f * on, FadeA(u.carrier ? Color{ 255, 206, 48, 230 } : Color{ 255, 140, 20, 230 }, 0.25f + 0.75f * on));
                }
            }
            for (float sx : { 0.6f, -0.6f }) {
                bb.Glow(Vector3Transform({ sx, 0.7f, nose }, tm), 0.5f, Color{ 255, 244, 214, 190 });
                bb.Glow(Vector3Transform({ sx, 0.7f, rear }, tm), 0.45f, Color{ 255, 40, 40, 190 });
            }
        }
    }

    // Cannon: each round is a bright streak that really travels from the muzzle to the impact
    for (const auto& tr : dm.GetTracers()) {
        const float p = 1.0f - std::clamp(tr.life / std::max(0.01f, tr.maxLife), 0.0f, 1.0f);
        Vector3 from = tr.start;
        if (tr.shooterId >= 0 && tr.shooterId < static_cast<int>(dm.GetCars().size())) {
            const DmCar& sh = dm.GetCars()[static_cast<size_t>(tr.shooterId)];
            if (sh.alive) from = GatlingMuzzle(sh, vehicles, sh.isPlayer && camMode == CameraMode::Cockpit && !attractMode);
        }
        const float len = std::max(0.1f, Vector3Distance(from, tr.end));
        const float head = std::min(1.0f, p * 1.15f), back = std::max(0.0f, head - std::min(0.9f, 16.0f / len));
        const Vector3 h = Vector3Lerp(from, tr.end, head), b = Vector3Lerp(from, tr.end, back);
        bb.Beam(from, h, 0.035f, FadeA(tr.color, 0.10f), FadeA(tr.color, 0.35f));
        bb.Beam(b, h, 0.15f, FadeA(tr.color, 0.0f), FadeA(tr.color, 0.85f));
        bb.Beam(Vector3Lerp(b, h, 0.4f), h, 0.075f, Color{ 255, 250, 225, 0 }, Color{ 255, 252, 236, 255 });
        bb.Glow(h, 0.24f, tr.color);
    }
    for (const auto& pr : dm.GetProjectiles()) {
        const bool sup = (pr.kind == DmWeaponKind::SuperOrbital);
        if (sup && pr.frozen) { // The place it falls on, seen from the end of the street
            const Vector3 low{ pr.goal.x, pr.goal.y + 0.2f, pr.goal.z }, top{ low.x, low.y + 45.0f, low.z };
            const float   fl = 0.8f + 0.2f * std::sin(wTime * 31.0f + pr.goal.x);
            bb.Beam(low, top, 0.8f, FadeA(Color{ 255, 70, 30, 120 }, fl), Color{ 255, 70, 30, 0 });
            bb.Beam(low, top, 0.2f, Color{ 255, 226, 190, 255 }, Color{ 255, 180, 120, 0 });
        }
        const Color pc = sup ? Color{ 255, 214, 62, 255 }
                       : (pr.kind == DmWeaponKind::HomingMissiles ? Color{ 255, 70, 180, 255 } : Color{ 255, 150, 50, 255 });
        const Vector3 dir = pr.DrawDir();
        const float big = 0.5f + 0.5f * std::min(1.0f, pr.age / 0.22f);
        const Vector3 nozzle = Vector3Subtract(pr.DrawPos(), Vector3Scale(dir, 1.75f * big));
        const float fl = 1.0f + 0.25f * std::sin(wTime * 113.0f + static_cast<float>(pr.id) * 2.1f);
        bb.Beam(nozzle, Vector3Subtract(nozzle, Vector3Scale(dir, 7.5f * fl * big)), 1.05f * big, FadeA(pc, 0.95f), FadeA(pc, 0.0f));
        bb.Beam(nozzle, Vector3Subtract(nozzle, Vector3Scale(dir, 3.4f * fl * big)), 0.48f * big, Color{ 255, 250, 232, 255 }, FadeA(pc, 0.0f));
        bb.Glow(nozzle, 1.9f * fl * big, FadeA(pc, 0.8f));
        bb.Glow(nozzle, 0.62f * big, WHITE);
    }
    for (const auto& m : dm.GetMines()) {
        const bool armed = m.armTimer <= 0.0f;
        const bool on = armed ? (static_cast<int>(wTime * 5.0f + static_cast<float>(m.id)) % 2 == 0) : (static_cast<int>(wTime * 16.0f) % 2 == 0);
        const Color mc = armed ? Color{ 255, 34, 44, 255 } : Color{ 255, 190, 40, 255 };
        if (on) { bb.Glow({ m.pos.x, m.pos.y + 0.30f, m.pos.z }, 0.75f, mc); bb.Glow({ m.pos.x, m.pos.y + 0.30f, m.pos.z }, 0.20f, WHITE); }
        if (!visible(m.pos, 5.0f, kDM.mineSeenAt)) continue;
        // Pulsing red light, a little wider when far so that it never gets lost; hidden by the buildings like everything else
        const float dist = Vector3Distance(bb.eye, m.pos), beat = 0.62f + 0.38f * std::sin(wTime * 5.0f + static_cast<float>(m.id) * 1.3f), high = kDM.mineLightHeight * std::min(1.0f, m.age / 0.5f);
        const Vector3 foot{ m.pos.x, m.pos.y + 0.15f, m.pos.z }, top{ m.pos.x, m.pos.y + high, m.pos.z };
        bb.Beam(foot, top, 0.55f + 0.008f * dist, FadeA(mc, 0.55f * beat), FadeA(mc, 0.10f * beat));
        bb.Beam(foot, top, 0.14f + 0.003f * dist, FadeA(mc, beat), FadeA(mc, 0.55f * beat));
        bb.Glow(top, (0.55f + 0.006f * dist) * (0.8f + 0.3f * beat), FadeA(mc, 0.9f * beat));
        if (!armed) continue;
        // Red disc: the whole ground where a car sets it off
        const float ground = arena.TerrainY(m.pos.x, m.pos.z);
        auto rim = [&](int i, float k) {
            const float a = 2.0f * PI * static_cast<float>(i) / 28.0f, x = m.pos.x + std::cos(a) * kDM.mineTriggerRadius * k, z = m.pos.z + std::sin(a) * kDM.mineTriggerRadius * k;
            return Vector3{ x, m.pos.y + 0.03f + arena.TerrainY(x, z) - ground, z };
        };
        for (int i = 0; i < 28; ++i) {
            const Vector3 a = rim(i, 1.0f), b = rim(i + 1, 1.0f);
            rlCheckRenderBatchLimit(3);
            rlBegin(RL_TRIANGLES);
            rlColor4ub(mc.r, mc.g, mc.b, static_cast<unsigned char>(34.0f + 26.0f * beat));
            rlVertex3f(m.pos.x, m.pos.y + 0.03f, m.pos.z);
            rlColor4ub(mc.r, mc.g, mc.b, static_cast<unsigned char>(92.0f + 48.0f * beat));
            rlVertex3f(b.x, b.y, b.z); rlVertex3f(a.x, a.y, a.z);
            rlEnd();
        }
        if (dist > 90.0f) continue;
        // Sensor sweep
        DrawLightWall({ m.pos.x, m.pos.y + 0.02f, m.pos.z }, kDM.mineTriggerRadius, 0.18f, 26, FadeA(mc, 0.30f), FadeA(mc, 0.0f));
        const float sa = wTime * 3.4f + static_cast<float>(m.id);
        bb.Beam({ m.pos.x, m.pos.y + 0.16f, m.pos.z }, { m.pos.x + std::cos(sa) * kDM.mineTriggerRadius, m.pos.y + 0.16f, m.pos.z + std::sin(sa) * kDM.mineTriggerRadius }, 0.05f, FadeA(mc, 0.9f), FadeA(mc, 0.2f));
    }
    for (const auto& fl : dm.GetFlares()) {
        const float fk = 0.8f + 0.35f * std::sin(wTime * 61.0f + static_cast<float>(fl.id) * 1.7f);
        bb.Glow(fl.pos, 1.9f * fk, Color{ 255, 170, 72, 150 });
        bb.Glow(fl.pos, 0.55f, Color{ 255, 250, 224, 255 });
        for (int k = 0; k < 3; ++k) { const float a = wTime * 23.0f + static_cast<float>(k) * 2.1f + static_cast<float>(fl.id); bb.Beam(fl.pos, Vector3Add(fl.pos, { std::cos(a) * 0.9f, std::sin(a * 1.3f) * 0.9f, std::sin(a) * 0.9f }), 0.05f, Color{ 255, 236, 180, 255 }, Color{ 255, 140, 40, 0 }); }
    }
    for (const auto& sw : dm.GetShockwaves()) {
        const float a = std::clamp(sw.life / std::max(0.01f, sw.maxLife), 0.0f, 1.0f), grow = 1.0f - a;
        if (sw.electric) {
            // EMP: a dome of light racing outwards, with lightning crawling on the ground
            const int seg = 26;
            for (int r = 0; r < 4; ++r) {
                const float el = static_cast<float>(r) * 0.36f, rr = sw.radius * std::cos(el), hy = sw.radius * std::sin(el) * 0.55f;
                DrawLightWall({ sw.pos.x, sw.pos.y - 0.4f + hy, sw.pos.z }, rr, 0.9f + 1.4f * grow, seg, FadeA(sw.color, a * (0.75f - 0.15f * r)), FadeA(sw.color, 0.0f));
            }
            const uint32_t tick = static_cast<uint32_t>(wTime * 30.0f);
            for (uint32_t k = 0; k < 14; ++k) {
                const uint32_t h = (tick * 73856093u) ^ (k * 19349663u);
                const float an = static_cast<float>(k) * 0.449f + static_cast<float>(h % 100u) * 0.004f;
                const float r0 = sw.radius * 0.35f;
                bb.Bolt({ sw.pos.x + std::cos(an) * r0, sw.pos.y + 0.4f, sw.pos.z + std::sin(an) * r0 },
                        { sw.pos.x + std::cos(an + 0.12f) * sw.radius, sw.pos.y + 0.15f + 0.9f * static_cast<float>((h >> 8) % 100u) * 0.01f, sw.pos.z + std::sin(an + 0.12f) * sw.radius },
                        0.55f, 0.07f, h, FadeA(sw.color, a));
            }
            bb.Glow(sw.pos, 3.0f + sw.radius * 0.35f, FadeA(Color{ 190, 240, 255, 255 }, a * a));
        } else {
            // Glows brought towards the camera, otherwise the ground cuts them along a straight line
            auto blastGlow = [&](float h, float size, Color c) {
                const Vector3 q{ sw.pos.x, sw.pos.y + h, sw.pos.z };
                const float d = std::max(0.1f, Vector3Distance(q, camera_.position)), k = std::min(size, d * 0.55f) / d;
                bb.Glow(Vector3Lerp(q, camera_.position, k), size * (1.0f - k), c);
            };
            // Blast: blinding flash, then a thin pressure ring skimming the ground
            DrawLightWall({ sw.pos.x, sw.pos.y - 0.3f, sw.pos.z }, sw.radius, 0.7f + 0.8f * grow, 30, FadeA(Color{ 255, 226, 178, 255 }, a * a * 0.75f), FadeA(sw.color, 0.0f));
            if (a > 0.72f) {
                const float k = (a - 0.72f) / 0.28f;
                blastGlow(1.0f, sw.maxRadius * (0.55f + 0.5f * k), FadeA(Color{ 255, 240, 214, 255 }, k));
            }
            blastGlow(1.2f, sw.maxRadius * 0.62f, FadeA(sw.color, a * a * 0.26f));
        }
    }
    for (const auto& pt : dm.GetParticles()) {
        const float a = std::clamp(pt.life / std::max(0.01f, pt.maxLife), 0.0f, 1.0f);
        if (pt.kind == ParticleKind::Spark) {
            // Stretched along the speed, cooling from white to its own colour
            const Vector3 tail = Vector3Subtract(pt.pos, Vector3Scale(pt.vel, 0.035f));
            const Color hot = a > 0.6f ? Color{ 255, 246, 220, 255 } : pt.color;
            bb.Beam(tail, pt.pos, pt.size * 0.75f, FadeA(pt.color, 0.0f), FadeA(hot, std::min(1.0f, a * 2.0f)));
        } else if (pt.kind == ParticleKind::Glow || (pt.kind == ParticleKind::Fire && !fxShaderLoaded_)) {
            bb.Glow(pt.pos, pt.size * (1.0f + pt.grow * (1.0f - a)), FadeA(pt.color, a));
        }
    }
    rlDrawRenderBatchActive();
    if (fxShaderLoaded_) {
        const float modeFire = 4.0f, modeStar = 5.0f;
        SetShaderValue(fxShader_, locFxMode_, &modeFire, SHADER_UNIFORM_FLOAT);
        BeginBlendMode(BLEND_ALPHA); // Not additive: stacked flames keep their colours instead of turning white
        BeginShaderMode(fxShader_);
        for (const auto& pt : dm.GetParticles()) {
            if (pt.kind != ParticleKind::Fire || !visible(pt.pos, 6.0f, 420.0f)) continue;
            const float a = std::clamp(pt.life / std::max(0.01f, pt.maxLife), 0.0f, 1.0f);
            const float sd = std::floor(std::fmod(pt.maxLife * 971.0f + pt.size * 313.0f, 29.0f));
            bb.Puff(pt.pos, pt.size * (1.0f + pt.grow * (1.0f - a)) * 1.35f, sd + (1.0f - a) * 0.9f, sd, FadeA(pt.color, a));
        }
        EndShaderMode();
        rlDrawRenderBatchActive();
        BeginBlendMode(BLEND_ADDITIVE);
        SetShaderValue(fxShader_, locFxMode_, &modeStar, SHADER_UNIFORM_FLOAT);
        BeginShaderMode(fxShader_);
        for (const auto& c : dm.GetCars()) {
            // Muzzle flash: a star facing the camera and a tongue of fire along the barrels
            if (!c.alive || c.sinceShot > 0.045f || !visible(c.pos, 6.0f, 260.0f)) continue;
            const bool inside = c.isPlayer && camMode == CameraMode::Cockpit && !attractMode;
            const Vector3 mz = GatlingMuzzle(c, vehicles, inside);
            const float sd = std::floor(std::fmod(c.turretSpin * 7.3f + static_cast<float>(c.id) * 3.0f, 29.0f));
            const float k = 1.0f - 0.5f * c.sinceShot / 0.045f, yaw = c.yaw - c.turretYaw;
            const Vector3 f{ std::sin(yaw), 0.0f, std::cos(yaw) };
            bb.Puff(mz, (inside ? 0.40f : 0.85f) * k, sd, sd, Color{ 255, 186, 82, 255 });
            bb.Puff(Vector3Add(mz, Vector3Scale(f, 0.45f)), (inside ? 0.26f : 0.60f) * k, sd * 1.7f, sd + 1.0f, Color{ 255, 150, 60, 235 });
            bb.Puff(Vector3Add(mz, Vector3Scale(f, 0.85f)), (inside ? 0.16f : 0.38f) * k, sd * 2.3f, sd + 2.0f, Color{ 255, 120, 44, 200 });
        }
        EndShaderMode();
        rlDrawRenderBatchActive();
    }

    stage("poussiere et pluie");
    // Overtime: shrinking electromagnetic wall
    if (dm.IsOvertime()) {
        const float r = dm.GetOvertimeRadius();
        const float flick = 0.75f + 0.25f * std::sin(wTime * 14.0f);
        DrawLightWall({ 0.0f, -8.0f, 0.0f }, r, 52.0f, 72, FadeA(Color{ 255, 42, 168, 190 }, flick), Color{ 255, 42, 168, 0 });
        DrawLightWall({ 0.0f, 0.0f, 0.0f }, r - 0.4f, 7.0f, 72, FadeA(Color{ 255, 80, 90, 230 }, flick), Color{ 255, 60, 80, 0 });
    }

    // Dust and pollen floating in the light, splashes of the rain on the ground
    if (adv && !mirrorPass && !attractMode) {
        const Vector3 cp = camera_.position;
        const float box = 26.0f;

        auto wrap = [&](float o, float c) { float r = o - c; r -= std::floor(r / box) * box; return c + r - box * 0.5f; };
        if (rainK < 0.98f) {
            const Vector3 dv = sky.Mix3({ 255, 240, 210 }, { 255, 190, 130 }, { 150, 180, 230 }, { 150, 180, 230 });
            const Color dc{ static_cast<unsigned char>(dv.x), static_cast<unsigned char>(dv.y), static_cast<unsigned char>(dv.z), static_cast<unsigned char>(sky.Mix(120, 130, 60, 60)) };
            for (int i = 0, n = static_cast<int>(260.0f * (1.0f - rainK)); i < n; ++i) {
                const Drop& s = DropOf(i);
                const float t = wTime * (0.25f + 0.3f * s.speed), ph = static_cast<float>(i);
                const Vector3 q{ wrap(s.x * box + t * 1.4f + 0.5f * std::sin(t + ph), cp.x), cp.y - 3.2f + 7.0f * s.y + 0.4f * std::sin(t * 1.7f + ph), wrap(s.z * box + t * 0.8f, cp.z) };
                const float d = Vector3Distance(q, cp);
                if (d < 1.2f || d > 12.0f) continue;
                bb.Glow(q, 0.010f + 0.014f * s.size, FadeA(dc, std::min(1.0f, d - 1.2f) * (1.0f - d / 12.0f) * (0.5f + 0.5f * std::sin(t * 5.0f + ph * 2.0f))));
            }
        }
        if (rainK > 0.02f) {
            for (int i = 0, n = static_cast<int>(170.0f * rainK); i < n; ++i) {
                const float cyc = wTime * 2.6f + DropOf(i).beat, k = std::floor(cyc), a = cyc - k;
                const int   s = i + static_cast<int>(k) * 131;
                // Each drop stays where it fell on the road, whatever the camera does; only the choice of the square follows it
                auto fixed = [](float o, float c) { constexpr float kSpan = 44.0f; float r = o * kSpan - c; r -= std::floor(r / kSpan) * kSpan; return c + r - kSpan * 0.5f; };
                const float x = fixed(Scatter(s, 12.9898f), cp.x), z = fixed(Scatter(s, 78.233f), cp.z);
                const Vector3 q{ x, arena.GroundHeightAt({ x, cp.y, z }) + 0.03f, z };
                if (q.y > cp.y || !visible(q, 0.5f, 30.0f) || !view.Sphere(q, 2.5f)) continue;
                const Color sc{ 170, 205, 240, static_cast<unsigned char>(120.0f * (1.0f - a)) };
                DrawLightWall(q, 0.03f + 0.16f * a, 0.05f * (1.0f - a), 7, sc, FadeA(sc, 0.0f));
                bb.Beam(q, { q.x, q.y + 0.16f * std::sin(a * PI), q.z }, 0.02f, sc, FadeA(sc, 0.3f));
            }
        }
    }

    // Neon rain streaks: fixed columns that wrap around the camera (none under a roof)
    if (rainK > 0.02f && !mirrorPass && !(player.isUnderRoof && !attractMode)) {
        const Vector3 cp = camera_.position;
        constexpr float kBox = 46.0f;
        for (int i = 0, n = static_cast<int>(260.0f * rainK); i < n; ++i) {
            const float ox = DropOf(i).x * kBox, oz = DropOf(i).z * kBox;
            float rx = ox - cp.x; rx -= std::floor(rx / kBox) * kBox;
            float rz = oz - cp.z; rz -= std::floor(rz / kBox) * kBox;
            float ry = std::fmod(wTime * 34.0f + static_cast<float>(i) * 1.7f, 24.0f);
            Vector3 top{ cp.x + rx - kBox * 0.5f, cp.y + 12.0f - ry, cp.z + rz - kBox * 0.5f };
            Vector3 bot{ top.x + 0.12f, top.y - 1.5f, top.z };
            bb.Beam(top, bot, 0.025f, Color{ 150, 215, 255, 20 }, Color{ 180, 230, 255, 105 });
        }
    }
    EndBlendMode();

    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
    EndMode3D();
}

} // namespace game
