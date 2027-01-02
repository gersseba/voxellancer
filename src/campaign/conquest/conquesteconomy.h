#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "conquestcrew.h"
#include "equipment/gear.h"
#include "equipment/rocketbay.h"

namespace conquest {

enum class Good : std::uint8_t { Ore, Fuel, Food, Electronics, Medicine, Alloys, Munitions, Luxuries, Contraband };
constexpr std::size_t GoodCount = 9;
// Contraband is the one illegal good; jobs and demands only ever ask for the legal ones.
constexpr std::size_t LegalGoodCount = 8;

struct GoodInfo {
    const char* name;
    std::uint32_t basePrice;
};
const GoodInfo& goodInfo(Good good);

// Per-station trade. Stock drifts back to a target; a high target means the station
// produces the good (cheap), a low one means it needs it (expensive). The world's economy step moves the
// stock (see ConquestWorld::economyStep); `premium` is the extra a base under pressure (blockade, lost
// convoys) charges on everything, and `lawful` bases pay a multiple for contraband.
struct Market {
    std::array<float, GoodCount> stock{};
    std::array<float, GoodCount> target{};
    float premium = 0;
    bool lawful = false;

    static constexpr float MaxStock = 100;
    static constexpr float ContrabandFactor = 3.0f;
    // 2.2x at an empty store, 1x at half full, 0.55x at a full one.
    static float curve(float stock);
    // The price relative to the good's base price, with the premium and the contraband multiple.
    float priceFactor(Good good) const;
    // How far the stock is below what this base usually holds (0 = as usual or better, 1 = empty).
    float shortage(Good good) const;
    std::uint32_t buyPrice(Good good) const;
    std::uint32_t sellPrice(Good good) const;
    unsigned available(Good good) const;
    void add(Good good, unsigned amount);
    bool take(Good good, unsigned amount);
};

// The tiers (Mk) a hull may mount of one kind of gear: it is fitted with `low` and takes up to `high`.
struct TierRange {
    unsigned low = 1, high = 1;
};

struct HullInfo {
    const char* key;   // data/worldobjects/ships definition
    const char* name;
    std::uint32_t faction;      // major faction that builds and sells it
    const char* archetype;      // the class, same as `archetype` in the ship's INI
    std::uint32_t price;
    unsigned cargo;             // cargo voxels of the model
    unsigned hardpoints;        // weapon voxels of the model; any gun fits any of them
    unsigned variant;           // size step within the class of the faction
    float energy;               // energy of the model: its energy generator voxels times the Mk I energy per voxel
    float shield;               // shield rating of the model: its shield generator voxels times the Mk I shield per voxel
    float speed, turn;          // maxSpeed and turnRate of the ship's INI
    unsigned voxels;            // voxels of the model
    TierRange weapon, shieldTier, reactor;
    TierRange thruster;         // thruster tiers: a new hull has the first, the second is its cap
    unsigned shieldVoxels, energyVoxels, engineVoxels;
};
// The roster is read on first use: data/campaign/roster.txt lists the ship keys (a hull's id is its line), the ship's
// INI (`[general]`), its model and the conquest.ini beside them (`[conquest]`, `[loadout]`) give everything else.
std::size_t hullCount();
const HullInfo& hullInfo(std::uint8_t hull);
// Index of the roster hull with this definition key; hullCount() if there is none.
std::uint8_t hullByKey(const std::string& key);
// Hulls a major faction fields, in roster order.
std::vector<std::uint8_t> hullsOfFaction(std::uint32_t major);

// How the weapon energy reserve is tuned: a bigger reserve or a faster recharge. A reactor variant is an
// item of data/equipment/energy.ini ([variant] sections).
struct EnergyTier {
    std::string name;
    float capacity;     // factor on what the ship's energy voxels supply
    float regeneration;
};
std::size_t energyTierCount();
const EnergyTier& energyTier(std::uint8_t tier);

// How a thruster is tuned: more top speed and acceleration, more turning, or both equally.
// An item of data/equipment/thruster.ini ([variant] sections).
struct ThrusterTier {
    std::string name;
    float speed;          // factor on the hull's maxSpeed
    float acceleration;   // factor on its acceleration
    float turn;           // factor on its turnRate
};
std::size_t thrusterTierCount();
const ThrusterTier& thrusterTier(std::uint8_t tier);

// One ship of a fleet. Weapon ids index the weapon catalog (0 = empty) in hardpoint order
// (sorted by voxel cell); the shield id indexes the shield catalog.
// The upgrade tier and the mod of a gun, shield or reactor.
struct Gear {
    std::uint8_t mk = 1;
    std::uint8_t mod = 0;   // gear::Mod
    // Guns take a mod only once their single mod slot is bought; it stays with the gun.
    bool modSlot = false;
    bool operator==(const Gear& other) const { return mk == other.mk && mod == other.mod && modSlot == other.modSlot; }
};

struct OwnedShip {
    std::uint8_t hull = 0;
    std::vector<std::uint8_t> weapons;
    std::uint8_t shield = 0;
    std::uint8_t energy = 0;    // index of an EnergyTier
    std::uint8_t thruster = 0;  // index of a ThrusterTier
    std::vector<Gear> weaponGear;   // parallel to `weapons`; a missing entry is Mk I
    Gear shieldGear, energyGear, thrusterGear;
    // Shield, reactor and thruster voxels can carry parts of different Mk: voxels per Mk (index mk-1). Empty means
    // every voxel carries the part of the gear's Mk; the gear's Mk is the best Mk present.
    std::vector<std::uint16_t> shieldMix, energyMix, thrusterMix;
    float condition = 1.0f;     // 1 = repaired; a routed fleet comes home badly damaged, docking repairs it
    bool playerOwned = false;
    // Everybody aboard, each at a station of their own. The ships of other fleets get theirs from crewedShip();
    // one without any (a stock ship of a scenario) is taken as fully crewed by Regulars.
    std::vector<CrewMember> crew;
    // A bit per station that was destroyed and is not repaired yet; nobody can serve there.
    std::uint32_t stationsLost = 0;
    // Stations kept free for injured people, who return to them from the hold once they and the station are well.
    struct HeldStation {
        std::uint8_t station;
        std::uint32_t seed;
    };
    std::vector<HeldStation> held;
    // The rocket launcher mount (Mk 0 = none) and its rockets in firing order.
    std::uint8_t launcher = 0;
    std::uint8_t launcherMod = 0;   // gear::Mod; like a gun's it needs the mod slot
    bool launcherModSlot = false;
    std::vector<rockets::Stack> rocketStock;

