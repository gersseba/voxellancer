#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "equipment/gear.h"
#include "equipment/rocketbay.h"

// A gun on one hardpoint, with its strength already resolved (Mk, crew and so on are the caller's business).
struct WeaponFit {
    // Weapon catalog key; empty leaves the hardpoint without a weapon.
    std::string key;
    float power = 1;
    gear::Mod mod = gear::Mod::None;
    float energyCost = 1;
};

// Everything the combat layer needs to build a ship, as plain values. The campaign translates its own
// ship records into this (see campaign/conquest/conquestloadout.h); test scenarios fill it directly.
struct ShipLoadout {
    // World object definition of the hull (data/worldobjects/ships).
    std::string hull;
    // Room the ship needs around it, shield bubble included, when a formation is laid out.
    float spacing = 60.0f;
    // In hardpoint order (sorted by voxel cell); mounts beyond the list keep the hull's own weapon.
    std::vector<WeaponFit> weapons;
    // Shield catalog key; empty keeps the hull's own shield. The factors scale the catalog values.
    std::string shield;
    float shieldCapacity = 1, shieldRegeneration = 1, shieldDelay = 1;
    // Weapon energy as factors of the hull's authored reserve.
    float energyCapacity = 1, energyRegeneration = 1;
    gear::Mod reactorMod = gear::Mod::None;
    // Varies the reactor mod's random behaviour per ship.
    std::uint32_t reactorSeed = 0;
    std::optional<rockets::Bay> rocketBay;
    // Multiplies the hull's voxel strength (grade and condition).
    float hullStrength = 1;
};
