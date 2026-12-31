#pragma once

#include "prop_models.h"
#include "config.h"
#include "gfx.h"
#include "raylib.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace game {

enum class CityBuildingState : uint8_t {
    Intact     = 0,
    Collapsing = 1,
    Rubble     = 2
};

// Family of architecture drawn by city_buildings.cpp
enum class CityStyle : uint8_t {
    Neon       = 0,
    Deco       = 1, // Miami: pastel hotels with rounded corners
    Condo      = 2, // Miami: white towers and their balconies
    Tenement   = 3, // Hong Kong: old flats above the shops
    HarbourTower = 4, // Hong Kong: thin towers
    Containers = 5, // Stacks of the port and of the industrial blocks
    Warehouse  = 6, // Industrial blocks: metal sheds
    Skeleton   = 7  // Building sites: concrete frames
};

// Character of a block: heights, layout, colours and street furniture
enum class District : uint8_t { Mixed = 0, Business, OldTown, Industrial, Park, Site };

// Hole in a wall: position along the wall, height, side (0 +X, 1 -X, 2 +Z, 3 -Z), radius
struct FacadeHole { float u, y, side, r; };

struct CityBuilding {
    int               id             = 0;
    int               blockX         = 0; // 0..8
    int               blockZ         = 0; // 0..8
    Vector3           center{ 0, 0, 0 }; // Ground center (y = height of the street in front of it)
    float             yaw            = 0.0f; // Facing the street, whatever its direction
    float             cosY           = 1.0f;
    float             sinY           = 0.0f;
    CityStyle         style          = CityStyle::Neon;
    District          district       = District::Mixed;
    float             halfW          = 16.0f;
    float             halfD          = 16.0f;
    float             height         = 36.0f;
    float             hp             = 100.0f;
    float             maxHp          = 100.0f;
    CityBuildingState state          = CityBuildingState::Intact;
    float             collapseTimer  = 0.0f; // Below 0: shaking before the fall. Then 0..kDM.collapseDur
    float             collapseDelay  = -1.0f; // Shaking time, below 0 = drawn at random by the host
    bool              collapseTold   = false; // Side and delay chosen, other machines told
    float             yOffset        = 0.0f; // Height already lost by the walls (0 -> -height * 0.92)
    Vector2           fallDir{ 0, 0 };       // World direction it falls to (0, 0 = not chosen yet)
    int               chainDepth     = 0;    // Brought down by another tower: 1, then 2
    bool              neighboursHit  = false;
    int               lastAttackerId = -1;
    Vector2           fallHint{ 0, 0 };      // Blown away by the last hit (0, 0 = eaten at its foot: comes down on the shooter)
    uint32_t          crushedMask    = 0u;   // Cars already hit by this collapse (one bit per car id)
    std::vector<FacadeHole> holes;            // Marks of the shots
    Vector3           lastHit{ 0, 0, 0 };
    int               stage          = 0;    // 0 sound, 1 damaged, 2 gutted
    float             biteX = 0.0f, biteZ = 0.0f, biteY = 0.0f, biteSize = 0.0f; // Corner torn off: corner, lowest height, width (0 = none)
    float             fxTimer        = 0.0f;
    int               archetypeIdx   = 0;    // 0..4
    int               neonIdx        = 0;    // 0..4 facade palette
    Color             neonColor{ 0, 238, 255, 255 };
    uint32_t          seed           = 0;

    void    SetYaw(float a) { yaw = a; cosY = std::cos(a); sinY = std::sin(a); }
    // World <-> building axes (x = width, z = depth)
    Vector2 ToLocal(float x, float z) const {
        const float dx = x - center.x, dz = z - center.z;
        return { dx * cosY - dz * sinY, dx * sinY + dz * cosY };
    }
    Vector2 DirToWorld(float lx, float lz) const { return { lx * cosY + lz * sinY, -lx * sinY + lz * cosY }; }
    Vector3 PointToWorld(float lx, float y, float lz) const {
        const Vector2 d = DirToWorld(lx, lz);
        return { center.x + d.x, center.y + y, center.z + d.y };
    }
    // Falling building, cut into sections that bend over one after the other (local axes -> world)
    int     CollapseSections() const { return height < 20.0f ? 2 : (height < 50.0f ? 3 : 4); }
    Matrix  CollapseMatrix(int section) const;
    // Length of street covered by the fall, from the walls
    float   FallLength() const { return std::min(kDM.collapseFallSpread * height, 48.0f); }
    // Is a point under the falling part? pad: extra room around it
    bool    InFallZone(float x, float z, float pad) const;
    void  FallRect(float& len, float& half) const;  // Same zone, from the centre along the fall
    float FallWarning() const;                       // 0 = nothing falls, then up to 1 at the impact
    // Horizontal distance to the walls (0 inside)
    float   DistanceTo(float x, float z) const {
        const Vector2 l = ToLocal(x, z);
        return std::hypot(std::max(0.0f, std::fabs(l.x) - halfW), std::max(0.0f, std::fabs(l.y) - halfD));
    }
};

