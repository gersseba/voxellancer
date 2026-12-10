#include "worldlogic.h"

#include <chrono>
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


WorldLogic::WorldLogic(World &world):
    m_world(world),
    m_voxelCollisionPairCount(0),
    m_mover(world),
    m_damager(world)
{

}

void WorldLogic::update(float deltaSecs) {
    using Clock = std::chrono::steady_clock;
    BenchmarkCpuScope worldLogicScope(BenchmarkMetric::WorldLogic);
    m_lastUpdateTimings = WorldLogicTimings{};

    auto sectionStart = Clock::now();
    {
        BenchmarkCpuScope scope(BenchmarkMetric::SpawnSplitCleanup);
        m_world.god().remove();
        m_world.god().spawn();
    }
    m_lastUpdateTimings.lifecycleMs +=
        std::chrono::duration<double, std::milli>(Clock::now() - sectionStart).count();

    sectionStart = Clock::now();
    {
        BenchmarkCpuScope scope(BenchmarkMetric::MovementCollisionDetection);
        m_mover.moveWorldObjects(deltaSecs);
    }
    m_lastUpdateTimings.movementMs =
        std::chrono::duration<double, std::milli>(Clock::now() - sectionStart).count();

    sectionStart = Clock::now();
    {
        BenchmarkCpuScope scope(BenchmarkMetric::CollisionProcessingDamage);
        std::list<VoxelCollision>& collisions = m_mover.voxelCollisions();
        for (auto& collision : collisions) {
            auto* a = collision.a().worldObject();
            auto* b = collision.b().worldObject();
            if (auto* projectile = dynamic_cast<Projectile*>(a))
                if (projectile->shotRecord) projectile->shotRecord->recordHit(b);
            if (auto* projectile = dynamic_cast<Projectile*>(b))
                if (projectile->shotRecord) projectile->shotRecord->recordHit(a);
        }
        m_voxelCollisionPairCount += static_cast<std::uint64_t>(collisions.size());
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
        m_mover.moveProfiledProjectiles(deltaSecs);
    }
    m_lastUpdateTimings.collisionDamageMs =
        std::chrono::duration<double, std::milli>(Clock::now() - sectionStart).count();

    sectionStart = Clock::now();
    {
        BenchmarkCpuScope scope(BenchmarkMetric::SpawnSplitCleanup);
        // Wrecking is a cheap flag check and stays immediate; the flood fill runs on a fixed interval.
        for (auto& modification : m_damager.worldObjectModifications())
            m_splitDirty.insert(modification.worldObject());
        m_wrecker.detectWreckedObjects(m_damager.worldObjectModifications());
        for (WorldObject* wrecked : m_wrecker.wreckedObjects()) m_splitDirty.erase(wrecked);

        m_splitTimer += deltaSecs;
        if (m_splitTimer >= SplitIntervalSec) {
            m_splitTimer = 0;
            std::list<WorldObjectModification> dirty;
            for (WorldObject* object : m_splitDirty) dirty.emplace_back(object);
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
            m_world.god().scheduleSpawn(m_splitter.splitOffWorldObjects());
        }

        m_world.god().scheduleRemovals(m_wrecker.wreckedObjects());
        m_world.god().scheduleSpawn(m_wrecker.newWreckages());

        m_garbageCollector.check(m_world.worldObjects()/*m_damager.modifiedVoxelClusters()*/);
        m_world.god().scheduleRemovals(m_garbageCollector.garbageVoxelClusters());

        m_world.god().remove();
        m_world.god().spawn();
        m_damager.reset();
    }
    m_lastUpdateTimings.lifecycleMs +=
        std::chrono::duration<double, std::milli>(Clock::now() - sectionStart).count();
}

void WorldLogic::forget(WorldObject* object) {
    m_splitDirty.erase(object);
}

void WorldLogic::queueVoxelDestruction(WorldObject* worldObject, const glm::ivec3& cell) {
    m_queuedDestructions.emplace_back(worldObject, cell);
}

void WorldLogic::processDamageImpacts(std::list<DamageImpact> damageImpacts) {
    damageForwardLoop(std::move(damageImpacts));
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
    m_mover.setShieldHitEventReplicationEnabled(enabled);
    m_damager.setShieldHitEventReplicationEnabled(enabled);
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
    if (m_weaponFiredEvents.size() >= MaxQueuedWeaponFiredEvents) {
        throw std::overflow_error("Weapon-fired event queue exceeded its limit.");
    }
    m_weaponFiredEvents.push_back({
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

std::vector<voxellancer::protocol::ShieldHitEvent>
WorldLogic::drainShieldHitEvents() {
    std::vector<voxellancer::protocol::ShieldHitEvent> events =
        m_mover.drainShieldHitEvents();
    std::vector<voxellancer::protocol::ShieldHitEvent> damageEvents =
        m_damager.drainShieldHitEvents();
    events.insert(events.end(), damageEvents.begin(), damageEvents.end());
    return events;
}

std::vector<voxellancer::protocol::WeaponFiredEvent>
WorldLogic::drainWeaponFiredEvents() {
    std::vector<voxellancer::protocol::WeaponFiredEvent> events;
    events.swap(m_weaponFiredEvents);
    return events;
}

void WorldLogic::recordProjectileImpact(Projectile& projectile, glm::vec3 position,
    glm::vec3 normal, float scale) {
    if (!m_weaponEventReplicationEnabled) return;
    if (m_projectileImpactEvents.size() >= MaxQueuedWeaponFiredEvents)
        throw std::overflow_error("Projectile-impact event queue exceeded its limit.");
    m_projectileImpactEvents.push_back({m_world.simulationTickIndex(),position,normal,scale,
        projectile.info().definitionKey()});
}
std::vector<voxellancer::protocol::ProjectileImpactEvent> WorldLogic::drainProjectileImpactEvents() {
    std::vector<voxellancer::protocol::ProjectileImpactEvent> events;
    events.swap(m_projectileImpactEvents);
    return events;
}

std::uint64_t WorldLogic::voxelCollisionPairCount() const {
    return m_voxelCollisionPairCount;
}

const WorldLogicTimings& WorldLogic::lastUpdateTimings() const {
    return m_lastUpdateTimings;
}

 DamageForwarder &WorldLogic::damageForwarder() {
    return m_damageForwarder;
 }

void WorldLogic::damageForwardLoop(std::list<DamageImpact> damageImpacts) {
    while(!damageImpacts.empty()) {
        struct PreviousVoxelHealth {
            const WorldObject* worldObject;
            float hp;
        };
        std::unordered_map<const Voxel*, PreviousVoxelHealth> previousHealth;
        for (const DamageImpact& impact : damageImpacts) {
            previousHealth.try_emplace(
                impact.voxel(),
                PreviousVoxelHealth{impact.worldObject(), impact.voxel()->hp()});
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
