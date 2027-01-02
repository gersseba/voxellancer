#pragma once

#include <list>

#include <glm/glm.hpp>

#include "world/helper/damageimpact.h"

class WorldObject;

// Shared splash damage of guns and rockets. Voxels within one cell of the point take the full damage,
// falling linearly to 0 at radius + 1. Damage only reaches a voxel through a connected chain of
// voxels closer to the point, and a voxel that is not destroyed stops what is behind it, so hull
// voxels die before the interior behind them and a strong hit digs a crater.
namespace splash {

constexpr float MaxRadius = 6.0f;

struct Params {
    glm::vec3 point;            // world space
    glm::vec3 direction;        // world space, the way the shot travels
    glm::ivec3 hitCell;         // the voxel that was struck; it always takes the full damage
    float damage = 0;           // total damage, shared over every voxel a full splash of this radius and cone covers
    float radius = 0;           // in cells; clamped to MaxRadius
    float coneDegrees = 360;    // only voxels inside this cone around the direction are reached
    float carry = 1;            // share of the leftover damage passed on behind a destroyed voxel
    float armorScale = 1;       // damage factor against armored voxels
};

// Moves the blast up to `depth` cells into the hull along its direction, to the last voxel on the way.
void burrow(const WorldObject& target, Params& params, float depth);

// Sum of the falloff weights of all voxels a splash of this radius and cone covers in open space.
// The per-voxel damage at the core is the total damage divided by it (1 for radius 0).
float normalization(float radius, float coneDegrees);

// Voxels destroyed along the shot axis in a block of voxels with the given hit points.
float estimateDepth(float damage, float radius, float coneDegrees, float carry, float voxelHp = 50.0f);

// One impact per damaged voxel. The damage never exceeds a voxel's remaining hit points.
std::list<DamageImpact> spread(WorldObject* target, const Params& params, bool resolved, bool forward);

}