enum class ExplosivePropKind : uint8_t {
    FuelTanker  = 0,
    GasPump     = 1,
    Transformer = 2
};

enum class ExplosivePropState : uint8_t {
    Intact   = 0,
    Fused    = 1,
    Exploded = 2
};

struct ExplosiveProp {
    int                id          = 0;
    ExplosivePropKind  kind        = ExplosivePropKind::FuelTanker;
    Vector3            pos{ 0, 0, 0 };
    float              radius      = 2.1f;
    float              hp          = 25.0f;
    float              maxHp       = 25.0f;
    ExplosivePropState state       = ExplosivePropState::Intact;
    float              fuseTimer   = 0.0f;
    int                initiatorId = -1;
};

enum class CityLightPropKind : uint8_t {
    StreetLamp = 0,
    NeonBollard = 1,
    RoadSign   = 2,
    Tree       = 3, // Street furniture from here on (no light of its own on the road)
    Blossom    = 4,
    Bench      = 5,
    Vending    = 6,
    Stall      = 7,
    Bin        = 8,
    Palm       = 9,
    Parasol    = 10,
    ParkedCar  = 11,  // Drawn with the models of the traffic
    ParkedVan  = 12,
    Cafe       = 13,
    Scooter    = 14,
    Posters    = 15,
    Hydrant    = 16
};

inline constexpr float kGlowHalf = 600.0f; // Half width of the map of street lights
inline constexpr int kFirstDecorKind = 3;
inline constexpr int kDecorKindCount = 14;

// Construction crane standing on a roof, its wrecking ball hanging over an avenue
struct CityCrane {
    int     id          = 0;
    int     buildingIdx = 0;
    Vector2 plan{ 0, 0 };       // Place of the ball in the plan
    bool    alongU      = false; // Direction of the avenue, in the plan
    Vector3 ball{ 0, 0, 0 };    // Centre of the ball at rest
    Vector3 mast{ 0, 0, 0 };    // Foot of the mast, on the roof
    float   mastH       = 14.0f;
    float   jib         = 30.0f; // From the mast to the cable
};

// Animated advertising screen fixed on a building (local coordinates, falls with it)
struct CityScreen {
    int     buildingIdx = 0;
    Vector3 center{ 0, 0, 0 };
    Vector3 right{ 1, 0, 0 };
    float   halfW = 4.0f;
    float   halfH = 2.5f;
    float   seed  = 0.0f;
    Color   tint{ 0, 238, 255, 255 };
};

struct CityLightProp {
    CityLightPropKind kind    = CityLightPropKind::StreetLamp;
    Vector3           pos{ 0, 0, 0 };
    Vector3           vel{ 0, 0, 0 };
    float             yaw     = 0.0f;
    float             pitch   = 0.0f;
    float             roll    = 0.0f;
    Vector3           angVel{ 0, 0, 0 };
    bool              knocked = false;
    float             life    = 0.0f;
    Color             neonCol{ 0, 230, 255, 255 };
};

enum class CityPadKind : uint8_t {
    Weapon = 0,
    Repair = 1
};

struct CityPad {
    int         id        = 0;
    CityPadKind kind      = CityPadKind::Weapon;
    Vector3     pos{ 0, 0, 0 };
    float       cooldown  = 0.0f; // 0 = ready
    float       maxCd     = 10.0f;
    int         level     = 0;    // -1, 0, +1
    DmWeaponKind weapon   = DmWeaponKind::Rockets; // Weapon pads: what is waiting there
};

