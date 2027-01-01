#pragma once

#include <glm/glm.hpp>

#include "geometry/ray.h"
#include "geometry/voxelray.h"
#include "protocol/serverprotocol.h"


class Voxel;
class WorldObject;

struct CrosshairAim {
    glm::vec3 point;
    bool hitVoxel;
    voxellancer::protocol::EntityId object; // Whose voxel was hit, if any.
};

/**
 * Identifies the position of the voxel a worldObject is aiming at. Projectiles in flight do not count.
 */
class Aimer {
public:
    Aimer(WorldObject* worldObject);
    CrosshairAim aim(const Ray& ray);

    void setWorldObject(WorldObject* worldObject);

protected:
    WorldObject* m_worldObject;
};

