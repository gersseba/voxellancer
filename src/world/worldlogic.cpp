#include "worldlogic.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <utility>

#include "benchmark/benchmarkprofiler.h"
#include "world.h"
#include "god.h"
#include "helper/splitdata.h"
#include "voxel/voxel.h"
#include "equipment/weapons/projectile.h"
#include "worldobject/worldobjectinfo.h"
#include "collision/voxelcollision.h"

namespace {
    // Counts for the shot's statistics what a projectile ran into.
    void recordShotHit(WorldObject* object, WorldObject* other) {
        if (object->objectType() != WorldObjectType::Bullet &&
            object->objectType() != WorldObjectType::Rocket) return;
        const auto* projectile = static_cast<Projectile*>(object);
        if (projectile->shotRecord) projectile->shotRecord->recordHit(other);
    }
}

WorldLogic::WorldLogic(World &world):
    m_world(world),
    m_mover(world),
    m_damager(world),
    m_afflictions(world)
{

}

void WorldLogic::update(float deltaSecs) {
    BenchmarkCpuScope worldLogicScope(BenchmarkMetric::WorldLogic);

    {
        BenchmarkCpuScope scope(BenchmarkMetric::SpawnSplitCleanup);
        m_world.god().remove();
        m_world.god().spawn();
    }

    {
        BenchmarkCpuScope scope(BenchmarkMetric::MovementCollisionDetection);
        m_mover.moveWorldObjects(deltaSecs);
    }

    {
        BenchmarkCpuScope scope(BenchmarkMetric::CollisionProcessingDamage);
        std::list<VoxelCollision>& collisions = m_mover.voxelCollisions();
        for (auto& collision : collisions) {
            recordShotHit(collision.a().worldObject(), collision.b().worldObject());
            recordShotHit(collision.b().worldObject(), collision.a().worldObject());
        }
        m_voxelCollisionPairCount += collisions.size();
        m_voxelCollisionAccumulator.parse(collisions);
        m_voxelCollisionAccumulator.applyOnCollsionHooks();

        m_damageImpactGenerator.parse(m_voxelCollisionAccumulator.worldObjectCollisions());

        m_impulseGenerator.parse(m_voxelCollisionAccumulator.worldObjectCollisions());

        m_impulsor.parse(m_impulseGenerator.worldObjectImpulses());

        std::list<DamageImpact> impacts = m_damageImpactGenerator.damageImpacts();
        for (const auto& queued : m_queuedDestructions) {
            if (m_world.worldObjects().count(queued.first) == 0) continue;
            const auto& map = queued.first->voxelMap();
            const auto voxel = map.find(queued.second);
            if (voxel == map.end() || !voxel->second) continue;
            impacts.emplace_back(queued.first, voxel->second, glm::vec3(0, 0, voxel->second->hp() + 1.0f), 1.0f);
        }
        m_queuedDestructions.clear();
        processDamageImpacts(std::move(impacts));
        m_mover.applyShieldHullImpacts();
        // On its own: a voxel must not be in one list of impacts twice.
        processDamageImpacts(m_afflictions.update(deltaSecs));
        m_mover.moveProfiledProjectiles(deltaSecs);
    }

    {
        BenchmarkCpuScope scope(BenchmarkMetric::SpawnSplitCleanup);
        // Wrecking is a cheap check and stays immediate; the flood fill runs on a fixed interval.
        for (auto& modification : m_damager.worldObjectModifications())
            m_splitDirty.insert(modification.worldObject());
        m_wrecker.detectWreckedObjects(m_damager.worldObjectModifications());
        for (WorldObject* wrecked : m_wrecker.wreckedObjects()) m_splitDirty.erase(wrecked);

        m_splitTimer += deltaSecs;
        if (m_splitTimer >= SplitIntervalSec) {
            m_splitTimer = 0;
            // By id: the order in which parts split off must not depend on memory addresses.
            std::vector<WorldObject*> ordered(m_splitDirty.begin(), m_splitDirty.end());
            std::sort(ordered.begin(), ordered.end(), [this](const WorldObject* a, const WorldObject* b) {
                return entityIdKey(m_world.entityId(a).value()) < entityIdKey(m_world.entityId(b).value());
            });
            std::list<WorldObjectModification> dirty;
            for (WorldObject* object : ordered) dirty.emplace_back(object);
            m_splitDirty.clear();
            m_splitDetector.searchSplitOffs(dirty);
            if (m_voxelRemovalReplicationEnabled) {
                for (const std::shared_ptr<SplitData>& split :
                    m_splitDetector.splitDataList()) {
                    const auto entity = m_world.entityId(split->exWorldObject());
                    if (!entity) {
                        continue;
                    }
                    for (Voxel* voxel : split->splitOffVoxels()) {
                        m_voxelRemovalEvents.push_back({*entity, voxel->cell()});
                    }
                }
            }
            m_splitter.split(m_splitDetector.splitDataList());
            // What broke off can have taken the guns, the generators or the crew with it.
            for (const auto& split : m_splitDetector.splitDataList()) m_wrecker.detectWreckedObject(split->exWorldObject());
            m_world.god().scheduleSpawn(m_splitter.splitOffWorldObjects());
        }

        m_world.god().scheduleRemovals(m_wrecker.wreckedObjects());
        m_world.god().scheduleSpawn(m_wrecker.newWreckages());

        m_garbageCollector.check(m_world.worldObjectsById());
        m_world.god().scheduleRemovals(m_garbageCollector.garbageVoxelClusters());

        m_world.god().remove();
        m_world.god().spawn();
        m_damager.reset();
    }
}

void WorldLogic::forget(WorldObject* object) {
    m_splitDirty.erase(object);
}

