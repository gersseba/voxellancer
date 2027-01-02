#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "conquestfleet.h"

namespace conquest {

// Regions of the system with rules for every fleet inside, the player's and the AI's alike.
enum class BiomeType : std::uint8_t {
    None, Nebula, AsteroidField, DebrisField, Trojan, Ring, IonStorm, Corona, Anomaly, GravityWell
};
constexpr std::uint8_t BiomeTypeCount = 10;

const char* biomeName(BiomeType type);
// The name in the data files; open_space for None.
const char* biomeKey(BiomeType type);
std::optional<BiomeType> biomeByKey(const std::string& key);

// What a biome does to a fleet inside it. Multipliers are 1 when the biome has no effect.
struct BiomeEffect {
    float speed = 1.0f;         // map speed
    float concealment = 1.0f;   // how far away the fleet or base can be seen (1 = normally)
    float damage = 0.0f;        // hull lost per second (as a share of a ship)
    bool blocksDocking = false;
};

// Large hulls (frigates and above, freighters) are slowed by dense rock; small ones suffer the debris.
bool largeShips(const FleetShips& ships);
bool smallShips(const FleetShips& ships);
BiomeEffect biomeEffect(BiomeType type, const FleetShips& ships);
// Ships damaged by a biome never fall below this health; the map hazard wears fleets down, it does not kill them.
constexpr float BiomeDamageFloor = 0.25f;

}
