#pragma once

#include <list>
#include <vector>

#include "spawnrequest.h"
#include "protocol/serverprotocol.h"
#include "worldobject/defeatcause.h"


class WorldObject;
class World;
struct RemovedShipEquipment {
    voxellancer::protocol::EntityId actor;
    std::vector<std::uint8_t> weapons;
    std::vector<std::uint8_t> shields;
    std::size_t energyGenerators = 0;
    DefeatCause defeat = DefeatCause::None;
    std::uint32_t stations = 0;   // the crew stations that were still there, see WorldObjectComponents::stationBits
};

/**
 * Responsible for safely inserting object into the World, preventing overlappings
 * -> to spawn an object, first call scheduleSpawn() and then spawn()
 * -> to remove an object, first call scheduleRemoval and then remove()
 *
 * The World will be given full ownership of spawned object, rejected objects however
 * will have to be managed by the caller.
 */
class God {
public:
    God(World& world);
    virtual ~God();

    void scheduleSpawn(SpawnRequest spawnRequest);

    void scheduleRemoval(WorldObject *worldObject);
    void scheduleRemovals(const std::list<WorldObject*> &removals);

    void spawn();
    void remove();
    void clearPending();
    void setSalvageTracking(bool enabled);
    std::vector<RemovedShipEquipment> drainSalvage();


protected:
    World & m_world;
    std::list<SpawnRequest> m_spawnRequests;
    std::list<WorldObject*> m_scheduledRemovals;
    bool m_salvageTracking = false;
    std::vector<RemovedShipEquipment> m_salvage;
};
