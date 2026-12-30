#pragma once

#include <glm/glm.hpp>

#include "voxel/voxel.h"


/**
 * A voxel loaded from a model file: its functional type and group are explicit,
 * and its color is purely visual. See data/voxels.ini for type ids.
 */
class TypedVoxel: public Voxel {
public:
    TypedVoxel(const glm::ivec3& cell, uint32_t color, uint32_t type, int group);

    uint32_t type() const { return m_type; }
    int group() const { return m_group; }

protected:
    uint32_t m_type;
    int m_group;
};

// Turns voxels loaded from a model file into the voxel class of their type.
class ColorCoder {
public:
    // Typed voxels become their module; any other voxel is copied as it is.
    Voxel* newCodedVoxel(const Voxel& voxel);
    Voxel* newTypedVoxel(const glm::ivec3& cell, uint32_t type, int group, uint32_t color);
};

