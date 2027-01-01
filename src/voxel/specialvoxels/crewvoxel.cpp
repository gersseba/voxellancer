#include "crewvoxel.h"

#include <stdexcept>

#include "property/property.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

CrewVoxel::CrewVoxel(const glm::ivec3& cell, int role):
    SpecialVoxel(cell, role, Property<uint32_t>("voxels.crew.color"),
        Property<float>("voxels.crew.density"),
        Property<float>("voxels.crew.hp"))
{
    if (role < 0 || role >= static_cast<int>(CrewRoleCount)) throw std::invalid_argument("Unknown crew role of a crew voxel.");
}

void CrewVoxel::addToObject(WorldObject* object) {
    Voxel::addToObject(object);
    m_object = object;
    object->components().addCrew(role(), this);
}

void CrewVoxel::onRemoval() {
    if (m_object) {
        m_object->components().removeCrew(role(), this);
        m_object = nullptr;
    }
}
