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
    std::uint8_t mk = 1;   // for its looks; the factors below are what the tier does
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
    // Shield item key (data/equipment/shields); empty keeps the hull's own shield. Capacity, regeneration per
    // second and recharge delay in seconds replace the item's own values when the capacity is above 0.
    std::string shield;
    float shieldCapacity = 0, shieldRegeneration = 0, shieldDelay = 0;
    // The weapon energy reserve and its regeneration per second; 0 keeps the hull's own (weaponEnergyCapacity
    // and weaponEnergyRegeneration of its INI, which only legacy hulls have).
    float energyCapacity = 0, energyRegeneration = 0;
    // Thrust of the hull's engines as factors on its authored top speed and acceleration, and on its turning.
    float thrusterSpeed = 1, thrusterAcceleration = 1, thrusterTurn = 1;
    // Tiers of the shield and the thrusters, for their looks.
    std::uint8_t shieldMk = 1, thrusterMk = 1;
    gear::Mod reactorMod = gear::Mod::None;
    // Varies the reactor mod's random behaviour per ship.
    std::uint32_t reactorSeed = 0;
    std::optional<rockets::Bay> rocketBay;
    // Multiplies the hull's voxel strength (grade and condition).
    float hullStrength = 1;
};
