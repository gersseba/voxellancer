#pragma once

#include <cstdint>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "campaign/conquest/conquestbase.h"

// The voxel models of planets, stations, rocks and wrecks, for the campaign map and the distance of a fight.
namespace conquest::models {

using Cell = glm::ivec3;
struct Cells {
    std::vector<std::pair<Cell, std::uint32_t>> voxels;
    std::set<std::tuple<int, int, int>> used;
    // A voxel tree never separates two voxels in the same cell, so every cell is added once.
    void add(Cell cell, std::uint32_t color) {
        if (used.emplace(cell.x, cell.y, cell.z).second) voxels.emplace_back(cell, color);
    }
};

std::uint32_t hash(std::uint32_t value);
std::uint32_t scale(std::uint32_t color, float factor);

// A hollow ball of this voxel radius, painted with one of the looks; `id` varies the pattern.
constexpr int LookCount = 8;
Cells planet(std::uint32_t id, int look, int radius);
// A solid glowing ball; the noise keeps the surface from looking flat.
Cells sun(int radius);
// The typed voxel layouts of data/voxelcluster/bases; an unreadable file leaves a plain station.
Cells baseLayout(BaseType type);
// The rocks of the fights, in a few shapes per size that the fields of the map share.
const Cells& rock(int radius, std::uint32_t shape);
const Cells& wreckage(std::uint32_t shape);

}
