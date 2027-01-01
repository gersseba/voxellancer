#pragma once

#include <unordered_map>
#include <vector>
#include <list>
#include <memory>

#include "scripting/scriptable.h"

#include "utils/handle/handleowner.h"

#include "voxel/voxelcluster.h"

#include "defeatcause.h"


class CollisionDetector;
class EngineVoxel;
class HardpointVoxel;
class CockpitVoxel;
class FuelVoxel;
class CollisionFilter;
class Physics;
class WorldObjectInfo;
class VoxelCollision;
class World;
class WorldObjectComponents;
class ComponentsInfo;

enum class SpawnState {
    None,
    SpawnScheduled,
    Spawned,
    Rejected,
    RemovalScheduled,
};

enum class WorldObjectType {
    Ship        = 1 << 0,
    Bullet      = 1 << 1,
    Rocket      = 1 << 2,
    Other       = 1 << 3
};

/**
 * A WorldObject is an Object in our World. Being the second level in the object hierarchy,
 * it adds CollisionDetection, Physics and SpecialVoxels aka WorldObjectComponents
 */
class WorldObject : public VoxelCluster, public Scriptable, public HandleOwner {
public:
    WorldObject();
    WorldObject(const Transform& transform);
    virtual ~WorldObject();

    virtual WorldObjectType objectType() const;

    SpawnState spawnState() const;
    void setSpawnState(SpawnState spawnState);

    CollisionFilter& collisionFilter();
    void setCollisionFilter(CollisionFilter* collisionFilter);

    CollisionDetector& collisionDetector();

    Physics& physics();
    const Physics& physics() const;

    WorldObjectInfo& info();
    World* world() const;
    void setWorld(World& world);

    WorldObjectComponents& components();
    const WorldObjectComponents& components() const;

    virtual void update(float deltaSec);

    virtual void addVoxel(Voxel* voxel) override;
    virtual void removeVoxel(Voxel* voxel) override;

    // Hit points left as a share of the undamaged object. Voxels that were shot off count as zero.
    // The sum is kept until a voxel is added, removed or damaged.
    float hullFraction() const;
    void invalidateHullFraction() { m_hullFractionValid = false; }

    // Share of the voxels this object started with that it has lost.
    float lostVoxelFraction() const;
    // Why the object is beaten and turns into a wreck; only ships can be.
    virtual DefeatCause defeat() const { return DefeatCause::None; }

    std::unordered_map<glm::ivec3, Voxel*> cockpitVoxels();
    void addCockpitVoxel(const glm::ivec3& cell);
    bool areCockpitVoxelsDestroyed();

    void updateTransformAndGeode(const glm::vec3& position, const glm::quat& orientation);

    virtual void onCollision();
    virtual void onSpawnFail();
    //virtual void onWrecked();

    float collisionFieldOfDamage() const;
    // Fixed damage this object deals to what it collides with (a rocket warhead); 0 = from the physical impact.
    float warheadDamage() const { return m_warheadDamage; }
    void setWarheadDamage(float damage) { m_warheadDamage = damage; }
    // Splash radius of the warhead in voxel cells.
    float splashRadius() const { return m_splashRadius; }
    void setSplashRadius(float radius) { m_splashRadius = radius; }
    void setCollisionFieldOfDamage(float collisionFieldOfDamage);

    virtual bool passiveForCollisionDetection();
    

protected:
    std::unique_ptr<CollisionFilter> m_collisionFilter;
    std::unique_ptr<CollisionDetector> m_collisionDetector;
    std::unique_ptr<Physics> m_physics;
    std::unique_ptr<WorldObjectInfo> m_info;
    std::unique_ptr<WorldObjectComponents> m_components;
    
    std::unordered_map<glm::ivec3, Voxel*> m_cockpitVoxels;
    bool m_cockpitVoxelsDestroyed;
    float m_collisionFieldOfDamage;
    float m_warheadDamage = 0.0f;
    float m_splashRadius = 0.0f;
    // Hit points, at full health, of the voxels this object has lost.
    float m_lostHull = 0.0f;
    std::size_t m_lostVoxels = 0;
    mutable float m_hullFraction = 0.0f;
    mutable bool m_hullFractionValid = false;
    SpawnState m_spawnState;
    World* m_world = nullptr;
};
