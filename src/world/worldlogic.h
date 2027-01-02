#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <set>
#include <vector>

#include "handler/mover.h"
#include "handler/damageforwarder.h"
#include "handler/damager.h"
#include "handler/voxelcollisionaccumulator.h"
#include "handler/damageimpactgenerator.h"
#include "handler/impulsegenerator.h"
#include "handler/splitter.h"
#include "handler/garbagecollector.h"
#include "handler/wrecker.h"
#include "handler/impulsor.h"
#include "handler/voxelafflictions.h"
#include "handler/voxelhangman.h"
#include "handler/splitdetector.h"
#include "helper/effecteventqueue.h"
#include "protocol/serverprotocol.h"


class World;
class WorldObject;
class Projectile;

class WorldLogic {
public:
    WorldLogic(World &world);

    void update(float deltaSecs);
    void setVoxelReplicationEnabled(bool enabled);
    void setShieldHitEventReplicationEnabled(bool enabled);
    void setWeaponEventReplicationEnabled(bool enabled);
    void recordWeaponFired(
        const WorldObject* owner,
        int group,
        const glm::ivec3& cell
    );
    void processDamageImpacts(std::list<DamageImpact> damageImpacts);
    // Destroys the voxel at the cell in the next damage phase, if it still exists then.
    void queueVoxelDestruction(WorldObject* worldObject, const glm::ivec3& cell);
    // Drops an object that is about to be deleted from the pending split checks.
    void forget(WorldObject* object);
    static constexpr float SplitIntervalSec = 0.1f;
    bool canDamage(WorldObject& object) const;
    void damageShieldContact(WorldObject& object, float damage, glm::vec3 position);
    std::vector<voxellancer::protocol::VoxelRemovalEvent>
    drainVoxelRemovalEvents();
    std::vector<voxellancer::protocol::VoxelDamageEvent>
    drainVoxelDamageEvents();
    std::vector<voxellancer::protocol::ShieldHitEvent>
    drainShieldHitEvents();
    std::vector<voxellancer::protocol::WeaponFiredEvent>
    drainWeaponFiredEvents();
    bool shieldHitEventReplicationEnabled() const { return m_shieldHitEventReplicationEnabled; }
    void recordShieldHit(const WorldObject& object, const glm::ivec3& cell,
        const glm::vec3& localPosition, std::uint32_t color, float absorbedDamage);
    void recordProjectileImpact(Projectile& projectile, glm::vec3 position,
        glm::vec3 normal, float scale);
    std::vector<voxellancer::protocol::ProjectileImpactEvent> drainProjectileImpactEvents();

    DamageForwarder &damageForwarder();
    VoxelAfflictions& afflictions() { return m_afflictions; }
    // Voxel pairs that collided since the world was created.
    std::uint64_t voxelCollisionPairCount() const { return m_voxelCollisionPairCount; }


protected:
    World &m_world;
    std::vector<std::pair<WorldObject*, glm::ivec3>> m_queuedDestructions;
    std::vector<voxellancer::protocol::VoxelRemovalEvent> m_voxelRemovalEvents;
    std::vector<voxellancer::protocol::VoxelDamageEvent> m_voxelDamageEvents;
    EffectEventQueue<voxellancer::protocol::ShieldHitEvent> m_shieldHitEvents;
    EffectEventQueue<voxellancer::protocol::WeaponFiredEvent> m_weaponFiredEvents;
    EffectEventQueue<voxellancer::protocol::ProjectileImpactEvent> m_projectileImpactEvents;
    bool m_voxelRemovalReplicationEnabled = false;
    bool m_shieldHitEventReplicationEnabled = false;
    bool m_weaponEventReplicationEnabled = false;

    Mover m_mover;
    VoxelCollisionAccumulator m_voxelCollisionAccumulator;
    ImpulseGenerator m_impulseGenerator;
    Impulsor m_impulsor;
    Damager m_damager;
    VoxelAfflictions m_afflictions;
    DamageForwarder m_damageForwarder;
    DamageImpactGenerator m_damageImpactGenerator;
    SplitDetector m_splitDetector;
    Splitter m_splitter;
    Wrecker m_wrecker;
    GarbageCollector m_garbageCollector;
    VoxelHangman m_voxelHangman;

    std::set<WorldObject*> m_splitDirty;
    float m_splitTimer = 0;
    std::uint64_t m_voxelCollisionPairCount = 0;
};
