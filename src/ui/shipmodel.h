#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "worldobject/crewrole.h"

// The voxels of a model file for presenting it outside of the world: colours, weapon mounts and extent.
struct ShipModel {
    // What a voxel is to the outfitter of a ship.
    enum class Part : uint8_t { Hull, Mount, Shield, Energy, Thruster, Crew };
    struct Voxel {
        glm::ivec3 cell;
        uint32_t color;      // Paint, 0xRRGGBB.
        uint32_t functional; // Colour of the voxel's role, see data/voxels.ini.
        Part part = Part::Hull;
        CrewRole role = CrewRole::Captain; // Of a crew station.
        int station = -1;                  // Its number, as in stationBefore().
    };

    std::vector<Voxel> voxels;
    // Cells of the weapon mounts sorted by x, y, z: the order in which the campaign numbers weapon slots.
    std::vector<glm::ivec3> mounts;
    glm::vec3 center{0};
    float radius = 1;

    // Throws when the file cannot be read.
    static ShipModel load(const std::string& path);
};
