#pragma once

#include <cstddef>
#include <cstdint>

// Upgrade tiers (Mk I-V) and mods for guns, shields and reactors. The numbers follow the
// progression scaling concept: power grows 25% per Mk while the price grows 2.5x.
namespace gear {

constexpr std::uint8_t MaxMk = 5;
// Shops sell up to this Mk; Mk V is only found.
constexpr std::uint8_t MaxSoldMk = 4;

std::uint8_t clampMk(unsigned mk);
// Damage of guns, capacity of shields and reactors.
float power(unsigned mk);
// Energy cost of one shot of a gun.
float gunEnergy(unsigned mk);
// Price of a Mk item, from its Mk I price, rounded to 5.
std::uint32_t price(std::uint32_t base, unsigned mk);

enum class ModSlot : std::uint8_t { Weapon, Reactor, Shield };

// Mods are trade-offs: every one has a condition or a drawback.
enum class Mod : std::uint8_t {
    None,
    Overcharge,      // gun: x2 damage, x1.5 energy, only while the reactor is above half
    Redline,         // gun: x3.5 damage, x3 energy; draining the reactor can break an energy core
    ColdStart,       // gun: +60% damage for 3 s after 8 s idle, -20% until the next pause
    HollowPoint,     // gun: +50% hull damage, nearly no shield damage
    BreakerRound,    // gun: +80% shield damage, -40% hull damage
    HairTrigger,     // gun: +40% rate of fire, +20% energy, wider spread
    CapacitorBank,   // reactor: +50% capacity, -25% regeneration
    SurgeCore,       // reactor: +60% regeneration, every hit taken drains 3% of the reserve
    GamblersCore,    // reactor: +40% capacity and regeneration, random 10 s blackouts
    HardlightShield, // shield: +30% capacity, recharge delay doubled
    SprintShield     // shield: x2 regeneration, -30% capacity
};
constexpr std::size_t ModCount = 12;

struct ModInfo {
    Mod id;
    const char* key;
    const char* name;
    ModSlot slot;
    const char* effect;
    const char* drawback;
    std::uint32_t price;
};
const ModInfo& modInfo(Mod mod);
// 1 = common, 2 = uncommon, 3 = rare. Tier 2 and 3 are sold and fitted at shipyards only.
unsigned modTier(Mod mod);
// Relative stock chance of a mod tier.
unsigned modWeight(unsigned tier);
// False for an id that is not a mod (None counts as valid).
bool validMod(unsigned mod);

// What a gun does for the next shot.
struct ShotModifier {
    float damage = 1, shield = 1, hull = 1, energy = 1, cooldown = 1, scatter = 0;
};
struct ShotState {
    float energyFraction = 1;       // reserve / capacity
    float secondsSinceShot = 1e9f;  // of this gun
    float burstSeconds = -1;        // since the burst began, -1 without one
};
ShotModifier shotModifier(Mod mod, const ShotState& state);

// Chance that Redline breaks an energy core when a shot leaves the reserve (nearly) empty.
constexpr float RedlineBreakChance = 0.35f;
constexpr float RedlineEmptyFraction = 0.02f;
constexpr float ColdStartIdle = 8.0f, ColdStartBurst = 3.0f;

struct ReactorModifier {
    float capacity = 1, regeneration = 1;
    float hitDrain = 0;                 // share of the capacity lost per hit taken
    float blackoutChancePerSecond = 0;  // while the ship is hit or firing
    float blackoutSeconds = 0;
};
ReactorModifier reactorModifier(Mod mod);

struct ShieldModifier {
    float capacity = 1, regeneration = 1, delay = 1;
};
ShieldModifier shieldModifier(Mod mod);

// A repeatable pseudo random number in [0, 1) for the risks of mods: the simulation stays deterministic.
float roll(std::uint32_t seed);

}
