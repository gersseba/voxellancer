#include "conquestmaplighting.h"

#include <algorithm>

#include "conquestfactions.h"
#include "conquestsession.h"

namespace conquest {

namespace {
    // How far a base's lamp reaches, in map units; an outpost is a small light.
    constexpr float StationReach = 0.32f, OutpostReach = 0.18f;
    // A base glows warm white, tinted a little by the colours of its owner.
    constexpr glm::vec3 LampWhite{1.0f, 0.88f, 0.66f};
    constexpr float OwnerTint = 0.3f, LampIntensity = 0.8f;
}

MapLighting mapLighting(const ConquestSession& session) {
    MapLighting lighting;
    for (const auto& entry : session.world().nodes())
        if (entry.second.kind == NodeKind::Sun) lighting.sun = entry.second.position;

    struct Candidate {
        float distance;
        NodeId id;
        MapLamp lamp;
    };
    std::vector<Candidate> candidates;
    for (const auto& entry : session.world().nodes()) {
        const auto& node = entry.second;
        // What is not drawn gives no light, and a secret base is not known to the player.
        if (node.kind != NodeKind::Station || !session.nodeShown(node)) continue;
        if (node.hidden && !node.revealed) continue;
        MapLamp lamp;
        lamp.position = node.position;
        lamp.radius = node.base == BaseType::Outpost ? OutpostReach : StationReach;
        lamp.color = glm::mix(LampWhite, factionColor(node.owner), OwnerTint) * LampIntensity;
        candidates.push_back({glm::length(node.position - session.viewCenter()), entry.first, lamp});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.distance != b.distance ? a.distance < b.distance : a.id < b.id;
    });
    if (candidates.size() > MapLighting::MaxLamps) candidates.resize(MapLighting::MaxLamps);
    for (const auto& candidate : candidates) lighting.lamps.push_back(candidate.lamp);
    return lighting;
}

}
