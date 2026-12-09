#pragma once

#include <algorithm>
#include <optional>
#include <vector>

#include "protocol/serverprotocol.h"

struct TargetCandidate {
    voxellancer::protocol::EntityId id;
    float distance;
    float crosshairCosine; // 1 when the target is straight along the crosshair.
};

// Steps through candidates ordered by distance. Without a (still present) current target it
// returns the nearest one.
inline std::optional<voxellancer::protocol::EntityId> cycleTarget(
    std::vector<TargetCandidate> candidates,
    const std::optional<voxellancer::protocol::EntityId>& current, int step) {
    if (candidates.empty()) return std::nullopt;
    std::sort(candidates.begin(), candidates.end(),
        [](const auto& a, const auto& b) { return a.distance < b.distance; });
    const auto found = current ? std::find_if(candidates.begin(), candidates.end(),
        [&](const auto& c) { return c.id == *current; }) : candidates.end();
    if (found == candidates.end()) return candidates.front().id;
    const int count = static_cast<int>(candidates.size());
    const int index = static_cast<int>(found - candidates.begin());
    return candidates[((index + step) % count + count) % count].id;
}

inline std::optional<voxellancer::protocol::EntityId> targetNearestCrosshair(
    const std::vector<TargetCandidate>& candidates) {
    const auto best = std::max_element(candidates.begin(), candidates.end(),
        [](const auto& a, const auto& b) { return a.crosshairCosine < b.crosshairCosine; });
    if (best == candidates.end()) return std::nullopt;
    return best->id;
}
