#pragma once

#include <cstdint>
#include <list>
#include <map>

class WorldObject;

class GarbageCollector
{
public:
    void check(const std::map<std::uint64_t, WorldObject*>& worldObjects);
   //void applyOnGarbageHooks();

    std::list<WorldObject*> &garbageVoxelClusters();


protected:
    std::list<WorldObject*> m_garbageVoxelClusters;
};

