#pragma once

#include <unordered_set>
#include <vector>

#include "protocol/serverprotocol.h"
#include "utils/vec3hash.h"

inline std::vector<glm::ivec3> missingShipVoxels(
    const std::vector<glm::ivec3>& hull,
    const std::vector<voxellancer::protocol::EntityVoxelState>& current) {
    std::unordered_set<glm::ivec3> present;
    for (const auto& voxel : current) present.insert(voxel.cell);
    std::vector<glm::ivec3> missing;
    for (const auto cell : hull)
        if (!present.count(cell)) missing.push_back(cell);
    return missing;
}
