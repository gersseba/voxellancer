#pragma once

#include <cstdint>
#include <list>
#include <map>
#include <optional>
#include <utility>
#include <vector>
#include <unordered_set>

#include "collision/shieldcontact.h"
#include "collision/voxelcollision.h"
#include "physics/impulse.h"

class World;
class WorldObject;
class Projectile;
class Shield;
class WorldTreeGeode;
class Transform;

class Mover
{
public:
    explicit Mover(World& world);

    void moveWorldObjects(float deltaSec);
    void moveProfiledProjectiles(float deltaSec);
    void applyShieldHullImpacts();
    std::optional<std::pair<WorldObject*,ShieldContact>> findShieldContact(
        WorldObject& moving, const Transform& start, const Transform& end,
        const std::unordered_set<WorldTreeGeode*>& candidates);
    void resolveShieldContact(WorldObject& moving, WorldObject& other, const ShieldContact& contact);

    std::list<VoxelCollision>& voxelCollisions();

protected:
    World& m_world;
    std::list<VoxelCollision> m_voxelCollisions;
    using ContactPair = std::pair<std::uint64_t,std::uint64_t>;
    std::map<ContactPair,unsigned> m_previousShieldContacts;
    std::map<ContactPair,unsigned> m_currentShieldContacts;
    std::map<WorldObject*,glm::vec3> m_tickAccelerations;
    float m_tickDuration = 0;
    // How far a hull-shaped shield can reach beyond the bounds its ship has in the world tree.
    float m_shieldMargin = 0;
    struct ShieldHullImpact {
        WorldObject* object;
        glm::ivec3 cell;
        glm::vec3 direction;
        float damage;
        float fieldOfDamage;
    };
    std::vector<ShieldHullImpact> m_shieldHullImpacts;
    ContactPair contactPair(WorldObject& a, WorldObject& b) const;
    // A shield (then `shield` is set) or a voxel on the way of a projectile.
    struct ProjectileContact {
        float time;
        WorldObject* object;
        glm::ivec3 cell;
        Shield* shield;
    };
    void moveProfiledProjectile(Projectile& projectile, float deltaSec, unsigned impacts = 0);
    // Everything the projectile meets between the points, in the order it gets there.
    std::vector<ProjectileContact> projectileContacts(
        Projectile& projectile, const glm::vec3& start, const glm::vec3& end);

    void interceptShieldHits(
        const std::vector<std::pair<WorldObject*, glm::vec3>>&
            projectileStartPositions
    );
};
