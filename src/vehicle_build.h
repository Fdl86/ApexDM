#pragma once

#include "car_look.h"
#include "vehicles.h"

namespace game {

// Pure mesh sculpting: no drawing, no game state. All sizes in metres, nose = +Z, up = +Y, left = +X
void BuildCarModels(VehicleModelSet& out, DmArchetype arch, const CarLook& look);

// Same order as the table of unlocks (profile.cpp)
enum class CarAccessory : int { None = 0, Duck, UnicornHorn, Moustache, Pans, WindUpKey, Toilet, Flamingo, Gnome, SharkFin, BunnyEars, Toaster, Propeller, Crown };
void BuildAccessoryModels(WeaponModelSet& out); // accessories.cpp
void BuildWeaponModels(WeaponModelSet& out);
void BuildTrafficModels(Model& sedan, Model& van, Model& droneBody, Model& droneGlow, Model& convoyTruck);

} // namespace game
