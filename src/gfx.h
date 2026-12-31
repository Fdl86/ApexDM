#pragma once

#include "raylib.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Fast path to the graphics card: compact indexed meshes, parts that cannot be seen left out,
// and one small shader per material instead of a single one for everything. The picture does not change.
namespace game::gfx {

// Savings that do not change the picture. Always on: the measurement (measure.cpp) switches them off to compare
struct Savings {
    bool streetOnce  = true; // The street is laid down first, then computed only where it shows
    bool keepShadows = true; // Shadows of what does not move are kept from one picture to the next
    bool fewReads    = true; // Fewer readings per shadow, spread over several pictures
    bool farProps    = true; // Trees and furniture simplified far away
    bool seenWater   = true; // On a dry street, the mirrored city is only drawn when some water shows
};
inline Savings savings;

// ---- Meshes

struct Vertex { float x, y, z; uint32_t n; float u, v; uint8_t c[4]; }; // Normal on 10 bits per axis

// Triangles kept together: the same place, or the same side of a building
struct Part {
    Vector3  lo{}, hi{};
    uint32_t first = 0, count = 0;
    int      dir   = -1;    // 0..5: flat faces all turned towards +x -x +y -y +z -z. Seen from behind, they are skipped
};

struct Packed { // Computed away from the main thread
    std::vector<Vertex>   v;
    std::vector<uint32_t> idx, depthIdx; // The second one only looks at the positions: far fewer vertices for the shadows
    std::vector<Part>     parts;
    Vector3               lo{}, hi{};
};

enum class Uv { Keep, WallsOnly, None }; // Texture coordinates that the shader never reads are dropped: more vertices are shared

Packed Pack(const std::vector<float>& pos, const std::vector<float>& nor, const std::vector<float>& uv, const std::vector<unsigned char>& col, Uv keep, float cell, bool sides);

struct CityMesh {
    unsigned int      vao = 0, vbo = 0, ibo = 0;
    bool              wide = false;       // 32-bit indices
    uint32_t          depthBase = 0;
    std::vector<Part> parts;
    Vector3           lo{}, hi{};
    size_t            bytes = 0;
    bool Empty() const { return vao == 0; }
};
CityMesh Upload(const Packed& p, bool later = false); // later: Attach is still to be called, on the main thread
void     Attach(CityMesh& m);
void     Free(CityMesh& m);

// Same thing as a raylib model, for the small objects
Model BuildModel(const std::vector<float>& pos, const std::vector<float>& nor, const std::vector<float>& uv, const std::vector<unsigned char>& col, bool leafUvOnly);

// ---- Shaders

enum class Pass { Main, Mirror, Shadow };

// Like LoadShaderFromMemory. From a worker, the picture goes on while the driver compiles
void   StartShader(const char* vs, const char* fs);  // Ahead of time: several at once
Shader LoadShader(const char* vs, const char* fs);

void InitLit(Shader base, const char* vs, const char* fs, std::function<void(Shader)> samplers);
void ShutdownLit();
void SetLit(int loc, const void* value, int type, int count = 1); // Kept, then sent to each shader when it is used
void GetLit(int loc, void* value, int bytes);
void SetLitMatrix(int loc, const Matrix& m);
void FlushBase();                       // Before raylib draws by itself with the main shader
// Family of shaders: 0 = realistic, 1 = standard, 2 = realistic with cel-shading
constexpr int kFamilies = 3;
inline int FamilyOf(bool advanced, bool cel) { return !advanced ? 1 : cel ? 2 : 0; }
void PrepareLit(int family, bool photos); // Compiles the shaders of the materials ahead
void FinishLit();
bool OtherBusy();                                    // PrepareOther is not finished
void ReserveOther(int family);                       // Main thread, before PrepareOther starts: the general shader is used meanwhile
void PrepareOther(int family);                       // Worker with its own access: the shaders of another family, ahead of a change in the options
void SetBinder(std::function<void()> bind);          // Puts the textures of the materials in their places
void WarmShader(unsigned int program, bool shadow = false);               // Worker with its own access: first use of a shader, out of sight
std::string CardName();
void DropScratch();                                  // Same worker, before LeaveContext
void SetFamily(bool advanced, bool cel);
void SetPass(Pass p);
void SetMaterial(float mode, float retro);
void SetDamaged(bool cut);              // Building with holes, or cut into falling sections

// ---- Drawing, with the transformation of raylib

void DrawModel(const Model& m, Vector3 pos, float scale, Color tint);
void DrawModelEx(const Model& m, Vector3 pos, Vector3 axis, float angle, Vector3 scale, Color tint);
void DrawCity(const CityMesh& m, Color tint, bool glowing = false); // glowing: neon tubes, colour only

// ---- Visibility

struct Frustum {
    Vector4 p[5]{};
    void Set(const Matrix& viewProj);
    bool Sphere(Vector3 c, float r) const;
};
// Is a box (axes of the model) inside the view or the shadow map being drawn?
bool BoxInView(const Matrix& mvp, Vector3 lo, Vector3 hi, bool sidesOnly);
Matrix ViewProjection(); // Of raylib, now

// Buildings hidden behind others: the graphics card says so, a few frames later
class Occlusion {
public:
    void Begin(size_t count, Vector3 eye, bool cut); // cut: the camera jumped, everything is drawn again
    bool Visible(size_t i) const { return i >= seen_.size() || seen_[i] != 0; }
    void Skip(size_t i);                             // Out of the view: drawn as soon as it comes back
    void Test(size_t i, const Matrix& mvp, Vector3 lo, Vector3 hi); // Between BeginTests and EndTests
    void BeginTests();
    void EndTests();
    float Margin() const { return margin_; }
    void Shutdown();
private:
    static constexpr int kLag = 4;
    struct Slot { std::vector<unsigned int> q; std::vector<uint8_t> asked; };
    Slot                 slots_[kLag];
    std::vector<uint8_t> seen_;
    std::vector<uint32_t> fresh_; // Frame when the building entered the view
    uint32_t             frame_ = 0;
    Vector3              eye_{};
    float                margin_ = 3.0f;
    unsigned int         vao_ = 0, vbo_ = 0, ibo_ = 0;
};

} // namespace game::gfx
