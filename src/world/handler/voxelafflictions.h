#pragma once

#include <cstdint>
#include <list>
#include <map>

#include <glm/glm.hpp>

#include "utils/cellorder.h"
#include "world/helper/damageimpact.h"

class World;
class WorldObject;

/**
 * What the shots of modded guns leave on the voxels they hit: the marks of Painter guns, and acid that
 * keeps eating at the voxel. Kept by entity id and cell, so a voxel that is gone simply drops out.
 */
class VoxelAfflictions {
public:
    explicit VoxelAfflictions(World& world);

    void paint(WorldObject& object, const glm::ivec3& cell);
    bool painted(const WorldObject& object, const glm::ivec3& cell) const;
    // Adds damage that is dealt over the next gear::CorrosionSeconds; a further hit restarts that time.
    void corrode(WorldObject& object, const glm::ivec3& cell, float damage);

    // Lets the time pass; returns the damage that is due, at most one impact per voxel.
    std::list<DamageImpact> update(float deltaSec);

private:
    struct State {
        float paintLeft = 0;
        float corrosion = 0;        // damage still to be dealt
        float corrosionLeft = 0;    // and the seconds it takes
    };
    struct CellLess {
        bool operator()(const glm::ivec3& a, const glm::ivec3& b) const { return cellLess(a, b); }
    };
    State& state(const WorldObject& object, const glm::ivec3& cell);

    World& m_world;
    // Ordered, as the simulation must run the same everywhere.
    std::map<std::uint64_t, std::map<glm::ivec3, State, CellLess>> m_states;
    float m_sinceStep = 0;
};
