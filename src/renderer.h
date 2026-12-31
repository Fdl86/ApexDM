#pragma once

#include "city_arena.h"
#include "config.h"
#include "deathmatch.h"
#include "gfx.h"
#include "vehicles.h"
#include "car_look.h"
#include "realism.h"
#include "raylib.h"

namespace game {

class Renderer {
public:
    void Init(VehicleAssets& vehicles, bool photosNow = true); // photosNow: the realistic rendering is used at once
    // One shader per material: compiled during the loading screens, not in the first frame
    void PrepareShaders(const Settings& settings) const;
    void FinishShaders() const;
    int ShaderFamily(const Settings& settings) const; // See gfx::FamilyOf
    bool BuildCityModels(CityArena& city) const; // GPU models of the city, lit by the main shader
    void Shutdown();
    // Camera & world render (shaders, post-FX & AA)
    void UpdateDeathmatchCamera(float dt, const DeathmatchWorld& dm, const CityArena& arena,
                                const VehicleAssets& vehicles, CameraMode camMode,
                                bool attractMode, bool lookBack = false);
    void SetGrey(float amount) { grey_ = amount; } // 0..1: colours leave the picture (start line, end of the match)
    bool PhotosReady(const Settings& settings) const; // false: still being read, the standard rendering stands in
    void SetAutoScale(int percent) { autoScale_ = percent; } // Upper limit of the definition, set by the automatic adjustment
    void ResetCamera() { camInitialized_ = false; }
    void OverrideCamera(Vector3 pos, Vector3 target) { camera_.position = pos; camera_.target = target; } // Screenshots
    void DrawDeathmatchWorld(const DeathmatchWorld& dm, const CityArena& arena,
                             const VehicleAssets& vehicles, const Settings& settings,
                             CameraMode camMode, bool attractMode);

    // Car on a turntable, shown by the preparation screen
    void DrawGarage(const VehicleAssets& vehicles, DmArchetype arch, LookCode look, float time);

    const Camera3D&  GetCamera() const        { return camera_; }
    const Texture2D* GetGarageTexture() const { return garageRT_.id > 0 ? &garageRT_.texture : nullptr; }
    const Texture2D* GetMirrorTexture() const { return mirrorVisible_ ? &mirrorRT_.texture : nullptr; }
    bool             AreShadersReady() const  { return shaderLoaded_ && skyShaderLoaded_; }
    bool             ArePostFxReady() const   { return postShaderLoaded_ && sceneReady_ && msaaReady_; }

private:
    RenderTexture2D garageRT_{};
    Camera3D camera_{};
    Vector3  camGoalPos_{}, camGoalTarget_{}; // Where the smoothed camera was heading at the previous frame
    Vector3  camSmoothPos_{ 0, 5, -10 };
    Vector3  camSmoothTarget_{ 0, 1, 10 };
    float    camSmoothFov_ = 64.0f;
    bool     camInitialized_ = false;
    int      dmCamView_      = -1;    // Last Deathmatch view (a change of view is a cut)

    Shader   lightingShader_{};
    int      locLightDir_         = -1;
    int      locCamPos_           = -1;
    int      locFogColor_         = -1;
    int      locWeather_          = -1;
    int      locWeatherExtra_     = -1;
    int      locRenderFlags_      = -1;
    int      locDayNight_         = -1;
    int      locHeadlightPos_     = -1;
    int      locHeadlightDir_     = -1;
    int      locHeadlightParams_  = -1;
    int      locHeadlightState_   = -1;
    int      locPlayerTail_       = -1;
    int      locPlayerTailDir_    = -1;
    int      locAheadTail_        = -1;
    int      locStreetLights_     = -1;
    int      locStreetLightColor_ = -1;
    int      locStyle_            = -1;
    int      locSnow_             = -1;
    int      locCarDamage_        = -1;
    int      locCarDamageFx_      = -1;
    int      locCarPaint_ = -1, locCarColB_ = -1, locCarColC_ = -1, locCarLines_ = -1;
    int      locFlashPos_ = -1, locFlashCol_ = -1;
    int      locShadow_ = -1, locSlice_ = -1, locClip_ = -1, locBite_ = -1, locHoles_ = -1, locHoleN_ = -1, locFacade_ = -1, locReal_ = -1, locScreen_ = -1, locShVP_[2] = { -1, -1 }, locOccC_ = -1, locOccF_ = -1, locOccU_ = -1, locOccN_ = -1, locGlowP_ = -1;
    Realism  real_;
    Realism::GatherParams gather_{};
    int     autoScale_ = 100;
    float   grey_ = 0.0f;
    int     farShadowKey_ = -1, farShadowWait_ = 0;
    // Buildings hidden behind others: in the view, in the wet street and in the rear-view mirror
    gfx::Occlusion hidden_, hiddenRefl_, hiddenMirror_;
    SeenSurface waterSeen_;
    int         shadowStep_ = 0;
    int     hiddenKey_ = -1;
    Vector3 farShadowEye_{}, farShadowFwd_{ 0, 0, 1 };
    bool     depthCopyOn_ = false;    // Ambient occlusion, volumetric light and soft particles this frame
    bool     shaderLoaded_ = false;

