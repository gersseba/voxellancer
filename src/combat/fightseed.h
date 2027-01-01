#pragma once

#include <cstdint>
#include <random>

// Every fight has one seed that decides all of its AI randomness, so a fight can be played again with the same
// seed and two fights with different seeds play out differently.
namespace combat {

// What a random stream is used for. Separate streams keep an extra roll in one place from changing the others.
enum class SeedStream : std::uint32_t { Placement = 1, Flight = 2, Shooting = 3, Fleet = 4 };

// The seed of one ship's stream in a fight. `ship` is its place in the fight's setup.
std::uint64_t streamSeed(std::uint64_t fightSeed, SeedStream stream, std::uint32_t ship);
std::mt19937 streamGenerator(std::uint64_t fightSeed, SeedStream stream, std::uint32_t ship);
// Uniform in [from, to), the same on every platform (the standard distributions are not).
float uniform(std::mt19937& random, float from, float to);

// The seed for a fight that was not given one: VL_FIGHT_SEED when it is set, otherwise a fresh one, which is logged.
std::uint64_t newFightSeed();

}
