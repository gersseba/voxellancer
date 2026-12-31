#include "cargovoxel.h"

#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

CargoVoxel::CargoVoxel(const glm::ivec3& cell, int index):
    SpecialVoxel(cell, index, Property<uint32_t>("voxels.cargo.color"),
        Property<float>("voxels.cargo.density"), Property<float>("voxels.cargo.hp"))
{
}

void CargoVoxel::addToObject(WorldObject* object) {
    Voxel::addToObject(object);
    m_object = object;
    object->components().addCargo(this);
}

void CargoVoxel::onRemoval() {
    if (m_object) {
        m_object->components().removeCargo(this);
        m_object = nullptr;
    }
}