void WorldLogic::queueVoxelDestruction(WorldObject* worldObject, const glm::ivec3& cell) {
    m_queuedDestructions.emplace_back(worldObject, cell);
}

bool WorldLogic::canDamage(WorldObject& object) const {
    return m_damager.canDamage(object);
}

void WorldLogic::damageShieldContact(WorldObject& object, float damage, glm::vec3 position) {
    m_damager.applyShieldContact(object,damage,position);
}

void WorldLogic::setVoxelReplicationEnabled(bool enabled) {
    m_voxelRemovalReplicationEnabled = enabled;
    if (!enabled) {
        m_voxelRemovalEvents.clear();
        m_voxelDamageEvents.clear();
    }
}

void WorldLogic::setShieldHitEventReplicationEnabled(bool enabled) {
    m_shieldHitEventReplicationEnabled = enabled;
    if (!enabled) m_shieldHitEvents.clear();
}

void WorldLogic::setWeaponEventReplicationEnabled(bool enabled) {
    m_weaponEventReplicationEnabled = enabled;
    if (!enabled) {
        m_weaponFiredEvents.clear();
        m_projectileImpactEvents.clear();
    }
}

void WorldLogic::recordWeaponFired(
    const WorldObject* owner,
    int group,
    const glm::ivec3& cell
) {
    if (!m_weaponEventReplicationEnabled) {
        return;
    }
    const auto entity = m_world.entityId(owner);
    if (!entity) {
        throw std::logic_error("Weapon firing owner has no server entity ID.");
    }
    if (group < 0 ||
        group > std::numeric_limits<std::uint16_t>::max()) {
        throw std::overflow_error("Weapon slot group exceeds the protocol limit.");
    }
    m_weaponFiredEvents.push({
        *entity,
        m_world.simulationTickIndex(),
        static_cast<std::uint16_t>(group),
        cell
    });
}

std::vector<voxellancer::protocol::VoxelRemovalEvent>
WorldLogic::drainVoxelRemovalEvents() {
    std::vector<voxellancer::protocol::VoxelRemovalEvent> events;
    events.swap(m_voxelRemovalEvents);
    return events;
}

std::vector<voxellancer::protocol::VoxelDamageEvent>
WorldLogic::drainVoxelDamageEvents() {
    std::vector<voxellancer::protocol::VoxelDamageEvent> events;
    events.swap(m_voxelDamageEvents);
    return events;
}

void WorldLogic::recordShieldHit(const WorldObject& object, const glm::ivec3& cell,
    const glm::vec3& localPosition, std::uint32_t color, float absorbedDamage) {
    if (!m_shieldHitEventReplicationEnabled) return;
    const auto entity = m_world.entityId(&object);
    if (!entity) throw std::logic_error("Shield impact owner has no server entity ID.");
    if (!std::isfinite(absorbedDamage)) throw std::logic_error("A shield absorbed an invalid amount of damage.");
    m_shieldHitEvents.push(
        {*entity, m_world.simulationTickIndex(), cell, localPosition, color, absorbedDamage});
}

std::vector<voxellancer::protocol::ShieldHitEvent>
WorldLogic::drainShieldHitEvents() {
    return m_shieldHitEvents.drain();
}

std::vector<voxellancer::protocol::WeaponFiredEvent>
WorldLogic::drainWeaponFiredEvents() {
    return m_weaponFiredEvents.drain();
}

void WorldLogic::recordProjectileImpact(Projectile& projectile, glm::vec3 position,
    glm::vec3 normal, float scale) {
    if (!m_weaponEventReplicationEnabled) return;
    m_projectileImpactEvents.push({m_world.simulationTickIndex(),position,normal,scale,
        projectile.info().definitionKey()});
}
std::vector<voxellancer::protocol::ProjectileImpactEvent> WorldLogic::drainProjectileImpactEvents() {
    return m_projectileImpactEvents.drain();
}

 DamageForwarder &WorldLogic::damageForwarder() {
    return m_damageForwarder;
 }

void WorldLogic::processDamageImpacts(std::list<DamageImpact> damageImpacts) {
    while(!damageImpacts.empty()) {
        struct PreviousVoxelHealth {
            const WorldObject* worldObject;
            float hp;
        };
        std::unordered_map<const Voxel*, PreviousVoxelHealth> previousHealth;
        if (m_voxelRemovalReplicationEnabled) {
            for (const DamageImpact& impact : damageImpacts) {
                previousHealth.try_emplace(
                    impact.voxel(),
                    PreviousVoxelHealth{impact.worldObject(), impact.voxel()->hp()});
            }
        }

        m_damager.applyDamages(damageImpacts);
        if (m_voxelRemovalReplicationEnabled) {
            for (const auto& entry : previousHealth) {
                const Voxel* voxel = entry.first;
                if (voxel->hp() >= entry.second.hp || voxel->hp() <= 0.0f) {
                    continue;
                }
                const auto entity = m_world.entityId(entry.second.worldObject);
                if (entity) {
                    m_voxelDamageEvents.push_back(
                        {*entity, voxel->cell(), voxel->hp()});
                }
            }
            for (const DamageImpact& impact : m_damager.deadlyDamageImpacts()) {
                const auto entity = m_world.entityId(impact.worldObject());
                if (entity) {
                    m_voxelRemovalEvents.push_back(
                        {*entity, impact.voxel()->cell()});
                }
            }
        }

        m_damageForwarder.forwardDamageImpacts(m_damager.deadlyDamageImpacts());
        m_damageForwarder.dontForwardTo(m_damager.deadVoxels());

        m_voxelHangman.applyOnDestructionHooks(m_damager.deadlyDamageImpacts());
        m_voxelHangman.removeDestroyedVoxels(m_damager.deadlyDamageImpacts());

        damageImpacts = m_damageForwarder.forwardedDamageImpacts();
    }
}
