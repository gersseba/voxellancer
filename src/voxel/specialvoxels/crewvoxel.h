#pragma once

#include "voxel/specialvoxel.h"
#include "worldobject/crewrole.h"

class WorldObject;

// The station of one crew member; its group is the role. The ship loses what that person did when it is destroyed.
class CrewVoxel: public SpecialVoxel {
public:
    CrewVoxel(const glm::ivec3& cell, int role);

    CrewRole role() const { return static_cast<CrewRole>(m_group); }
    // Its number in the order of the hull's stations (see stationBefore); -1 until the combat layer numbered them.
    int station() const { return m_station; }
    void setStation(int station) { m_station = station; }

    void addToObject(WorldObject* worldObject) override;
    void onRemoval() override;

private:
    WorldObject* m_object = nullptr;
    int m_station = -1;
};
