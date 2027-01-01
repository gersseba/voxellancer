#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "protocol/serverprotocol.h"
#include "utils/aimer.h"

class VoxelCluster;

// How the crosshair picks the hull voxel that the player's guns lead (gameplay.aimMode).
enum class AimMode {
    Ghost, // On an outline of the selected target, drawn where the shots will meet it.
    Direct // On the ships themselves.
};
AimMode aimMode();

// The voxel under the crosshair. Every gun leads it on its own.
struct LeadAim {
    voxellancer::protocol::EntityId target;
    glm::ivec3 cell{0};
    bool onGhost = false; // Right on the ghost, which goes before anything that is there now.

    // Otherwise whatever else is under the crosshair is fired at instead.
    bool goesBefore(const CrosshairAim& aim) const {
        return onGhost || !aim.hitVoxel || aim.object == target;
    }
};

// Where a hull is, or will be.
struct HullPose {
    glm::vec3 position{0.0f};
    glm::quat orientation{1, 0, 0, 0};
    float scale = 1.0f;
    glm::vec3 center{0.0f}; // Cell that sits at the position.

    glm::vec3 offset(const glm::vec3& cell) const { return orientation * ((cell - center) * scale); }
    glm::vec3 toWorld(const glm::vec3& cell) const { return position + offset(cell); }
    glm::vec3 toCell(const glm::vec3& point) const {
        return glm::inverse(orientation) * (point - position) / scale + center;
    }
};

struct HullPick {
    glm::ivec3 cell{0};
    float distance = 0;
    bool exact = false; // False when the ray only passes close by.
};

// The first voxel hit by the ray, otherwise the one closest to it within the margin (radians).
std::optional<HullPick> pickHullVoxel(const VoxelCluster& hull, const HullPose& pose,
    const glm::vec3& origin, const glm::vec3& direction, float margin);

// Finds the lines that separate a hull from its background.
class HullOutline {
public:
    // Only does work when the hull changed.
    void update(const VoxelCluster& hull, std::uint64_t revision);
    // Pairs of points in world space.
    std::vector<glm::vec3> lines(const HullPose& pose, const glm::vec3& eye) const;

private:
    struct Edge {
        glm::vec3 from, to;
        glm::vec3 normals[2]; // Of the two faces that meet here.
    };
    const VoxelCluster* m_hull = nullptr;
    std::uint64_t m_revision = 0;
    int m_voxelCount = 0;
    std::vector<Edge> m_edges;
    glm::ivec3 m_lower{0}, m_size{0};
    std::vector<bool> m_occupied;

    bool occupied(const glm::ivec3& cell) const;
    bool covered(const glm::vec3& eye, const glm::vec3& point) const;
};
