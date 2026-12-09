#pragma once

#include <cstdint>

namespace conquest {

// What a base is for. It decides what it sells and which fleets its patrols are built from.
enum class BaseType : std::uint8_t {
    Outpost,    // small: a few civil hulls and plain Mk I-II gear
    Hub,        // trading hub: every commodity, most jobs, civil hulls
    Yard,       // shipyard: the whole roster, hull refits, Mk I-III gear
    Military,   // military base: warships, guns up to Mk IV, now and then mods
    Settlement  // planet: a bit of everything, rarely the top tier, good chance of mods
};

inline const char* baseTypeName(BaseType type) {
    switch (type) {
    case BaseType::Hub: return "TRADING HUB";
    case BaseType::Yard: return "SHIPYARD";
    case BaseType::Military: return "MILITARY BASE";
    case BaseType::Settlement: return "SETTLEMENT";
    default: return "OUTPOST";
    }
}

// The key of the voxel layout in data/voxelcluster/bases.
inline const char* baseLayoutKey(BaseType type) {
    switch (type) {
    case BaseType::Hub: return "hub";
    case BaseType::Yard: return "yard";
    case BaseType::Military: return "military";
    default: return "outpost";
    }
}

}
