#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

// The class of a hull as its ini names it (general.archetype). It decides how the AI flies the ship.
enum class ShipClass : std::uint8_t {
    Fighter, HeavyFighter, Bomber, Gunship, Corvette, Battleship, Courier, Freighter, Miner
};

constexpr std::array<const char*, 9> ShipClassNames{
    "Fighter", "HeavyFighter", "Bomber", "Gunship", "Corvette", "Battleship", "Courier", "Freighter", "Miner"};
constexpr std::size_t ShipClassCount = ShipClassNames.size();

inline std::optional<ShipClass> shipClassByName(const std::string& name) {
    for (std::size_t i = 0; i < ShipClassCount; ++i)
        if (name == ShipClassNames[i]) return static_cast<ShipClass>(i);
    return std::nullopt;
}

// Ships that carry something and would rather not fight.
inline bool isCargoClass(ShipClass shipClass) { return shipClass >= ShipClass::Courier; }
// Warships that are too slow to dogfight.
inline bool isHeavyClass(ShipClass shipClass) {
    return shipClass == ShipClass::Gunship || shipClass == ShipClass::Corvette || shipClass == ShipClass::Battleship;
}
