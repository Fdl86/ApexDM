#pragma once
#include "raylib.h"

#include <functional>

namespace game {

struct ArenaMeshBuilder;

// Things that blow up: same size as their hitbox, clear hazard signs on every side
void BuildFuelTankMesh(ArenaMeshBuilder& g);
void BuildFuelDrumsMesh(ArenaMeshBuilder& g);
void BuildTransformerMesh(ArenaMeshBuilder& g);

// Street life
void BuildCafeMesh(ArenaMeshBuilder& g);
void BuildScooterMesh(ArenaMeshBuilder& g);
void BuildPosterColumnMesh(ArenaMeshBuilder& g);
void BuildHydrantMesh(ArenaMeshBuilder& g);

// Pieces thrown out of an exploding car: 0 bonnet, 1 door, 2 boot lid, 3 bumper, 4 engine, 5-7 torn sheet metal
inline constexpr int kCarBitModels = 8;
void BuildCarBitMesh(int kind, ArenaMeshBuilder& g);

// Broken pieces of building: 0-2 slabs with bare steel bars, 3 column, 4 stair flight
inline constexpr int kRuinModels = 5;
void BuildRuinMesh(int kind, ArenaMeshBuilder& g);
void BuildRuinHeapMesh(float halfW, float halfD, float height, const std::function<float(float, float)>& groundAt, ArenaMeshBuilder& g); // groundAt: from the centre of the building, in its own axes
void BuildBrokenFloorMesh(ArenaMeshBuilder& g); // Floor seen where a building breaks: unit half width and depth, 1 m high

// Pedestrians, in metres, every part hanging from its joint
enum PersonPart { kPersonTorso, kPersonPelvis, kPersonThigh, kPersonShin, kPersonShoe, kPersonUpperArm, kPersonForearm, kPersonHand, kPersonHead,
                  kPersonHairShort, kPersonHairLong, kPersonCap, kPersonCoat, kPersonSkirt, kPersonBag, kPersonUmbrella, kPersonParts };
void BuildPersonMesh(int part, ArenaMeshBuilder& g);

// Cable hung between two facades, along X, "len" long; lights = lanterns (or bulbs) hanging from it instead of the cable itself
void BuildStreetCableMesh(float len, bool lanterns, bool lights, ArenaMeshBuilder& g);

} // namespace game