struct CityNavNode {
    int              id        = 0;
    Vector3          pos{ 0, 0, 0 };
    float            relY      = 0.0f; // Height above the street level
    int              level     = 0; // -1 tunnel, 0 ground, +1 ring road
    bool             isPlaza   = false;
    bool             isRamp    = false;
    std::vector<int> neighbors;
};

struct CityRamp {
    Vector3 startPos{ 0, 0, 0 }; // Bottom or start end
    Vector3 endPos{ 0, 0, 0 };   // Top or end
    float   halfWidth = 10.0f;
    bool    isJump    = false;   // Broken jump ramp from ring road
};

struct CityArenaSample {
    float   groundY      = 0.0f;
    Vector3 groundNormal{ 0, 1, 0 };
    bool    isUnderRoof  = false;
    bool    inWater      = false; // Fell into a canal
    bool    hitWall      = false;
    Vector3 wallPush{ 0, 0, 0 };
    int     hitBuildingIdx = -1;
};

struct CityArenaValidation {
    uint32_t seed              = 0;
    bool     hasNaN            = false;
    bool     navConnected      = false;
    bool     ringReachable     = false;
    bool     tunnelsReachable  = false;
    int      navNodeCount      = 0;
    int      buildingCount     = 0;
    int      explosiveCount    = 0;
    int      weaponPadCount    = 0;
    int      repairPadCount    = 0;
    int      plazaCount        = 0;
    int      rampCount         = 0;
};

// The streets are first laid out on a flat square plan (u, v), then bent and raised by a smooth
// transformation of their own for each city: physics, AI and meshes all share this single transformation.
class CityArena {
public:
    void BuildCPUOnly(uint32_t seed, DmCity city = DmCity::TestGrid);
    bool BuildGPU(Shader lightingShader); // false: abandoned on the way (bg::Cancel), to be unloaded
    void ApplyShader(Shader lightingShader) const;
    void Unload();
    bool UnloadSome(int buildings); // A part of it at each picture. True once everything is gone
    void ResetDynamicState();

    // O(1) spatial-grid physics & collision query across all 3 vertical levels
    CityArenaSample SampleGroundAndWalls(Vector3 pos, float radius, float prevY, float throughHeight = 0.0f) const; // Buildings lower than throughHeight are ignored
    int  BuildingAt(Vector3 pos, float radius, float maxHeight) const; // Standing or falling, -1 = none
    // Returns true if hit an intact building or arena border/wall/tunnel ceiling before max dist
    bool RaycastLOS(Vector3 from, Vector3 to, float& outHitDist, int& outHitBuildingIdx) const;

    // Plan (u, v, height above the street) <-> world
    Vector3 ToWorld(float u, float v, float relY = 0.0f) const;
    Vector2 ToPlan(float x, float z) const;
    float   TerrainY(float x, float z) const;                  // Height of the street level
    float   RelativeY(Vector3 p) const { return p.y - TerrainY(p.x, p.z); }
    int     LevelAt(Vector3 p) const;                          // -1 tunnel, 0 street, +1 ring road
    Vector3 TerrainNormal(float x, float z) const;
    float   StreetYaw(float u, float v) const;                 // Direction taken by the +v streets
    bool    InsideArena(Vector3 p, float margin = 0.0f) const;
    bool    HasHills() const { return hill_ > 0.0f; }
    std::vector<Vector3> OutlineWorld(float half, float corner, float step) const; // Rounded square of the plan (ring road)
    float   LimitDist(float u, float v) const;                 // Signed distance to the city limit, below 0 inside. It is drawn for each city
    Vector2 LimitNormal(float u, float v) const;               // Its outward direction
    std::vector<Vector4> LimitLoop(float step) const;          // Points of the limit in the plan (x, y) and outward direction (z, w)
    // What lies on the ground at a point of the plan
    enum class Surface : uint8_t { Void, Asphalt, Paving, Plaza, Sand, Grass, Stairs, Dirt };
    Surface SurfaceAt(float u, float v) const;
    Surface BlockSurface(int bx, int bz, float du, float dv) const; // Inside a block, diagonal avenue left aside

    // Height of the surface a body located at pos would rest on
    float GroundHeightAt(Vector3 pos) const;

    // AI navigation over the 3-level road graph
    // Outlines for the maps
    const std::vector<Vector3>& GetRingLine() const                 { return ringLine_; }
    const std::vector<Vector3>& GetLimitLine() const                { return limitLine_; }
    const std::vector<std::vector<Vector3>>& GetCanalLines() const  { return canalLines_; }

