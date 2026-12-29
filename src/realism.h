#pragma once

#include "raylib.h"

namespace game {

// GPU resources behind the realistic rendering: shadow maps, procedural HDR sky map, relief textures,
// planar reflection, ambient occlusion and volumetric light. Everything is computed at start-up or every frame.
class Realism {
public:
    // Texture units kept away from the ones raylib uses
    enum Unit { kUnitAux = 8, kUnitDepth = 9, kUnitEnv = 10, kUnitMaterials = 11, kUnitShadowNear = 12, kUnitShadowFar = 13, kUnitShadowRaw = 14, kUnitReflection = 15 };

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

    void Init(const char* skyVS, const char* skyFS);
    void Shutdown();
    bool Ready() const { return ready_; }

    void SetupLightingShader(Shader s);           // Points the samplers of the main shader to their units
    void BindForLighting() const;                 // Shadow maps, sky map, materials, reflection
    void UnbindShadows() const;

    // Sun or moon shadow maps: 0 = around the camera, 1 = the rest of the district
    void   BeginShadow(int cascade, const Camera3D& cam, Vector3 toLight);
    void   EndShadow();
    Matrix ShadowMatrix(int cascade) const { return shadowVP_[cascade]; }
    bool   InCascade(int cascade, Vector3 p, float radius) const;

    void BakeSky(const SkyState& st);             // Procedural HDR panorama used by reflections and ambient light

    bool BeginReflection(int sceneW, int sceneH, int divisor); // Mirrored city, at half resolution or less
    void EndReflection();

    void EnsureTargets(int w, int h);
    void CopyDepth(int w, int h);                 // Depth of the opaque scene, from the framebuffer in use
    void Gather(const Camera3D& cam, const GatherParams& p); // Ambient occlusion (alpha) + volumetric light (rgb)
    void ApplyOcclusion();                                   // On the current target: opaque scene only
    void BindAux() const;
    bool AuxReady() const { return auxReady_; }

private:
    bool ready_ = false, auxReady_ = false;
    static constexpr int kShadowSize = 2048;
    unsigned int shadowTex_[2]{}, shadowFbo_[2]{}, cmpSampler_ = 0;
    Matrix       shadowVP_[2]{};
    Vector3      shadowCenter_[2]{};
    unsigned int materials_ = 0;

    unsigned int envTex_ = 0, envFbo_ = 0, reflTex_ = 0, reflFbo_ = 0;
    int          reflW_ = 0, reflH_ = 0, envKey_ = -1;
    float        envTime_ = -100.0f;
    Shader       envShader_{}, gatherShader_{}, blurShader_{}, aoShader_{};

    unsigned int depthTex_ = 0, depthFbo_ = 0, auxTex_[2]{}, auxFbo_[2]{};
    int          w_ = 0, h_ = 0, auxW_ = 0, auxH_ = 0;
    int          savedFbo_ = 0, savedView_[4]{};
    unsigned int emptyVao_ = 0;

    void SaveTarget();
    void RestoreTarget() const;
    void BuildMaterials();
    void DrawFullscreen() const;
};

} // namespace game
