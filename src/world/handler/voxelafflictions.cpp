#include "voxelafflictions.h"

#include <algorithm>

#include "equipment/gear.h"
#include "voxel/voxel.h"
#include "world/world.h"
#include "worldobject/worldobject.h"

namespace {
    // Damage is dealt in steps: every one is an event for each client.
    constexpr float StepSeconds = 0.5f;
}

VoxelAfflictions::VoxelAfflictions(World& world):
    m_world(world)
{
}

VoxelAfflictions::State& VoxelAfflictions::state(const WorldObject& object, const glm::ivec3& cell) {
    return m_states[entityIdKey(m_world.entityId(&object).value())][cell];
}

void VoxelAfflictions::paint(WorldObject& object, const glm::ivec3& cell) {
    state(object, cell).paintLeft = gear::PaintSeconds;
}

bool VoxelAfflictions::painted(const WorldObject& object, const glm::ivec3& cell) const {
    if (m_states.empty()) return false;
    const auto states = m_states.find(entityIdKey(m_world.entityId(&object).value()));
    if (states == m_states.end()) return false;
    const auto found = states->second.find(cell);
    return found != states->second.end() && found->second.paintLeft > 0;
}

void VoxelAfflictions::corrode(WorldObject& object, const glm::ivec3& cell, float damage) {
    if (damage <= 0) return;
    auto& entry = state(object, cell);
    entry.corrosion += damage;
    entry.corrosionLeft = gear::CorrosionSeconds;
}

std::list<DamageImpact> VoxelAfflictions::update(float deltaSec) {
    std::list<DamageImpact> impacts;
    if (m_states.empty()) {
        m_sinceStep = 0;
        return impacts;
    }
    m_sinceStep += deltaSec;
    if (m_sinceStep < StepSeconds) return impacts;
    const float step = m_sinceStep;
    m_sinceStep = 0;

    const auto& objects = m_world.worldObjectsById();
    for (auto entry = m_states.begin(); entry != m_states.end();) {
        const auto object = objects.find(entry->first);
        auto& states = entry->second;
        if (object == objects.end()) states.clear();
        for (auto it = states.begin(); it != states.end();) {
            auto& state = it->second;
            Voxel* voxel = object->second->voxel(it->first);
            state.paintLeft -= step;
            if (voxel && state.corrosion > 0) {
                const float damage = state.corrosion * std::min(1.0f, step / state.corrosionLeft);
                state.corrosion -= damage;
                state.corrosionLeft -= step;
                if (state.corrosionLeft <= 0) state.corrosion = 0;
                impacts.emplace_back(object->second, voxel, glm::vec3(0, 0, damage), 0.0f, true);
                impacts.back().setNoForward();
                impacts.back().setLingering();
            }
            if (!voxel || (state.paintLeft <= 0 && state.corrosion <= 0)) it = states.erase(it);
            else ++it;
        }
        if (states.empty()) entry = m_states.erase(entry);
        else ++entry;
    }
    return impacts;
}
