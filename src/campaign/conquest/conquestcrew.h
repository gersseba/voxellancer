#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace conquest {

// Crew of the player's ships. Every ship but the flagship (flown by the player) needs a captain;
// larger hulls need more roles. A missing role is not a lock, it weakens the ship (see crewEffects).
enum class CrewRole : std::uint8_t { Captain, Gunner, Engineer, Navigator, Tactician };
constexpr std::size_t CrewRoleCount = 5;
const char* roleName(CrewRole role);

struct CrewMember {
    std::uint8_t role = 0;      // CrewRole
    std::uint32_t seed = 0;     // names the person; offers at the bar are made from seeds
    bool operator==(const CrewMember& other) const { return role == other.role && seed == other.seed; }
};

// The player is a crew member too: a captain with seed 0 who costs no wage and no cargo space. The ship the
// player serves on is the one the player flies.
constexpr std::uint32_t PlayerSeed = 0;
inline bool isPlayer(const CrewMember& member) { return member.seed == PlayerSeed; }
inline CrewMember playerMember() { return {static_cast<std::uint8_t>(CrewRole::Captain), PlayerSeed}; }

using CrewNeeds = std::array<unsigned, CrewRoleCount>;
// The crew a hull of this archetype needs, by role.
CrewNeeds crewRequired(const std::string& archetype);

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