    int  NearestNavNode(Vector3 p) const;
    bool FindNavPath(int from, int to, float safeRadius, std::vector<int>& outPath) const;

    // Destruction helpers
    void ApplyBuildingDamage(int buildingIdx, float dmg, int attackerId);
    Vector4 CollapseClip(const CityBuilding& b) const; // Plane (normal, offset) below which a falling building is not drawn: never in a tunnel
    void StartCollapse(int buildingIdx, int attackerId, Vector2 fallDir, int chainDepth, float delay = -1.0f); // Fall chosen by the caller
    void TriggerOvertimeRingCollapse(float safeRadius);
    bool DamageExplosiveProp(int propIdx, float dmg, int attackerId);
    void KnockLightProps(Vector3 pos, float radius, Vector3 impulseVel);

    // Queries
    uint32_t GetSeed() const { return seed_; }
    DmCity   GetCity() const { return city_; }
    bool     IsGpuReady() const { return gpuReady_; }
    Vector3  GetPlazaCenter(int idx) const;
    Vector2  PlazaPlan(int idx) const { return { BlockCenterCoord(plazas_[idx][0]), BlockCenterCoord(plazas_[idx][1]) }; }
    District DistrictOf(int bx, int bz) const { return district_[bx][bz]; }

    std::vector<CityBuilding>&       GetBuildings()       { return buildings_; }
    const std::vector<CityBuilding>& GetBuildings() const { return buildings_; }
    std::vector<ExplosiveProp>&       GetExplosiveProps()       { return explosiveProps_; }
    const std::vector<ExplosiveProp>& GetExplosiveProps() const { return explosiveProps_; }
    std::vector<CityLightProp>&       GetLightProps()       { return lightProps_; }
    const std::vector<CityLightProp>& GetLightProps() const { return lightProps_; }
    std::vector<CityPad>&             GetPads()       { return pads_; }
    const std::vector<CityPad>&       GetPads() const { return pads_; }
    const std::vector<CityCrane>&     GetCranes() const { return cranes_; }
    const std::vector<CityNavNode>&   GetNavNodes() const { return navNodes_; }
    const std::vector<CityRamp>&      GetRamps() const { return ramps_; }

    // GPU models for Renderer
    const gfx::CityMesh& GetGroundModel() const          { return groundModel_; }
    const gfx::CityMesh& GetGroundNeonModel() const      { return groundNeonModel_; }
    const gfx::CityMesh& GetWaterModel() const           { return waterModel_; }
    // simple: same shape with far fewer triangles, for the distance
    const gfx::CityMesh& GetBuildingBodyModel(int idx, bool simple = false) const { return (simple ? bldgBodyFar_ : bldgBody_)[static_cast<size_t>(idx)]; }
    const gfx::CityMesh& GetBuildingNeonModel(int idx, bool simple = false) const { return (simple ? bldgNeonFar_ : bldgNeon_)[static_cast<size_t>(idx)]; }
    const std::vector<CityScreen>& GetScreens() const { return screens_; }
    const Model& GetStreetPropModel(CityLightPropKind k, bool distant = false) const; // distant: simplified copy
    const Model& GetSkyCarModel() const          { return skyCarModel_; }
    const Model& GetCarBitModel(int k) const     { return carBitModels_[k % kCarBitModels]; }
    const Model& GetRuinModel(int k) const       { return ruinModels_[k % kRuinModels]; }
    void         PrepareRuins() const;           // Heaps of the buildings that fell since the last picture
    const Model& GetRuinHeap(int buildingIdx) const { return ruinHeaps_[static_cast<size_t>(buildingIdx)]; }
    float        RuinHeightAt(const CityBuilding& b, float x, float z) const; // Top of the heap for the cars, world height (very low outside)
    enum class Ground : uint8_t { Street, Trench, Water };
    Ground       GroundKindAt(float x, float z) const;
    const Texture2D& GetGlowMap() const          { return glowTex_; }
    Vector2 GetGlowHeights() const               { return { glowLow_, glowRange_ }; }
    const Model& GetPersonModel(int part) const { return personModels_[part]; }
    // Cables hung across the streets, gone with either of their buildings
    struct StreetCable { Vector3 pos; float yaw, pitch, stretch; int a, b, size; Vector3 end[2]; };
    static constexpr int kCableSizes = 12;
    const std::vector<StreetCable>& GetStreetCables() const { return cables_; }
    const Model& GetCableModel(int size, bool lights) const { return cableModels_[lights ? 1 : 0][size]; }
    const Model& GetFloorModel() const           { return floorModel_; } // Broken floor, unit half width and depth
    const Model& GetPropModel(ExplosivePropKind k) const;
    const Model& GetCraneModel(int id) const     { return craneModels_[static_cast<size_t>(id)]; } // Local axes of its building
    const Model& GetBallModel() const            { return ballModel_; }
    const Model& GetTankerModel() const          { return tankerTruckModel_; }

