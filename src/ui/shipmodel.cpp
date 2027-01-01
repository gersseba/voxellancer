#include "shipmodel.h"

#include <algorithm>
#include <memory>

#include "property/property.h"
#include "resource/clusterloader.h"
#include "resource/colorcoder.h"
#include "ui/functionalcolor.h"
#include "voxel/voxel.h"

namespace {
    // Model files hold typed voxels; only building a ship turns them into HardpointVoxels and the like.
    ShipModel::Part partOf(uint32_t type) {
        using Part = ShipModel::Part;
        const auto is = [type](const char* role) {
            return type == Property<uint32_t>(std::string("voxels.") + role + ".type");
        };
        return is("hardpoint") ? Part::Mount : is("shieldGenerator") ? Part::Shield :
            is("energyGenerator") ? Part::Energy : is("engineSlot") ? Part::Thruster :
            is("crew") ? Part::Crew : Part::Hull;
    }
}

ShipModel ShipModel::load(const std::string& path) {
    std::vector<::Voxel*> loaded;
    ClusterLoader().load(path, &loaded);
    const std::vector<std::unique_ptr<::Voxel>> source(loaded.begin(), loaded.end());

    ShipModel model;
    glm::ivec3 low(0), high(0);
    for (const auto& voxel : source) {
        const glm::ivec3 cell = voxel->cell();
        low = model.voxels.empty() ? cell : glm::min(low, cell);
        high = model.voxels.empty() ? cell : glm::max(high, cell);
        model.voxels.push_back({cell, voxel->visuals().color(), functionalVoxelColor(*voxel)});
        if (const auto* typed = dynamic_cast<const TypedVoxel*>(voxel.get())) {
            model.voxels.back().part = partOf(typed->type());
            if (model.voxels.back().part == Part::Crew)
                model.voxels.back().role = static_cast<CrewRole>(std::min<int>(typed->group(), CrewRoleCount - 1));
            if (model.voxels.back().part == Part::Mount) model.mounts.push_back(cell);
        }
    }
    std::sort(model.mounts.begin(), model.mounts.end(), [](const glm::ivec3& a, const glm::ivec3& b) {
        return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
    });
    std::vector<Voxel*> stations;
    for (auto& voxel : model.voxels)
        if (voxel.part == Part::Crew) stations.push_back(&voxel);
    std::sort(stations.begin(), stations.end(), [](const Voxel* a, const Voxel* b) { return stationBefore(a->role, a->cell, b->role, b->cell); });
    for (std::size_t i = 0; i < stations.size(); ++i) stations[i]->station = static_cast<int>(i);
    model.center = glm::vec3(low + high) * 0.5f;
    model.radius = std::max(glm::length(glm::vec3(high - low) + 1.0f) * 0.5f, 1.0f);
    return model;
}
