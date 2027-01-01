#include "fightseed.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace combat {

namespace {
    // splitmix64: neighbouring seeds give unrelated values.
    std::uint64_t mix(std::uint64_t value) {
        value += 0x9e3779b97f4a7c15ull;
        value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
        value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
        return value ^ (value >> 31);
    }
}

std::uint64_t streamSeed(std::uint64_t fightSeed, SeedStream stream, std::uint32_t ship) {
    return mix(mix(fightSeed) ^ (static_cast<std::uint64_t>(stream) << 32 | ship));
}

std::mt19937 streamGenerator(std::uint64_t fightSeed, SeedStream stream, std::uint32_t ship) {
    return std::mt19937(static_cast<std::uint32_t>(streamSeed(fightSeed, stream, ship)));
}

float uniform(std::mt19937& random, float from, float to) {
    return from + (to - from) * (static_cast<float>(random() >> 8) / 16777216.0f);
}

std::uint64_t newFightSeed() {
    if (const char* configured = std::getenv("VL_FIGHT_SEED")) {
        std::size_t length = 0;
        const std::string text(configured);
        try {
            const auto seed = std::stoull(text, &length);
            if (length == text.size()) return seed;
        } catch (const std::logic_error&) {}
        throw std::invalid_argument("VL_FIGHT_SEED must be an unsigned number, not '" + text + "'.");
    }
    std::random_device device;
    const std::uint64_t seed = device();
    std::clog << "Fight seed " << seed << " (VL_FIGHT_SEED=" << seed << " repeats it)" << std::endl;
    return seed;
}

}
