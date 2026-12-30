#pragma once

#include "car_look.h"
#include "vehicles.h"

namespace game {

// Pure mesh sculpting: no drawing, no game state. All sizes in metres, nose = +Z, up = +Y, left = +X
void BuildCarModels(VehicleModelSet& out, DmArchetype arch, const CarLook& look);
void BuildWeaponModels(WeaponModelSet& out);
void BuildTrafficModels(Model& sedan, Model& van, Model& droneBody, Model& droneGlow, Model& convoyTruck);

} // namespace game