    CityArenaValidation Validate() const;

    // Helpers for coordinates
    static float BlockCenterCoord(int blockIdx);
    static float AvenueCenterCoord(int aveIdx);

private:
    struct SolidAABB {
        float minX, maxX, minY, maxY, minZ, maxZ;
        bool  hidden; // Already part of another mesh (earth under the ramps)
    };
    // Slice of a ramp or of a guardrail in the plan: along dir from o, both ends with their own sides (lat) and heights
    struct SightBlock {
        Vector2 o, dir;
        float   len;
        float   lat0[2], lat1[2], lo[2], hi[2];
        bool    Hit(Vector3 a, Vector3 b, float maxT, float& outT) const; // a, b: plan and height above the street
    };
    enum class Infill : uint8_t { Open, Buildings, Park, Market, Stairs }; // What replaces a stretch of street
    struct PlanSurface { float y = 0.0f, gu = 0.0f, gv = 0.0f; bool roof = false; };
    struct Canal { bool alongU; float c, lo, hi; int join; }; // join: this end (+1 hi, -1 lo) opens into another canal
    // Relief drawn for each city: slope towards the harbour, waves, ripples and a few hills or hollows
    struct Relief {
        float slope = 0.0f, dirX = 0.0f, dirZ = 1.0f, wave = 0.0f, waveL = 112.0f, ripple = 0.0f, rippleL = 82.0f;
        int   peaks = 0;
        float px[3] = {}, pz[3] = {}, ph[3] = {}, ps[3] = {};
    };

    uint32_t                   seed_ = 2077u;
    DmCity                     city_ = DmCity::TestGrid;
    // Transformation of the plan
    bool                       straight_ = true;
    float                      amp1_ = 0.0f, amp2_ = 0.0f, freq1_ = 0.0f, freq2_ = 0.0f, hill_ = 0.0f;
    Relief                     relief_{};
    float                      phase_[4] = {};
    static constexpr int       kEdgeKnots = 28;
    float                      edgeIn_[kEdgeKnots] = {}; // How far the city limit comes in, all around
    float                      bend_[3] = {}, bendPhase_[3] = {};
    Vector2                    shift_{ 0, 0 };
    int                        mapDim_ = 0;
    struct MapCell { float u, v, h; };
    std::vector<MapCell>       map_; // World -> plan and terrain height, every 4 m
    // Street pattern
    Infill                     segU_[8][8] = {}; // Street from crossroads (i, k) to (i + 1, k)
    Infill                     segV_[8][8] = {}; // Street from crossroads (i, k) to (i, k + 1)
    int8_t                     diag_[9][9] = {}; // Diagonal avenue through a block: +1, -1 or none
    int                        plazas_[3][2] = { { 4, 4 }, { 2, 2 }, { 6, 6 } }; // Blocks of the three squares, the first one always in the middle
    District                   district_[9][9] = {};
    std::vector<Canal>         canals_;
    std::vector<Vector3>       ringLine_, limitLine_;
    std::vector<std::vector<Vector3>> canalLines_;

    std::vector<CityBuilding>  buildings_;
    std::vector<ExplosiveProp> explosiveProps_;
    std::vector<CityLightProp> lightProps_;
    std::vector<CityPad>       pads_;
    std::vector<CityNavNode>   navNodes_;
    std::vector<CityCrane>     cranes_;
    std::vector<CityRamp>      ramps_;
    std::vector<SolidAABB>     staticSolids_;
    std::vector<SightBlock>    sight_;   // Drawn shape of the ramps and guardrails: stops the shots and the views, never the cars

