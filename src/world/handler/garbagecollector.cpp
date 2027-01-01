#include "garbagecollector.h"

#include "worldobject/worldobject.h"

void GarbageCollector::check(const std::map<std::uint64_t, WorldObject*>& worldObjects) {
    m_garbageVoxelClusters.clear();
    for (const auto& entry : worldObjects) {
        if (entry.second->voxelMap().size() == 0)
            m_garbageVoxelClusters.push_back(entry.second);
    }
}

std::list<WorldObject*> &GarbageCollector::garbageVoxelClusters() {
    return m_garbageVoxelClusters;
}

