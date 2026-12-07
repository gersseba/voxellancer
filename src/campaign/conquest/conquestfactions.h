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
    constexpr FactionId Concord = 10, Marshals = 11, FleetCommand = 12, Aegis = 13, Helios = 14;
    constexpr FactionId Orion = 20, OrionFreight = 21, OrionEscorts = 22;
    constexpr FactionId Deepcore = 30, Haulers = 31, Prospectors = 32;
    constexpr FactionId Crimson = 40, Raiders = 41, Smugglers = 42;
    constexpr FactionId BlackSun = 50, Enforcers = 51, Runners = 52;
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
    const char* hull;       // ship definition used for its fleets on the map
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

// -100..100 between two major factions (sub factions resolve to their major faction).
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
