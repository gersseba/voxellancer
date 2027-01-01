#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// Why a ship is out of the fight and becomes a wreck.
enum class DefeatCause : std::uint8_t {
    None,
    Hull,       // too many of its voxels are gone
    Captain,    // nobody is left to fly and fire a small ship
    Gunners,    // a large ship lost everyone who can fire
    Guns,       // its last gun is gone
    Energy      // its last energy generator is gone
};
constexpr std::array<const char*, 6> DefeatCauseNames{
    "none", "hull", "captain", "gunners", "guns", "energy"};
constexpr std::size_t DefeatCauseCount = DefeatCauseNames.size();
