#include "hardpointvoxel.h"

#include <algorithm>

#include "property/property.h"

#include "voxel/voxelcluster.h"

#include "equipment/hardpoint.h"
#include "equipment/weapon.h"
#include "equipment/gear.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"


HardpointVoxel::HardpointVoxel(const glm::ivec3& cell, int index):
    SpecialVoxel(cell, index, Property<uint32_t>::get("voxels.hardpoint.color"), Property<float>::get("voxels.hardpoint.density"), Property<float>::get("voxels.hardpoint.hp")),
    m_hardpoint(nullptr)
{

}

Visuals HardpointVoxel::visuals() const {
    if (!m_hardpoint->weapon()) return Voxel::visuals();
    auto visuals = m_hardpoint->weapon()->visuals();
    visuals.setEmissiveness(std::min(1.0f, visuals.emissiveness() * gear::tierGlow(m_hardpoint->weapon()->mk())));
    return visuals;
}

void HardpointVoxel::addToObject(WorldObject* worldObject) {
    Voxel::addToObject(worldObject);
    assert(m_hardpoint == nullptr);
    m_hardpoint = std::make_shared<Hardpoint>(&worldObject->components(), this);
    worldObject->components().addHardpoint(m_hardpoint);
}

void HardpointVoxel::onRemoval() {
    if (m_hardpoint) {
        m_hardpoint->onVoxelRemoval();
        m_hardpoint = nullptr;
    }
    Voxel::onRemoval();
}

void HardpointVoxel::onDestruction() {
    //Drop Ammo?
    Voxel::onDestruction();
}

