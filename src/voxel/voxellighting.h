#pragma once

#include <vector>

#include <glm/glm.hpp>

/**
 * A lighting rig for the voxel renderer, in world space. Without one (the default) voxels are shaded
 * by the classic fixed `lightdir` and a constant ambient term, as in combat. A rig replaces that by a
 * sun, an ambient colour and a few point lamps: the campaign map uses it.
 */
struct VoxelLighting {
    static constexpr int MaxLamps = 24;

    struct Lamp {
        glm::vec3 position{0};
        float radius = 1.0f;       // the light fades out to nothing at this distance
        glm::vec3 color{1};        // includes the intensity
    };

    bool enabled = false;
    // For the classic light only: a cool light from behind plus a lift of dark paint, so that dark
    // ships stand out against space. 0 leaves the classic shading as it is.
    float fill = 0.0f;
    // The sun shines from the horizontal direction of its position, raised by `sunElevation` radians, so
    // surfaces seen from straight above still catch light wherever they are on the map.
    glm::vec3 sunPosition{0};
    glm::vec3 sunColor{1};
    float sunElevation = 0.6f;
    glm::vec3 ambient{0.3f};
    std::vector<Lamp> lamps;
};
