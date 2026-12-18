#include "functionalcolor.h"

#include <string>

#include "property/property.h"
#include "resource/colorcoder.h"
#include "voxel/voxel.h"

namespace {
    // Role names in data/voxels.ini, matched against the typed voxel type id.
    const char* const Roles[] = {
        "default", "armor", "shieldGenerator", "cockpit", "hardpoint",
        "engineSlot", "fuel", "energyGenerator", "crucial", "cargo"
    };

    uint32_t typedColor(const TypedVoxel& voxel) {
        for (const char* role : Roles) {
            const std::string key = std::string("voxels.") + role;
            if (Property<uint32_t>(key + ".type") == voxel.type()) {
                return Property<uint32_t>(key + ".color");
            }
        }
        return voxel.visuals().color();
    }

    // Legacy files encode the role in the color's prefix (see ColorCoder).
    uint32_t legacyColor(uint32_t color) {
        const uint32_t prefix = (color & 0xFFFF00) >> 8;
        for (const char* role : Roles) {
            const std::string key = std::string("voxels.") + role;
            if (std::string(role) != "default" && Property<uint32_t>(key + ".prefix") == prefix) {
                return Property<uint32_t>(key + ".color");
            }
        }
        return color;
    }
}

uint32_t functionalVoxelColor(const Voxel& voxel) {
    if (const auto* typed = dynamic_cast<const TypedVoxel*>(&voxel)) {
        return typedColor(*typed);
    }
    return legacyColor(voxel.visuals().color());
}
