#include "worldlogic.h"
#include "god.h"
#include "collision/shieldcontact.h"
#include "worldtree/worldtreequery.h"
#include "worldtree/worldtreegeode.h"



#include <glow/logging.h>
#include <unordered_set>
#include <stdexcept>

#include "benchmark/benchmarkprofiler.h"
#include "collision/collisiondetector.h"

#include "scripting/scriptengine.h"

#include "worldobject/worldobjectinfo.h"

#include "worldtree/worldtree.h"

#include "worldobject/worldobject.h"
#include "utils/flightplane.h"
#include "worldobject/worldobjectcomponents.h"
#include "equipment/hardpoint.h"
#include "equipment/weapon.h"
#include "equipment/weaponcatalog.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/shieldcatalog.h"
#include "voxel/voxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"

#include "world.h"


God::God(World& world):
    m_world(world)
{
}

God::~God() {

}

void God::scheduleSpawn(SpawnRequest spawnRequest) {
    m_spawnRequests.push_back(spawnRequest);
}

void God::scheduleRemoval(WorldObject* worldObject) {
    assert(worldObject->collisionDetector().geode() != nullptr);
    assert(worldObject->collisionDetector().worldTree() == &m_world.worldTree());
    for (WorldObject* scheduled : m_scheduledRemovals){
        if (scheduled == worldObject) {
            return;
        }
    }
    m_scheduledRemovals.push_back(worldObject);
    worldObject->setSpawnState(SpawnState::RemovalScheduled);
}

void God::scheduleRemovals(const std::list<WorldObject*>& removals) {
    for (WorldObject* worldObject : removals) {
        scheduleRemoval(worldObject);
    }
}

void God::spawn() {
    for (SpawnRequest& spawnRequest : m_spawnRequests) {
        for (WorldObject* worldObject : spawnRequest.worldObjects()) {
            if (worldObject->objectType() == WorldObjectType::Ship) {
                worldObject->transform().setPosition(FlightPlane::project(worldObject->position()));
                worldObject->transform().setOrientation(
                    FlightPlane::leveledOrientation(worldObject->orientation()));
            }
            m_world.worldTree().insert(worldObject);

            std::list<VoxelCollision> collisions;
            if (worldObject->objectType() == WorldObjectType::Bullet) {
                BenchmarkCpuScope scope(BenchmarkMetric::BulletSpawnCollision);
                collisions = worldObject->collisionDetector().checkCollisions();
            } else {
                collisions = worldObject->collisionDetector().checkCollisions();
            }

            WorldObject* collider = nullptr;
            if (!collisions.empty()) {
                collider = collisions.front().a().worldObject();
                if (collider == worldObject) collider = collisions.front().b().worldObject();
            } else if (worldObject->objectType() != WorldObjectType::Bullet &&
                       worldObject->objectType() != WorldObjectType::Rocket) {
                const auto candidates = WorldTreeQuery(
                    &m_world.worldTree(),&worldObject->collisionDetector().geode()->aabb(),
                    worldObject->collisionDetector().geode()->hint(),
                    &worldObject->collisionFilter()).nearGeodes();
                for (auto* candidate : candidates) {
                    auto* other = candidate->worldObject();
                    if (other->objectType() == WorldObjectType::Bullet ||
                        other->objectType() == WorldObjectType::Rocket) continue;
                    if (sweepShieldContact(*worldObject,worldObject->transform(),
                                           worldObject->transform(),*other,true)) {
                        collider = other;
                        break;
                    }
                }
            }
            if (collider) {
                glow::warning("Failed to spawn %; due to collision with %;",
                    worldObject->info().name(), collider->info().name());

                m_world.worldTree().remove(worldObject->collisionDetector().geode());

                worldObject->setSpawnState(SpawnState::Rejected);
                worldObject->onSpawnFail();

                if (spawnRequest.deleteOnRejection()) {
                    delete worldObject;
                }
            } else {
                worldObject->setSpawnState(SpawnState::Spawned);
                m_world.addWorldObject(worldObject);
            }
        }
    }
    m_spawnRequests.clear();
}

void God::remove() {
    for (WorldObject* worldObject : m_scheduledRemovals) {
        if (m_salvageTracking && worldObject->objectType() == WorldObjectType::Ship) {
            if (m_salvage.size() >= 4096)
                throw std::overflow_error("Salvage queue exceeded its limit.");
            RemovedShipEquipment record{m_world.entityId(worldObject).value(), {}, {}, 0, worldObject->defeat(),
                worldObject->components().stationBits()};
            auto& components = worldObject->components();
            for (const auto& mount : components.hardpoints()) {
                if (mount->weapon() && mount->voxel()->hp() > 0) {
                    const auto id = catalogWeaponId(mount->weapon()->equipmentKey());
                    if (id) record.weapons.push_back(id);
                }
            }
            for (const auto* generator : components.shieldGenerators()) {
                if (generator->hp() <= 0) continue;
                for (const auto& slot : components.shieldSlots())
                    if (const auto& shield = slot->shield())
                        for (std::uint8_t id = 0; id <= ShieldCatalogSize; ++id)
                            if (catalogShield(id).key == shield->equipmentKey())
                                record.shields.push_back(id);
            }
            for (const auto* generator : components.energyGenerators())
                if (generator->hp() > 0) ++record.energyGenerators;
            m_salvage.push_back(std::move(record));
        }
        m_world.worldTree().remove(worldObject->collisionDetector().geode());
        m_world.removeWorldObject(worldObject);
        m_world.worldLogic().forget(worldObject);
        delete worldObject;
    }

    m_scheduledRemovals.clear();
}

void God::setSalvageTracking(bool enabled) {
    m_salvageTracking = enabled;
    m_salvage.clear();
}

std::vector<RemovedShipEquipment> God::drainSalvage() {
    std::vector<RemovedShipEquipment> result;
    result.swap(m_salvage);
    return result;
}

void God::clearPending() {
    std::unordered_set<WorldObject*> discarded;
    for (SpawnRequest& request : m_spawnRequests) {
        if (!request.deleteOnRejection()) {
            continue;
        }
        for (WorldObject* worldObject : request.worldObjects()) {
            if (worldObject != nullptr &&
                m_world.worldObjects().find(worldObject) ==
                    m_world.worldObjects().end() &&
                discarded.insert(worldObject).second) {
                delete worldObject;
            }
        }
    }
    m_spawnRequests.clear();
    m_scheduledRemovals.clear();
}
