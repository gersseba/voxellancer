#include "shipmodel.h"

#include <algorithm>
#include <memory>

#include "property/property.h"
#include "resource/clusterloader.h"
#include "resource/colorcoder.h"
#include "ui/functionalcolor.h"
#include "voxel/voxel.h"

ShipModel ShipModel::load(const std::string& path) {
    std::vector<::Voxel*> loaded;
    ClusterLoader().load(path, &loaded);
    const std::vector<std::unique_ptr<::Voxel>> source(loaded.begin(), loaded.end());

    ShipModel model;
    const uint32_t mountType = Property<uint32_t>("voxels.hardpoint.type");
    glm::ivec3 low(0), high(0);
    for (const auto& voxel : source) {
        const glm::ivec3 cell = voxel->cell();
        low = model.voxels.empty() ? cell : glm::min(low, cell);
        high = model.voxels.empty() ? cell : glm::max(high, cell);
        model.voxels.push_back({cell, voxel->visuals().color(), functionalVoxelColor(*voxel)});
        // Model files hold typed voxels; only building a ship turns them into HardpointVoxels.
        const auto* typed = dynamic_cast<const TypedVoxel*>(voxel.get());
        if (typed && typed->type() == mountType) model.mounts.push_back(cell);
    }
    std::sort(model.mounts.begin(), model.mounts.end(), [](const glm::ivec3& a, const glm::ivec3& b) {
        return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
    });
    model.center = glm::vec3(low + high) * 0.5f;
    model.radius = std::max(glm::length(glm::vec3(high - low) + 1.0f) * 0.5f, 1.0f);
    return model;
}