    // 2D spatial grid for O(1) building/solid queries
    int                             gridDim_ = 0;
    float                           gridMin_ = -640.0f;
    float                           cellSize_ = 40.0f;
    std::vector<std::vector<int>>   buildingCells_;
    std::vector<std::vector<int>>   staticCells_;
    std::vector<std::vector<int>>   sightCells_;

    // Procedural GPU meshes (optional - empty on BuildCPUOnly)
    bool  gpuReady_ = false;
    gfx::CityMesh groundModel_{};
    gfx::CityMesh groundNeonModel_{};
    gfx::CityMesh waterModel_{};
    std::vector<gfx::CityMesh> bldgBody_; // One per building
    std::vector<gfx::CityMesh> bldgNeon_;
    std::vector<gfx::CityMesh> bldgBodyFar_, bldgNeonFar_;
    std::vector<CityScreen> screens_;
    Model decorModels_[kDecorKindCount]{}, decorFar_[kDecorKindCount]{};
    Model skyCarModel_{};
    Model propTankerModel_{};
    Model propPumpModel_{};
    Model propTransModel_{};
    Model carBitModels_[kCarBitModels]{};
    Model ruinModels_[kRuinModels]{};
    mutable std::vector<Model> ruinHeaps_; // One per building, empty until it falls
    Model floorModel_{};
    Model personModels_[kPersonParts]{};
    Model cableModels_[2][kCableSizes]{};
    std::vector<StreetCable> cables_;
    void  HangStreetCables();
    Texture2D glowTex_{};             // Light of the shops and signs on the streets, height of the ground in alpha
    float     glowLow_ = 0.0f, glowRange_ = 1.0f;
    void  BuildGlowMap(const std::vector<struct GlowSpot>& spots);
    std::vector<Model> craneModels_;
    Model ballModel_{};
    Model tankerTruckModel_{};
    Model lampModel_{};
    Model bollardModel_{};
    Model signModel_{};

    size_t CellIndex(float x, float z) const;
    // Plan geometry
    Vector2 Displace(float u, float v) const;
    void    DrawEdge();
    float   LimitField(float u, float v) const;
    float   HillY(float x, float z) const;
    void    SetupTransform();
    MapCell Lookup(float x, float z) const;
    Vector2 PlanGradientToWorld(float u, float v, float gu, float gv) const;
    bool    IsPlazaBlock(int bx, int bz) const;
    bool    InCanal(float u, float v, float pad = 0.0f) const;
    bool    CanalOverBlock(int bx, int bz, bool* alongU = nullptr) const;
    bool    AddCanal(Canal c);
    bool    JumpGap(float u, float v) const;
    PlanSurface EvalPlanSurface(float u, float v, float prevRel) const;
    void    ClampToRoads(float& u, float& v, float relY, float radius, bool& hit) const;

    void BuildSightBlocks(); // Beside the meshes (city_ground.cpp): what is drawn is what stops the bullets
    void RebuildSpatialGrid();
    void InsertAABBIntoGrid(std::vector<std::vector<int>>& cells, int itemIdx,
                            float minX, float maxX, float minZ, float maxZ) const;
    float EvalRoadSurfaceHeight(float x, float z, float prevY, Vector3& outNormal, bool& outUnderRoof) const;

    // Layout
    void BuildStreetPattern();
    void PlacePlazas(uint32_t& rng);
    void PlaceCanals(uint32_t& rng);
    void PlaceDiagonals(uint32_t& rng);
    void PlaceDistricts();
    void BuildCityLayout();
    void BuildRoadStructures();
    void PlaceBuildings();
    void PlaceStreetFurniture();
    void PlaceCranes();
    void BuildNavGraph();
    bool LotFree(float u, float v) const;
    bool TryPlaceBuilding(CityBuilding b, float u, float v, float cu, float cv, float maxU, float maxV);

    // Meshes (city_ground.cpp)
    void BuildGroundTiles(struct ArenaMeshBuilder& g, struct ArenaMeshBuilder& gn) const;
    void BuildRoadMeshes(struct ArenaMeshBuilder& g, struct ArenaMeshBuilder& gn) const;
    void BuildScenery(struct ArenaMeshBuilder& g, struct ArenaMeshBuilder& gn) const;
    void BuildWater(struct ArenaMeshBuilder& w) const;
    void WarpMesh(struct ArenaMeshBuilder& mb, float maxEdge) const;
};

} // namespace game
