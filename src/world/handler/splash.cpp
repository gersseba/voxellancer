#include "splash.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "utils/cellorder.h"
#include "voxel/voxel.h"
#include "worldobject/worldobject.h"

namespace splash {

namespace {
    struct Candidate {
        glm::ivec3 cell;
        float distance;
    };
}

namespace {
    float falloffAt(float distance, float radius) {
        return distance <= 1.0f || radius <= 0 ? 1.0f : std::max(0.0f, 1.0f - (distance - 1.0f) / radius);
    }
}

void burrow(const WorldObject& target, Params& params, float depth) {
    if (glm::length(params.direction) <= 1e-6f) return;
    const glm::vec3 axis = glm::normalize(glm::inverse(target.transform().orientation()) * params.direction);
    const glm::vec3 start(params.hitCell);
    const auto& voxels = target.voxelMap();
    for (float step = 0.5f; step <= depth; step += 0.5f) {
        const glm::ivec3 cell(glm::round(start + axis * step));
        if (voxels.find(cell) != voxels.end()) params.hitCell = cell;
    }
    params.point = target.transform().applyTo(glm::vec3(params.hitCell));
}

float normalization(float radius, float coneDegrees) {
    radius = std::min(std::max(radius, 0.0f), MaxRadius);
    const float reach = radius + 1.0f;
    const float cosHalf = std::cos(glm::radians(coneDegrees * 0.5f));
    const int span = static_cast<int>(std::ceil(reach));
    float sum = 0;
    for (int z = -span; z <= span; ++z) for (int y = -span; y <= span; ++y) for (int x = -span; x <= span; ++x) {
        const glm::vec3 offset(x, y, z);
        const float distance = glm::length(offset);
        if (distance >= reach) continue;
        if (distance > 1.0f && coneDegrees < 360 && glm::dot(offset / distance, glm::vec3(0, 0, -1)) < cosHalf) continue;
        sum += falloffAt(distance, radius);
    }
    return std::max(sum, 1.0f);
}

float estimateDepth(float damage, float radius, float coneDegrees, float carry, float voxelHp) {
    radius = std::min(std::max(radius, 0.0f), MaxRadius);
    const float core = damage / normalization(radius, coneDegrees);
    float cap = std::numeric_limits<float>::max();
    for (int k = 0; k <= static_cast<int>(radius) + 1; ++k) {
        const float incoming = std::min(core * falloffAt(static_cast<float>(k), radius), cap);
        if (incoming < voxelHp) return k + incoming / voxelHp;
        cap = (incoming - voxelHp) * carry;
    }
    return radius + 1.0f;
}

std::list<DamageImpact> spread(WorldObject* target, const Params& params, bool resolved, bool forward) {
    std::list<DamageImpact> impacts;
    if (params.damage <= 0) return impacts;
    const float core = params.damage / normalization(params.radius, params.coneDegrees);
    const float radius = std::min(std::max(params.radius, 0.0f), MaxRadius);
    const float reach = radius + 1.0f;
    const glm::vec3 local = target->transform().inverseApplyTo(params.point);
    const glm::vec3 axis = glm::length(params.direction) > 1e-6f
        ? glm::normalize(glm::inverse(target->transform().orientation()) * params.direction) : glm::vec3(0, 0, -1);
    const float cosHalf = std::cos(glm::radians(params.coneDegrees * 0.5f));
    const auto& voxels = target->voxelMap();

    const glm::ivec3 low = glm::ivec3(glm::floor(local - reach));
    const glm::ivec3 size = glm::ivec3(glm::ceil(local + reach)) - low + glm::ivec3(1);
    const auto index = [&](const glm::ivec3& cell) {
        const glm::ivec3 o = cell - low;
        return (o.z * size.y + o.y) * size.x + o.x;
    };
    std::vector<Candidate> candidates;
    for (int z = 0; z < size.z; ++z) for (int y = 0; y < size.y; ++y) for (int x = 0; x < size.x; ++x) {
        const glm::ivec3 cell = low + glm::ivec3(x, y, z);
        if (voxels.find(cell) == voxels.end()) continue;
        const glm::vec3 offset = glm::vec3(cell) - local;
        const float distance = glm::length(offset);
        const bool hit = cell == params.hitCell;
        if (!hit && distance >= reach) continue;
        if (!hit && distance > 1.0f && params.coneDegrees < 360 && glm::dot(offset / distance, axis) < cosHalf) continue;
        candidates.push_back({cell, distance});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (a.distance != b.distance) return a.distance < b.distance;
        return cellLess(a.cell, b.cell);
    });

    // pass[cell] is the damage left to hand on behind that voxel; -1 marks a voxel not reached.
    std::vector<float> pass(static_cast<std::size_t>(size.x) * size.y * size.z, -1.0f);
    // Exposed voxels face the blast through an empty cell, so the blast also flows sideways along such a surface.
    std::vector<char> surface(pass.size(), 0);
    static const glm::ivec3 faces[6] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    const auto exposed = [&](const Candidate& candidate) {
        for (const auto& face : faces) {
            const glm::ivec3 next = candidate.cell + face;
            if (voxels.find(next) == voxels.end() && glm::dot(glm::vec3(face), -axis) > 0.3f) return true;
        }
        return false;
    };
    const auto inBox = [&](const glm::ivec3& cell) {
        const glm::ivec3 o = cell - low;
        return o.x >= 0 && o.y >= 0 && o.z >= 0 && o.x < size.x && o.y < size.y && o.z < size.z;
    };
    for (const auto& candidate : candidates) {
        float cap = -1.0f;
        const bool open = exposed(candidate);
        if (candidate.distance <= 1.0f || candidate.cell == params.hitCell) {
            cap = std::numeric_limits<float>::max();
        } else {
            for (int dz = -1; dz <= 1; ++dz) for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                const glm::ivec3 next = candidate.cell + glm::ivec3(dx, dy, dz);
                if (!(dx || dy || dz) || !inBox(next)) continue;
                cap = std::max(cap, open && surface[index(next)] ? std::numeric_limits<float>::max() : pass[index(next)]);
            }
        }
        if (cap > 0 && open) surface[index(candidate.cell)] = 1;
        if (cap <= 0) { if (cap == 0) pass[index(candidate.cell)] = 0; continue; }
        Voxel* voxel = voxels.find(candidate.cell)->second;
        const float falloff = falloffAt(candidate.distance, radius);
        const float incoming = std::min(core * falloff * (voxel->armored() ? params.armorScale : 1.0f), cap);
        if (incoming <= 1e-4f) { pass[index(candidate.cell)] = 0; continue; }
        const float damage = std::min(incoming, voxel->hp());
        pass[index(candidate.cell)] = std::max(0.0f, incoming - voxel->hp()) * params.carry;
        const glm::vec3 worldDirection = glm::length(params.direction) > 1e-6f ? glm::normalize(params.direction) : glm::vec3(0, 0, -1);
        impacts.emplace_back(target, voxel, worldDirection * damage, 0.0f, resolved);
        impacts.back().setDamage(damage);
        if (!forward) impacts.back().setNoForward();
    }
    return impacts;
}

}
