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
}

uint32_t functionalVoxelColor(const Voxel& voxel) {
    if (const auto* typed = dynamic_cast<const TypedVoxel*>(&voxel)) {
        return typedColor(*typed);
    }
    return voxel.visuals().color();
}
