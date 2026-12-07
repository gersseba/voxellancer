#pragma once

#include <glm/glm.hpp>

#include "property/property.h"
#include "voxel/voxel.h"


/**
 * A voxel loaded from a typed CSV: its functional type and group are explicit,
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

class ColorCoder {
public:
    ColorCoder();

    // Typed voxels keep their visual color; legacy voxels decode the color prefix
    // and use the functional color from voxels.ini.
    Voxel* newCodedVoxel(const Voxel& voxel);
    Voxel* newTypedVoxel(const glm::ivec3& cell, uint32_t type, int group, uint32_t color);


protected:
    Property<uint32_t> m_engineSlotPrefix;
    Property<uint32_t> m_hardpointPrefix;
    Property<uint32_t> m_cockpitPrefix;
    Property<uint32_t> m_fuelPrefix;
    Property<uint32_t> m_crucialPrefix;
    Property<uint32_t> m_shieldGeneratorPrefix;

    static const char* const s_roles[];
};

