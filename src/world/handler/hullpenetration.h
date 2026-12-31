#pragma once

#include <list>

#include <glm/glm.hpp>

#include "world/helper/damageimpact.h"

class Voxel;
class WorldObject;
struct WeaponProfile;

/**
 * Damage of a shot that is not a blast: it hits one voxel and, if that breaks and the weapon has a
 * propagation radius, hands on what is left to the voxels exposed behind it (see
 * doc/6_weapons_and_shields_concept.md). `budget` is the share of a full shot that arrives.
 */
std::list<DamageImpact> penetrateHull(WorldObject& target, Voxel& hit, const WeaponProfile& profile,
    float budget, const glm::vec3& point, const glm::vec3& direction);
