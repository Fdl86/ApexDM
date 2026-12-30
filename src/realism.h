#pragma once

#include "raylib.h"

#include <atomic>
#include <cstdint>
#include <thread>
#include <functional>

namespace game {

// GPU resources behind the realistic rendering: shadow maps, procedural HDR sky map, relief textures,
// planar reflection, ambient occlusion and volumetric light. Everything is computed at start-up or every frame.
class Realism {
public:
    static void PrepareMaterials();   // Starts reading the textures in the background
    static bool MaterialsPrepared();

    // Texture units kept away from the ones raylib uses
    enum Unit { kUnitLeaves = 5, kUnitGlow = 6, kUnitPhoto = 7, kUnitAux = 8, kUnitDepth = 9, kUnitEnv = 10, kUnitMaterials = 11, kUnitShadowNear = 12, kUnitShadowFar = 13, kUnitShadowRaw = 14, kUnitReflection = 15, kUnitHeights = 16 };

    struct SkyState {
        Vector3 light{}, sun{}, moon{}, fog{};
        float   weather[4]{}, dayNight[4]{}, celestial[4]{};
        float   time = 0.0f, realistic = 1.0f;
        float   ground[3]{};  // Light sent back by the streets
        float   sunFade = 1.0f; // 0 = hidden by a blackout
        int     key = 0;      // A change forces a new sky map
    };
    struct GatherParams {
        Vector3 light{}, sunColor{}, headPos{}, headDir{};
        float   headPower = 0.0f, haze = 0.0f, time = 0.0f, lampPower = 0.0f, sunPower = 0.0f, ao = 1.0f;
        float   lamps[64]{}, flashPos[16]{}, flashCol[12]{};
    };

    void Init(const char* skyVS, const char* skyFS, bool photosNow = true);
    void NeedPhotos();                            // Starts reading them if the game began without (standard rendering)
    static inline bool loadBehind = false;        // ...while the game goes on, bg::Pump doing the rest. Otherwise at once
    void Shutdown();
    bool Ready() const { return ready_; }
    bool AllPhotos() const { return allPhotos_; }
    bool HasPhotos() const { return photosIn_; }

    void SetupLightingShader(Shader s);           // Points the samplers of the main shader to their units
    void SetGlowMap(unsigned int tex) { glow_ = tex; }
    void BindForLighting() const;                 // Shadow maps, sky map, materials, reflection
    void UnbindShadows() const;

    // Sun or moon shadow maps: 0 = around the camera, 1 = the rest of the district
    void   BeginShadow(int cascade, const Camera3D& cam, Vector3 toLight);
    void   EndShadow();
    // What does not move is drawn once in a wider map, then copied. key: changes with anything drawn in it
    enum class Fixed { Ready, ToDraw, Direct };   // Direct: it changes all the time, better drawn with the rest
    Fixed  AskFixed(int cascade, const Camera3D& cam, Vector3 toLight, const std::function<uint32_t()>& key);
    void   BeginFixed(int cascade, const Camera3D& cam);
    void   BeginShadowOver(int cascade, const Camera3D& cam, Vector3 toLight); // Starts from the kept part
    Matrix ShadowMatrix(int cascade) const { return shadowVP_[cascade]; }
    bool   InCascade(int cascade, Vector3 p, float radius) const;

    void BakeSky(const SkyState& st);             // Procedural HDR panorama used by reflections and ambient light

    bool BeginReflection(int sceneW, int sceneH, int divisor); // Mirrored city, at half resolution or less
    void EndReflection();

    void EnsureTargets(int w, int h);
    void CopyDepth(int w, int h);                 // Depth of the opaque scene, from the framebuffer in use
    void Gather(const Camera3D& cam, const GatherParams& p); // Ambient occlusion (alpha) + volumetric light (rgb)
    void ApplyOcclusion();                                   // On the current target: opaque scene only
    void Steady(unsigned int sceneTex, unsigned int sceneFbo, const Camera3D& cam, const Matrix& car, float dt); // Blends with the previous frames
    void Jitter(float& x, float& y);
    void ForgetSteady() { histOk_ = false; }
    void BindAux() const;
    bool AuxReady() const { return auxReady_; }

private:
    bool ready_ = false, auxReady_ = false;
    static constexpr int kShadowSize = 2048;
    unsigned int shadowTex_[2]{}, shadowFbo_[2]{}, cmpSampler_ = 0;
    Matrix       shadowVP_[2]{};
    Vector3      shadowCenter_[2]{};
    static constexpr int kShadowMargin = 256; // Texels around the kept map: how far the camera goes before it is drawn again
    struct KeptShadow {
        unsigned int tex = 0, fbo = 0;
        Vector3      center{}, spot{}, light{}; // spot: centre in the axes of the light
        uint32_t     key = 0;
        int          age = 0;                   // Pictures since it was drawn
        bool         ok = false, broken = false;
    } kept_[2];
    bool         wide_ = false;                 // Drawing the kept map
    Vector3      Aim(int c, const Camera3D& cam, Vector3 L, Matrix& view, Vector3& center) const;
    void         OpenShadow(const Camera3D& cam, const Matrix& view, const Matrix& proj, bool clear);
    unsigned int glow_ = 0;
    bool allPhotos_ = false; // Every surface has its photograph
    std::atomic<bool> photosIn_{ false };
    std::thread       photoThread_;
    unsigned int materials_ = 0, heights_ = 0, photos_ = 0; // Relief, then colour and roughness of the photographed surfaces

    Texture2D    leaves_{};
    unsigned int envTex_ = 0, envFbo_ = 0, reflTex_ = 0, reflFbo_ = 0, reflRb_ = 0;
    int          reflW_ = 0, reflH_ = 0, envKey_ = -1;
    float        envTime_ = -100.0f;
    Shader       envShader_{}, gatherShader_{}, blurShader_{}, aoShader_{}, steadyShader_{};
    struct View { Vector3 pos{}, f{ 0, 0, 1 }, r{ 1, 0, 0 }, u{ 0, 1, 0 }; float tx = 1.0f, ty = 1.0f; Matrix car{}; } last_;
    unsigned int histTex_[2]{}, histFbo_[2]{};
    int          hist_ = 0, histW_ = 0, histH_ = 0;
    bool         histOk_ = false;
    int          step_ = 0;

    unsigned int depthTex_ = 0, depthFbo_ = 0, auxTex_[2]{}, auxFbo_[2]{};
    int          w_ = 0, h_ = 0, auxW_ = 0, auxH_ = 0;
    int          savedFbo_ = 0, savedView_[4]{};
    unsigned int emptyVao_ = 0;

    void SaveTarget();
    void RestoreTarget() const;
    void BuildMaterials();
    void DrawFullscreen() const;
};

// Was something drawn between Begin and End really visible? The graphics card answers a few pictures later, nobody waits
class SeenSurface {
public:
    bool Begin();
    void End();
    bool Lately() const { return idle_ < 45; } // Stays true for a while: no flicker behind a passing car
    void Shutdown();
private:
    unsigned int q_[3]{};
    bool         asked_[3]{};
    int          at_ = 0, idle_ = 0;
};

} // namespace game
