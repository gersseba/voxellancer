#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "combat/combatenvironment.h"
#include "conquestbiome.h"

namespace conquest {

class ConquestWorld;

// The environment of a fight in a biome as data/campaign/biomes.ini describes it, without any bodies. `look` picks
// one of its palettes, `depth` is how far inside the fight is: 0 at the rim of the biome, 1 from half way in.
CombatEnvironment biomeEnvironment(BiomeType type, std::uint8_t look = 0, float depth = 1.0f);
// The cloud colours of a biome, dark to bright; the map paints its clouds with the same.
const std::array<glm::vec3, 3>& biomePalette(BiomeType type, std::uint8_t look);
// A fight at a place of the map: the biome there, and the sun and the planets, moons and stations that are near
// enough to be seen, in the directions they have on the map. `seed` decides everything left to chance.
CombatEnvironment environmentAt(const ConquestWorld& world, glm::vec2 position, std::uint64_t seed);
// The same at the heart of the first biome of a kind in a new campaign, for the `biome-<key>` scenarios.
// Throws std::invalid_argument for a key that is not one of biomeKey().
CombatEnvironment showcaseEnvironment(const std::string& biomeKey);

// The byte form for the combat process and the players. Decoding throws std::runtime_error for anything a client
// could not draw.
std::vector<std::uint8_t> encodeEnvironment(const CombatEnvironment& environment);
CombatEnvironment decodeEnvironment(const std::vector<std::uint8_t>& bytes);

}