    Gear weaponGearAt(std::size_t slot) const { return slot < weaponGear.size() ? weaponGear[slot] : Gear(); }
    // Keeps weaponGear the same size as weapons.
    void normalize() { weaponGear.resize(weapons.size()); }
};

// What a fight did to one fleet, per ship in the order the fleet was sent in.
struct FleetReport {
    std::vector<bool> alive;
    std::vector<std::vector<rockets::Stack>> rockets;   // the stock left
    std::vector<std::uint32_t> stationsLost;            // a bit per crew station destroyed in this fight
};

// The crew of a ship by role, what its roles do for it, and whether it can leave the hangar.
CrewNeeds crewCount(const OwnedShip& ship);
CrewEffects crewOf(const OwnedShip& ship);
// The flagship is flown by the player; every other player ship needs a hired captain.
bool hasCaptain(const OwnedShip& ship);
// The person at a station, or null.
const CrewMember* memberAt(const OwnedShip& ship, std::size_t station);
bool stationLost(const OwnedShip& ship, std::size_t station);
const OwnedShip::HeldStation* heldStation(const OwnedShip& ship, std::size_t station);
// The first station of the role that is intact, empty and not kept for an injured person.
std::optional<std::size_t> openStation(const OwnedShip& ship, CrewRole role);
// Puts somebody at an empty station of their role.
void board(OwnedShip& ship, CrewMember member, std::size_t station);
// Fills every empty station: the captain has the given rank, the gunners are about as good. The same seed picks the
// same people.
void crewUp(OwnedShip& ship, PilotRank captain, std::uint32_t seed);
// Who flies the ship in a fight when no player does.
PilotRank pilotOf(const OwnedShip& ship);
// Whether the player serves on this ship, and whether every role the hull needs is filled.
bool hasPlayer(const OwnedShip& ship);
bool fullyCrewed(const OwnedShip& ship);
// The roles still missing, e.g. "1 CAPTAIN, 2 GUNNERS"; empty when fully crewed. Stations that wait for an injured
// person do not count as missing.
std::string missingCrew(const OwnedShip& ship);
// Wages of the ship's crew per year.
std::uint32_t wageBill(const OwnedShip& ship);

// The best Mk of weapons, shields or reactors the hull may mount (its tier cap in conquest.ini).
unsigned maxMk(std::uint8_t hull, gear::ModSlot slot);
// Mk I price of a reactor tier and the shop price of any gear.
std::uint32_t energyBasePrice(std::uint8_t tier);
std::uint32_t weaponPriceOf(std::uint8_t weapon, unsigned mk);
// Shields, reactors and thrusters are priced per voxel they serve (gear::priceForVoxels).
constexpr unsigned ReferenceVoxels = 10;   // the size the shop prices in the item files are authored for
std::uint32_t shieldPriceOf(std::uint8_t shield, unsigned mk, unsigned voxels);
std::uint32_t reactorPriceOf(std::uint8_t tier, unsigned mk, unsigned voxels);
std::uint32_t thrusterPriceOf(std::uint8_t tier, unsigned mk, unsigned voxels);
// The voxels a hull's shield, reactor or thruster serves.
unsigned voxelsFor(std::uint8_t hull, gear::ModSlot slot);
// Rocket capacity of the ship with its launcher, the capacity in use, and why a launcher of a Mk cannot be fitted.
unsigned rocketCapacity(const OwnedShip& ship);
unsigned rocketsUsed(const OwnedShip& ship);
std::string whyNotLauncher(const OwnedShip& ship, unsigned mk);
// Why the fitted launcher does not take a mod, or an empty string.
std::string whyNotLauncherMod(const OwnedShip& ship, unsigned mod);
// What the mod slot of a gun or launcher of this price costs: it follows the Mk with the price.
std::uint32_t modSlotPrice(std::uint32_t hostPrice);
// Gives an enemy ship the rocket loadout of its archetype (a launcher and a fixed number of rockets).
void armEnemy(OwnedShip& ship);
// Reactor supply against the draw of guns and shield. Ratio < 1 slows the energy regeneration (never below 0.4).
float powerSupply(const OwnedShip& ship);
float powerLoad(const OwnedShip& ship);
float powerRatio(const OwnedShip& ship);
// The voxels of a shield, reactor or thruster slot at each Mk (index mk-1), the average power one of them
// supplies, and the price of the fitted parts.
using PartMix = std::array<unsigned, gear::MaxMk>;
PartMix partMix(const OwnedShip& ship, gear::ModSlot slot);
void setPartMix(OwnedShip& ship, gear::ModSlot slot, const PartMix& mix);
float partPower(const OwnedShip& ship, gear::ModSlot slot);
std::uint32_t partsValue(const OwnedShip& ship, gear::ModSlot slot);
// Why gear cannot be fitted, or an empty string.
std::string whyNotWeapon(const OwnedShip& ship, std::size_t slot, std::uint8_t weapon, unsigned mk, unsigned mod);
std::string whyNotShield(const OwnedShip& ship, unsigned mk, unsigned mod);
std::string whyNotReactor(const OwnedShip& ship, unsigned mk, unsigned mod);
std::string whyNotThruster(const OwnedShip& ship, unsigned mk);

// A way to fit a hull. The first is the hull's default fit from its conquest.ini, bought with it; the others are
// shared by its class, and fleets pick among them for variation.
struct Loadout {
    const char* name;
    std::vector<const char*> guns;  // weapon keys, repeated over the hardpoints in order
    const char* shield;             // shield key
    std::uint8_t energy;
    std::uint8_t thruster = 0;
};
const std::vector<Loadout>& loadouts(std::uint8_t hull);

// A hull with one of its loadouts (modulo their number); the default is the starter fit.
OwnedShip newShip(std::uint8_t hull, std::size_t loadout = 0);
// How much fleet a player of some renown can lead, in shipPower: a small wing at first, a battleship from the
// fourth rank on.
struct CommandRank { float renown, limit; };
constexpr std::array<CommandRank, 6> CommandRanks{{{0, 6}, {15, 10}, {50, 16}, {130, 28}, {300, 45}, {650, 70}}};
unsigned commandRankOf(float renown);
float commandLimitOf(unsigned rank);

// What a new ship of this hull costs: the hull and the gear it is delivered with.
std::uint32_t newShipPrice(std::uint8_t hull);
// Hull price plus fitted equipment, at the catalog prices.
std::uint32_t shipValue(const OwnedShip& ship);

// Deliver: haul goods the issuer hands over. Bounty: destroy ships of a hostile major faction. Raid: rob or
// destroy convoys (fleets of traders and miners) of a lawful faction. SearchDestroy: wipe out whole criminal
// fleets. Collect: bring goods, bought or looted, to the base that asked for them.
// Blockade: destroy `amount` ships of the major faction `faction` that cut off the base `destination` (pays 2-3x).
// Escort: a convoy bound for the strained or dangerous base `destination` wants company; it is done on docking there.
enum class JobKind : std::uint8_t { Deliver, Bounty, Raid, SearchDestroy, Collect, Blockade, Escort };

struct Job {
    std::uint32_t id = 0;
    JobKind kind = JobKind::Deliver;
    std::uint32_t offeredAt = 0;
    // Deliver/Collect: bring `amount` of `good` to `destination`. Bounty: destroy `amount` ships of the major faction
    // `faction`. Raid: rob or destroy `amount` convoys of it. SearchDestroy: wipe out `amount` fleets of it.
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
