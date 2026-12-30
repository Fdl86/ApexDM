#pragma once

#include "city_arena.h"
#include "city_mesh.h"

namespace game {

// Height above the street up to which the windows are modelled (0: all drawn). Set from the level of detail of the city, used by the next city built
inline float facadeDeepTop = 18.0f;
inline float FacadeDetailTop(int cityDetail) { return cityDetail <= 0 ? 0.0f : (cityDetail == 1 ? 8.0f : (cityDetail == 2 ? 12.0f : 18.0f)); }
inline void  SetFacadeDetail(int cityDetail) { facadeDeepTop = FacadeDetailTop(cityDetail); }

// Detailed mesh of one building, in meters around its ground center. Its footprint never leaves the
// collision box at car height: only signs, awnings and balconies stick out, above the cars.
// The arena keeps the signs away from the ring road and the foundations above the tunnels.
// simple: same building without its small parts, for the distance
void BuildCityBuildingMesh(const CityArena& arena, const CityBuilding& b, int index, ArenaMeshBuilder& body, ArenaMeshBuilder& neon,
                           std::vector<CityScreen>& screens, bool simple = false);

// Breakable street furniture (trees, benches, vending machines, food stalls, bins)
void BuildStreetPropMesh(CityLightPropKind kind, ArenaMeshBuilder& g);

// Small flying car seen in the traffic lanes above the avenues
void BuildSkyCarMesh(ArenaMeshBuilder& g);

} // namespace game
