#pragma once

#include <cstddef>
#include <cstdint>

// Upgrade tiers (Mk I-VI) and mods for guns, shields and reactors. Every tier value is a function
// of the Mk I base (doc/11_equipment_scaling_concept.md); data/campaign/equipment.ini holds the
// growth per tier. Gun damage grows slightly faster than gun energy; rocket cost faster than rocket damage.
namespace gear {

constexpr std::uint8_t MaxMk = 6;
// Shops sell up to this Mk. Military bases sell the next one to trusted customers; Mk VI is only found.
constexpr std::uint8_t MaxSoldMk = 4;

// Growth per tier step of each scaled quantity (a factor, 1 = flat).
struct Curves {
    float gunDamage = 1.30f, gunEnergy = 1.22f;
    float rocketDamage = 1.25f, rocketRange = 1.03f, rocketHoming = 1.04f, rocketCost = 1.35f;
    // Growth per Mk of capacity and regeneration (data/equipment/shield.ini and energy.ini), and of the thrust
    // (speed, acceleration, turning) of a thruster (thruster.ini).
    float shieldGrowth = 1.18f, energyGrowth = 1.18f, thruster = 1.06f;
    float price = 2.0f;
    // What one special voxel supplies at Mk I: shield points and their regeneration per second, energy and its
    // regeneration per second, cargo units.
    float shieldPerVoxel = 20.0f, shieldRegenPerVoxel = 2.0f;
    float energyPerVoxel = 20.0f, energyRegenPerVoxel = 8.0f;
    // A reactor beyond `energyBulkFrom` voxels recharges slower per voxel: by (from / voxels) ^ energyBulkLoss.
    float energyBulkFrom = 25.0f, energyBulkLoss = 0.7f;
    float cargoPerVoxel = 1.0f;
    // Shields, reactors and thrusters are priced per voxel they serve: the shop price of an item (authored for a
    // ship of ten such voxels) is multiplied by voxels * voxelPrice.
    float voxelPrice = 0.1f;
};
const Curves& curves();
// Replaces the curves (equipment.ini is read once, at the first use).
void setCurves(const Curves& curves);

std::uint8_t clampMk(unsigned mk);
// Capacity and regeneration of shields and of reactors.
float shieldPower(unsigned mk);
float reactorPower(unsigned mk);
// Thrust of a thruster of a Mk, on top of the hull's own handling.
float thrusterPower(unsigned mk);
// Price of an item of a Mk serving `voxels` voxels.
std::uint32_t priceForVoxels(std::uint32_t base, unsigned mk, unsigned voxels);
// Damage and energy cost of one shot of a gun.
float gunDamage(unsigned mk);
float gunEnergy(unsigned mk);
// Rocket scaling by launcher Mk: warhead damage, range, homing (turn rate and seeker cone), and cost per rocket.
float rocketDamage(unsigned mk);
float rocketRange(unsigned mk);
float rocketHoming(unsigned mk);
float rocketCost(unsigned mk);
// How a tier looks: its shots, flashes and exhaust grow a little and its mounts glow brighter, while the colour keeps
// telling the kind of weapon. From AccentMk on they also pulse. Presentation only: nothing here touches the combat.
constexpr std::uint8_t AccentMk = 5;
float tierSize(unsigned mk);
float tierGlow(unsigned mk);
// Price of a Mk item, from its Mk I price, rounded to 5.
std::uint32_t price(std::uint32_t base, unsigned mk);

enum class ModSlot : std::uint8_t { Weapon, Reactor, Shield, Thruster, Launcher };   // no mod fits a thruster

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
    SprintShield,    // shield: x2 regeneration, -30% capacity
    // Saved games hold the ids: only append.
    FieldShunt,      // gun: without the energy for a shot the shield pays for it, at 1.5 points per energy
    LongBurn,        // gun: x0.6 damage at the muzzle, rising to x1.5 at maximum range
    FlashBurn,       // gun: x1.5 damage at the muzzle, falling to x0.6 at maximum range
    Painter,         // gun: marks the voxels it hits; guns with this mod deal x1.5 to marked voxels, x0.8 to others
    Corrosive,       // gun: -50% shield damage, hit voxels take another 60% of the damage over 4 s
    BurrowFuse,      // launcher: rockets blow up inside the hull, and do nothing to shields
    IonWarhead,      // launcher: rockets drain weapon energy instead of damaging the hull
    DriveScrambler,  // launcher: rockets cut the engines for up to 3 s instead of damaging the hull
    GunSeeker,       // launcher: homing rockets steer for the nearest gun, -25% damage
    ReactorSeeker,   // ... energy generator
    ShieldSeeker,    // ... shield generator
    DriveSeeker      // ... thruster
};
constexpr std::size_t ModCount = 24;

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
// The lowest Mk of gear that takes a mod: III for common and uncommon ones, V for rare ones.
unsigned modMinMk(Mod mod);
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

// Shield points the Field Shunt takes for one missing energy.
constexpr float ShuntShieldPerEnergy = 1.5f;
// Damage factor of a shot that flew `fraction` (0..1) of its range.
float rangeDamage(Mod mod, float fraction);
// Painter: how long a mark lasts, and the factor on marked voxels on top of the mod's own hull factor.
constexpr float PaintSeconds = 6.0f, PaintBase = 0.8f, PaintBonus = 1.5f / PaintBase;
// Corrosive: the share of the damage dealt that follows, and the seconds it takes.
constexpr float CorrosionShare = 0.6f, CorrosionSeconds = 4.0f;

// What a launcher's mod does to its rockets.
constexpr float BurrowDepth = 4.0f;     // cells
constexpr float SeekerDamage = 0.75f;
inline bool seeksModule(Mod mod) {
    return mod == Mod::GunSeeker || mod == Mod::ReactorSeeker || mod == Mod::ShieldSeeker || mod == Mod::DriveSeeker;
}
inline bool disrupts(Mod mod) { return mod == Mod::IonWarhead || mod == Mod::DriveScrambler; }
// The weapon energy an ion warhead drains. It grows with the root of the warhead's damage, so small
// rockets are of use and big ones do not empty a battleship.
float disruption(float warheadDamage);
// Seconds a hull of some voxels is without engines; afterwards it is immune for a while, so nobody is held forever.
float scrambleSeconds(float disruption, std::size_t voxels);
constexpr float ScrambleImmunity = 6.0f;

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
