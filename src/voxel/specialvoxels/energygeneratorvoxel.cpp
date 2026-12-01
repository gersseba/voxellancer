#include "energygeneratorvoxel.h"

#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

EnergyGeneratorVoxel::EnergyGeneratorVoxel(const glm::ivec3& cell, int index):
    SpecialVoxel(cell, index, Property<uint32_t>("voxels.energyGenerator.color"),
        Property<float>("voxels.energyGenerator.density"),
        Property<float>("voxels.energyGenerator.hp"))
{
}

void EnergyGeneratorVoxel::addToObject(WorldObject* object) {
    Voxel::addToObject(object);
    m_object = object;
    object->components().addEnergyGenerator(this);
}

void EnergyGeneratorVoxel::onRemoval() {
    if (m_object) {
        m_object->components().removeEnergyGenerator(this);
        m_object = nullptr;
    }
}
