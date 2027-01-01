#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "ai/doctrine.h"
#include "worldobject/crewrole.h"

namespace conquest {

// Crew of the player's ships. Every ship but the flagship (flown by the player) needs a captain;
// larger hulls need more roles. A missing role is not a lock, it weakens the ship (see crewEffects).
// Each place is a crew voxel of the hull, see worldobject/crewrole.h.
using ::CrewRole;
using ::CrewRoleCount;
const char* roleName(CrewRole role);

constexpr std::uint8_t NoStation = 0xff;

struct CrewMember {
    std::uint8_t role = 0;      // CrewRole
    std::uint32_t seed = 0;     // names the person; offers at the bar are made from seeds
    // How good they are at the helm (captains) or the guns (gunners).
    PilotRank rank = PilotRank::Regular;
    // The station of the ship they serve at, numbered as in stationBefore(); NoStation in the hold.
    std::uint8_t station = NoStation;
    float injury = 0;           // seconds until an injured person is fit for duty again
    bool fit() const { return injury <= 0; }
    bool operator==(const CrewMember& other) const {
        return role == other.role && seed == other.seed && rank == other.rank && station == other.station && injury == other.injury;
    }
};
// Real time an injury takes to heal.
constexpr float InjurySeconds = 300.0f;

// The player is a crew member too: a captain with seed 0 who costs no wage and no cargo space. The ship the
// player serves on is the one the player flies.
constexpr std::uint32_t PlayerSeed = 0;
inline bool isPlayer(const CrewMember& member) { return member.seed == PlayerSeed; }
inline CrewMember playerMember() { return {static_cast<std::uint8_t>(CrewRole::Captain), PlayerSeed, PilotRank::Regular, 0}; }

using CrewNeeds = std::array<unsigned, CrewRoleCount>;
// The crew a hull of this archetype needs, by role.
CrewNeeds crewRequired(const std::string& archetype);
// The stations of such a hull: how many, the role of each (they are numbered by role) and the first one of a role.
std::size_t stationCount(const std::string& archetype);
CrewRole stationRole(const std::string& archetype, std::size_t station);
std::size_t firstStation(const std::string& archetype, CrewRole role);

// Wage per game hour (the scaling concept) and per year (the calendar's payment period).
// Captains of larger hulls earn more; the wage of a member waiting without a ship is the base wage.
std::uint32_t hourlyWage(CrewRole role, const std::string& archetype);
std::uint32_t yearlyWage(CrewRole role, const std::string& archetype);
// What hiring costs: four hours of the base wage.
std::uint32_t signingFee(CrewRole role);
// Terms differ by person (derived from the seed): some ask little up front but a lot over time.
enum class Terms : std::uint8_t { Standard, CheapHire, Loyal };
Terms termsOf(std::uint32_t seed);
const char* termsName(Terms terms);
std::uint32_t signingFee(const CrewMember& member);
std::uint32_t hourlyWage(const CrewMember& member, const std::string& archetype);
std::uint32_t yearlyWage(const CrewMember& member, const std::string& archetype);
std::string crewName(std::uint32_t seed);
// The rank somebody starts with; it follows from the seed. Aces are not for hire. Fee and wage of captains and
// gunners follow the rank.
PilotRank startingRank(std::uint32_t seed);
CrewMember recruit(CrewRole role, std::uint32_t seed);
// The role as shown to the player: captains and gunners carry their rank, e.g. "VETERAN CAPTAIN".
std::string memberTitle(const CrewMember& member);

// What a crew does to its ship, as factors on the ship's values (1 = fully crewed).
struct CrewEffects {
    float gunnery = 1;      // damage of the guns
    float energy = 1;       // regeneration of the weapon reserve
    float shield = 1;       // shield recharge
    float mapSpeed = 1;     // speed on the map
    bool tactician = false;
};
// `have` counts the crew by role. Missing roles scale the factors by their missing share.
CrewEffects crewEffects(const std::string& archetype, const CrewNeeds& have);

}
