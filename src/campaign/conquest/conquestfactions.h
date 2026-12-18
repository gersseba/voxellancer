#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/vec3.hpp>

namespace conquest {

using FactionId = std::uint32_t;

constexpr FactionId PlayerFaction = 1;

// Ids of the factions of the campaign. A major faction has sub factions (its police, its
// fleet, its corporations ...) that belong to it for good: they share its relations and the
// player's standing with it.
namespace faction {
    // Good: nation-like, can trade, make peace and wage war on each other.
    constexpr FactionId Federation = 10, FederationPolice = 11, FederationNavy = 12, FederationEnergy = 13, FederationShipyards = 14;
    constexpr FactionId Alliance = 20, AlliancePolice = 21, AllianceNavy = 22, AllianceMining = 23, AllianceTrade = 24;
    constexpr FactionId Union = 60, UnionWardens = 61, UnionFleet = 62, UnionInstitute = 63;
    constexpr FactionId Kingdom = 70, KingdomGuard = 71, KingdomFleet = 72, KingdomFoundries = 73;
    // Neutral: never at war with a good faction, always hostile to the evil ones.
    constexpr FactionId TradeFederation = 40, TradeGuard = 41, TradeFleet = 42;
    constexpr FactionId BountyHunters = 50, HunterFleet = 51;
    // Evil: Rogues (bandits, raiders and smugglers), the Syndicate and the alien Ashen.
    constexpr FactionId Rogues = 30, Raiders = 31, Pirates = 32, Smugglers = 34;
    constexpr FactionId Syndicate = 80, Rebels = 33, SyndicateCouriers = 81;
    constexpr FactionId Ashen = 90, AshenSwarm = 91;
    constexpr FactionId Outlaws = Rogues;
}

enum class Alignment { Player, Good, Neutral, Evil };

enum class Role {
    None,
    Police,     // guards the bases of its faction
    Military,   // marches between planets, defends allies, raids enemies
    Trader,     // hauls cargo between trading stations (also corporate convoys)
    Miner,      // shuttles between asteroid belts and stations
    Raider,     // lurks at belts and ambushes whoever is hostile to it
    Smuggler,   // runs between secret bases and other stations
    Enforcer    // criminal counterpart of the police
};

struct FactionInfo {
    FactionId id;
    FactionId parent;       // 0 for a major faction
    const char* name;
    Alignment alignment;
    Role role;              // Role::None for major factions
    glm::vec3 color;
    const char* hull;       // roster ship (never `legacy`) that stands for its fleets on the map
};

const std::vector<FactionInfo>& allFactions();
// Null for 0 (unowned) and unknown ids.
const FactionInfo* factionInfo(FactionId id);
// The major faction an id belongs to; a major faction and the player are their own.
FactionId majorFaction(FactionId id);
// Every major faction except the player, in display order.
std::vector<FactionId> majorFactions();
std::vector<FactionId> subFactions(FactionId major);
const char* factionName(FactionId id);
// The faction whose lower-case name with underscores for spaces is `key` ("federation"); 0 if none.
FactionId factionByKey(const std::string& key);
// Good and neutral factions keep law and trade; evil ones live off crime.
bool lawAbiding(FactionId id);
bool isGood(FactionId id);
bool isEvil(FactionId id);
glm::vec3 factionColor(FactionId id);
Role factionRole(FactionId id);

// -100..100 between two major factions (sub factions resolve to their major faction unless
// a pair of sub factions has a relation of its own).
// Fixed rules: good and evil, and neutral and evil, are always hostile; neutral factions
// are friendly to everybody lawful and never at war with them; the Ashen are at war with
// every other faction. Only good pairs and the Rogues and Syndicate have a relation that moves
// (see ConquestWorld::relation); fixedRelation tells whether a pair's relation is locked.
// A faction is friends with itself; the player and unowned things are neutral to everybody:
// the player's standing is tracked separately.
float factionRelation(FactionId a, FactionId b);
// True when the pair's relation never changes (neutral, evil-versus-good and Ashen pairs).
bool fixedRelation(FactionId a, FactionId b);

enum class Stance { Hostile, Unfriendly, Neutral, Friendly, Allied };
constexpr float HostileBelow = -40.0f;
Stance stanceOf(float value);
const char* stanceName(Stance stance);
inline bool hostileValue(float value) { return value <= HostileBelow; }

// The player's standing with each major faction starts here.
float startingStanding(FactionId major);

}
