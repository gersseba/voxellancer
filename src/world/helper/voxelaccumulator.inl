#pragma once

template<typename Accumulatable>
void VoxelAccumulator<Accumulatable>::clear() {
    m_byVoxel.clear();
    m_accumulatables.clear();
}

template<typename Accumulatable>
void VoxelAccumulator<Accumulatable>::parse(const Accumulatable& accumulatable) {
    const auto known = m_byVoxel.find(accumulatable.voxel());
    if (known != m_byVoxel.end()) {
        known->second->add(accumulatable);
        return;
    }
    m_byVoxel.emplace(accumulatable.voxel(), m_accumulatables.insert(m_accumulatables.end(), accumulatable));
}

template<typename Accumulatable>
void VoxelAccumulator<Accumulatable>::parse(const std::list<Accumulatable> &accumulatables) {
    for(const Accumulatable& accumulatable : accumulatables) {
        parse(accumulatable);
    }
}

template<typename Accumulatable>
void VoxelAccumulator<Accumulatable>::dontAffect(const std::list<Voxel*>& voxels) {
    for (const Voxel* voxel : voxels) {
        const auto known = m_byVoxel.find(voxel);
        if (known == m_byVoxel.end()) continue;
        m_accumulatables.erase(known->second);
        m_byVoxel.erase(known);
    }
}

template<typename Accumulatable>
std::list<Accumulatable>& VoxelAccumulator<Accumulatable>::accumulatables() {
    return m_accumulatables;
}
