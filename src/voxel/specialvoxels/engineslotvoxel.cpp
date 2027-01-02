#include "engineslotvoxel.h"

#include <algorithm>

#include "property/property.h"

#include "voxel/voxelcluster.h"

#include "equipment/engine.h"
#include "equipment/gear.h"
#include "equipment/engineslot.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"


EngineSlotVoxel::EngineSlotVoxel(const glm::ivec3& cell, int index):
    SpecialVoxel(cell, index, Property<uint32_t>::get("voxels.engineSlot.color"), Property<float>::get("voxels.engineSlot.density"), Property<float>::get("voxels.engineSlot.hp")),
    m_engineSlot(nullptr)
{
}

void EngineSlotVoxel::addToObject(WorldObject* worldObject) {
    Voxel::addToObject(worldObject);
    m_engineSlot = std::make_shared<EngineSlot>(&worldObject->components(), this);
    worldObject->components().addEngineSlot(m_engineSlot);
}

Visuals EngineSlotVoxel::visuals() const {
    if (!m_engineSlot->engine()) return Voxel::visuals();
    auto visuals = m_engineSlot->engine()->visuals();
    visuals.setEmissiveness(std::min(1.0f, visuals.emissiveness() * gear::tierGlow(m_engineSlot->engine()->mk())));
    return visuals;
}

void EngineSlotVoxel::onRemoval() {
    if (m_engineSlot){
        m_engineSlot->onVoxelRemoval();
        m_engineSlot = nullptr;
    }
    Voxel::onRemoval();
}

void EngineSlotVoxel::onDestruction() {
    Voxel::onDestruction();
}