    // Ink outline shader (inverted hull) & full-screen post-processing shader
    Shader   inkShader_{};
    int      locInkCamPos_ = -1;
    int      locInkParams_ = -1;
    int      locInkColor_  = -1;
    int      locInkFade_   = -1;
    bool     inkShaderLoaded_ = false;

    Shader   postShader_{};
    int      locPostMode_  = -1;
    int      locPostTexel_ = -1;
    int      locPostBloom_ = -1;
    int      locPostGrade_ = -1;
    int      locPostFx_    = -1;
    int      locPostRes_   = -1;
    int      locPostAux_   = -1, locPostShadowTint_ = -1, locPostHighTint_ = -1, locPostGlowTex_ = -1;
    bool     postShaderLoaded_ = false;

    // Dedicated analytical atmospheric FX billboard shader (Gaussian halos, aviation strobes, FBM volumetric smoke)
    Shader   fxShader_{};
    int      locFxMode_    = -1;
    int      locFxTime_    = -1;
    int      locFxSoft_ = -1, locFxScreen_ = -1, locFxLight_ = -1, locFxLightCol_ = -1, locFxZone_ = -1;
    bool     fxShaderLoaded_ = false;

    RenderTexture2D sceneRT_{};
    RenderTexture2D aaRT_{};
    RenderTexture2D bloomA_{};
    RenderTexture2D bloomB_{};
    int             sceneRTWidth_  = 0;
    int             sceneRTHeight_ = 0;
    bool            sceneReady_    = false;

    // Multisampled scene framebuffer (MSAA anti-aliasing mode), lazily allocated only when MSAA is active
    unsigned int    msaaFbo_       = 0;
    unsigned int    msaaColorRbo_  = 0;
    unsigned int    msaaDepthRbo_  = 0;
    bool            msaaReady_     = false;
    AntiAliasing    allocatedAA_   = AntiAliasing::Off;

    Shader   skyShader_{};
    int      locSkyLightDir_      = -1;
    int      locSkySunTrueDir_    = -1;
    int      locSkyMoonDir_       = -1;
    int      locSkyCelestial_     = -1;
    int      locSkySunParams_     = -1;
    int      locSkyMoonParams_    = -1;
    int      locSkyExtra_         = -1;
    int      locSkyFogColor_      = -1;
    int      locSkyWeather_       = -1;
    int      locSkyDayNight_      = -1;
    int      locSkyTime_          = -1;
    int      locSkyRealistic_     = -1;
    int      locSkySnow_          = -1;
    bool     skyShaderLoaded_ = false;
    Vector3  sunDir_{ 0.52f, 0.78f, 0.36f };

    RenderTexture2D mirrorRT_{};
    bool            mirrorReady_ = false;

    bool            mirrorVisible_ = false; // Drawn this frame

    Model    skyDomeModel_{};

    void BuildLightingShader();
    void BuildStyleShaders();
    void EnsurePostTargets(int width, int height, AntiAliasing aaMode);
    void BuildMsaaTarget(int width, int height);
    void UnloadMsaaTarget();
    struct PostPassParams {
        float vignette = 0.1f;
        float chroma   = 0.0f; // px
        float bloom    = 0.3f;
        float time     = 0.0f;
        float boost    = 0.0f;
        float sat      = 1.0f;
        float tint[3]  = { 1.0f, 1.0f, 1.0f };
        bool  aux      = false; // Ambient occlusion + volumetric light + colour grading
        float contrast = 0.0f, grain = 0.0f;
        float shadowTint[3] = {}, highTint[3] = {};
    };
    void RunPostPasses(const PostPassParams& pp, const Settings& settings);
    void RenderDeathmatchScene(const DeathmatchWorld& dm, const CityArena& arena,
                               const VehicleAssets& vehicles, const Settings& settings,
                               CameraMode camMode, bool attractMode, Color fogColor, bool mirrorPass = false);
    void RenderDeathmatchMirror(const DeathmatchWorld& dm, const CityArena& arena,
                                const VehicleAssets& vehicles, const Settings& settings);
    void DrawInkPass(const DeathmatchWorld& dm, const VehicleAssets& vehicles, CameraMode camMode, bool attractMode);
    void DrawRivalOutline(const DmCar& c, const CarDrawState& st, const VehicleAssets& vehicles);
    void BeginOutline(const float* color, Vector4 width, Vector4 fade);
    void EndOutline();
    static Color DeathmatchClearColor(const DeathmatchWorld& dm);
    // Shadow cache for frequent per-draw lightingShader_ uniforms (eliminates redundant glUniform4fv calls!)
    mutable float lastRenderFlags_[4] = { -1.0f, -1.0f, -1.0f, -1.0f };
    mutable float lastCarDmg_[4]      = { -1.0f, -1.0f, -1.0f, -1.0f };
    mutable float lastCarDmgFx_[4]    = { -1.0f, -1.0f, -1.0f, -1.0f };
    mutable bool  uniformCacheReady_  = false;

    void SetRenderFlagsUniform(bool realistic, float carGloss, float materialMode = 0.0f, float retroReflect = 0.0f) const;
    void SetCarDamageUniform(const DmCar* car) const;
    void SetCarPaintUniform(const CarLook& look, const Vector4& lines, const Vector2& flagTops, bool charred) const;
    void DrawCarShaded(const VehicleAssets& vehicles, const CarDrawState& st, bool realistic) const;
};

} // namespace game
