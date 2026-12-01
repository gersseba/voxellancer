#include "shieldgeneratorvoxel.h"

#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

ShieldGeneratorVoxel::ShieldGeneratorVoxel(const glm::ivec3& cell, int index):
    SpecialVoxel(cell, index, Property<uint32_t>("voxels.shieldGenerator.color"),
        Property<float>("voxels.shieldGenerator.density"),
        Property<float>("voxels.shieldGenerator.hp"))
{
}

void ShieldGeneratorVoxel::addToObject(WorldObject* object) {
    Voxel::addToObject(object);
    m_object = object;
    object->components().addShieldGenerator(this);
}

void ShieldGeneratorVoxel::onRemoval() {
    if (m_object) {
        m_object->components().removeShieldGenerator(this);
        m_object = nullptr;
    }
}
