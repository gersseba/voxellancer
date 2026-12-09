#pragma once

#include <cstdint>
#include <vector>

#include <glm/vec3.hpp>

namespace conquest {

using FactionId = std::uint32_t;

constexpr FactionId PlayerFaction = 1;

// Ids of the factions of the campaign. A major faction has sub factions (its police, its
// fleet, its corporations ...) that belong to it for good: they share its relations and the
// player's standing with it.
namespace faction {
    constexpr FactionId Confederation = 10, ConfedPolice = 11, ConfedNavy = 12, ConfedEnergy = 13, ConfedShipyards = 14;
    constexpr FactionId Alliance = 20, AlliancePolice = 21, AllianceNavy = 22, AllianceMining = 23, AllianceTrade = 24;
    constexpr FactionId Outlaws = 30, Raiders = 31, Pirates = 32, Rebels = 33, Smugglers = 34;
}

enum class Alignment { Player, Lawful, Neutral, Criminal };

// What a sub faction's fleets do on the map.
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
glm::vec3 factionColor(FactionId id);
Role factionRole(FactionId id);

// -100..100 between two major factions (sub factions resolve to their major faction unless
// a pair of sub factions has a relation of its own, like the pirates and the rebels).
// A faction is friends with itself; the player and unowned things are neutral to everybody:
// the player's standing is tracked separately.
float factionRelation(FactionId a, FactionId b);

enum class Stance { Hostile, Unfriendly, Neutral, Friendly, Allied };
constexpr float HostileBelow = -40.0f;
Stance stanceOf(float value);
const char* stanceName(Stance stance);
inline bool hostileValue(float value) { return value <= HostileBelow; }

// The player's standing with each major faction starts here.
float startingStanding(FactionId major);

}
