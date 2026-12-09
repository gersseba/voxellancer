#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "conquestcrew.h"
#include "equipment/gear.h"
#include "equipment/rocketbay.h"

namespace conquest {

enum class Good : std::uint8_t { Ore, Fuel, Food, Electronics, Medicine };
constexpr std::size_t GoodCount = 5;

struct GoodInfo {
    const char* name;
    std::uint32_t basePrice;
};
const GoodInfo& goodInfo(Good good);

// Per-station trade. Stock drifts back to a target; a high target means the station
// produces the good (cheap), a low one means it needs it (expensive).
struct Market {
    std::array<float, GoodCount> stock{};
    std::array<float, GoodCount> target{};

    static constexpr float MaxStock = 100;
    std::uint32_t buyPrice(Good good) const;
    std::uint32_t sellPrice(Good good) const;
    unsigned available(Good good) const;
    void add(Good good, unsigned amount);
    bool take(Good good, unsigned amount);
    void relax();
};

struct HullInfo {
    const char* key;   // data/worldobjects/ships definition
    const char* name;
    std::uint32_t faction;      // major faction that builds and sells it
    const char* archetype;      // same as `archetype` in the ship's INI
    std::uint32_t price;
    unsigned cargo;
    unsigned hardpoints;        // same as the hardpoint groups of the ship's INI
};
// The roster: the ten ships of each major faction, the Confederation fighter first.
constexpr std::size_t HullCount = 30;
const HullInfo& hullInfo(std::uint8_t hull);
// Index of the roster hull with this definition key; HullCount if there is none.
std::uint8_t hullByKey(const std::string& key);
// Hulls built by a major faction, in roster order.
std::vector<std::uint8_t> hullsOfFaction(std::uint32_t major);

// How the weapon energy reserve is tuned: a bigger reserve or a faster recharge.
struct EnergyTier {
    const char* name;
    float capacity;     // factor on the ship's weaponEnergyCapacity
    float regeneration; // factor on weaponEnergyRegeneration
};
constexpr std::size_t EnergyTierCount = 3;
const EnergyTier& energyTier(std::uint8_t tier);

// One ship of a fleet. Weapon ids index the weapon catalog (0 = empty) in hardpoint order
// (sorted by voxel cell); the shield id indexes the shield catalog.
// The upgrade tier and the mod of a gun, shield or reactor.
struct Gear {
    std::uint8_t mk = 1;
    std::uint8_t mod = 0;   // gear::Mod
    bool operator==(const Gear& other) const { return mk == other.mk && mod == other.mod; }
};

struct OwnedShip {
    std::uint8_t hull = 0;
    std::vector<std::uint8_t> weapons;
    std::uint8_t shield = 0;
    std::uint8_t energy = 0;    // index of an EnergyTier
    std::vector<Gear> weaponGear;   // parallel to `weapons`; a missing entry is Mk I
    Gear shieldGear, energyGear;
    std::uint8_t grade = 1;     // refit grade of the hull, 1..MaxGrade
    // The player's ships carry hired crew; the ships of other fleets are taken as fully crewed.
    bool playerOwned = false;
    std::vector<CrewMember> crew;
    // The rocket launcher mount (Mk 0 = none) and its rockets in firing order.
    std::uint8_t launcher = 0;
    std::vector<rockets::Stack> rocketStock;

    Gear weaponGearAt(std::size_t slot) const { return slot < weaponGear.size() ? weaponGear[slot] : Gear(); }
    // Keeps weaponGear the same size as weapons.
    void normalize() { weaponGear.resize(weapons.size()); }
};

// The crew of a ship by role, what its roles do for it, and whether it can leave the hangar.
CrewNeeds crewCount(const OwnedShip& ship);
CrewEffects crewOf(const OwnedShip& ship);
// The flagship is flown by the player; every other player ship needs a hired captain.
bool hasCaptain(const OwnedShip& ship);
// Wages of the ship's crew per year.
std::uint32_t wageBill(const OwnedShip& ship);

constexpr std::uint8_t MaxGrade = 4;
// Mk limit of the gear a hull of this grade carries.
std::uint8_t maxMk(std::uint8_t grade);
// Weapon size class 1 (small) or 2 (medium) and the largest class a hull mounts.
unsigned weaponClass(std::uint8_t weapon);
unsigned mountClass(std::uint8_t hull);
// Mk I price of a reactor tier, the shop price of any gear, the price to refit to the next grade.
std::uint32_t energyBasePrice(std::uint8_t tier);
std::uint32_t weaponPriceOf(std::uint8_t weapon, unsigned mk);
std::uint32_t shieldPriceOf(std::uint8_t shield, unsigned mk);
std::uint32_t reactorPriceOf(std::uint8_t tier, unsigned mk);
std::uint32_t refitPrice(std::uint8_t hull, std::uint8_t grade);
// Rocket capacity of the ship with its launcher, the capacity in use, and why a launcher of a Mk cannot be fitted.
unsigned rocketCapacity(const OwnedShip& ship);
unsigned rocketsUsed(const OwnedShip& ship);
std::string whyNotLauncher(const OwnedShip& ship, unsigned mk);
// Gives an enemy ship the rocket loadout of its archetype (a launcher and a fixed number of rockets).
void armEnemy(OwnedShip& ship);
// Reactor supply against the draw of guns and shield. Ratio < 1 slows the energy regeneration (never below 0.4).
float powerSupply(const OwnedShip& ship);
float powerLoad(const OwnedShip& ship);
float powerRatio(const OwnedShip& ship);
// Why gear cannot be fitted, or an empty string.
std::string whyNotWeapon(const OwnedShip& ship, std::size_t slot, std::uint8_t weapon, unsigned mk, unsigned mod);
std::string whyNotShield(const OwnedShip& ship, unsigned mk, unsigned mod);
std::string whyNotReactor(const OwnedShip& ship, unsigned mk, unsigned mod);

// A default way to fit a hull. Every archetype has several, the first being the plain
// starter fit; fleets pick among them for variation.
struct Loadout {
    const char* name;
    std::vector<const char*> guns;  // weapon keys, repeated over the hardpoints in order
    const char* shield;             // shield key
    std::uint8_t energy;
};
const std::vector<Loadout>& loadouts(std::uint8_t hull);

// A hull with one of its loadouts (modulo their number); the default is the starter fit.
OwnedShip newShip(std::uint8_t hull, std::size_t loadout = 0);
// Hull price plus fitted equipment, at the catalog prices.
std::uint32_t shipValue(const OwnedShip& ship);

enum class JobKind : std::uint8_t { Deliver, Bounty };

struct Job {
    std::uint32_t id = 0;
    JobKind kind = JobKind::Deliver;
    std::uint32_t offeredAt = 0;
    // Deliver: bring `amount` of `good` to `destination`. Bounty: destroy `amount` ships of the major faction `faction`.
    Good good = Good::Ore;
    unsigned amount = 0;
    std::uint32_t destination = 0;
    std::uint32_t faction = 0;
    // Who offers the job: its faction thinks better of the player for finishing it.
    std::uint32_t issuer = 0;
    std::uint32_t reward = 0;
    bool accepted = false;
    unsigned progress = 0;
};

}
