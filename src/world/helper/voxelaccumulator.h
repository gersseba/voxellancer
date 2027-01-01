#pragma once

#include <list>
#include <unordered_map>

class Voxel;

// Merges what hits the same voxel. The result keeps the order in which the voxels were first hit, because what
// follows from it must not depend on memory addresses.
template<typename Accumulatable>
class VoxelAccumulator
{
public:
    void clear();
    void parse(const Accumulatable& accumulatable);
    void parse(const std::list<Accumulatable>& accumulatables);
    void dontAffect(const std::list<Voxel*>& voxels);

    std::list<Accumulatable>& accumulatables();


protected:
    std::list<Accumulatable> m_accumulatables;
    std::unordered_map<const Voxel*, typename std::list<Accumulatable>::iterator> m_byVoxel;
};

#include "voxelaccumulator.inl"
