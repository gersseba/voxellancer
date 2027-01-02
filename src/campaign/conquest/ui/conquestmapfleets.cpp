#include "conquestmapfleets.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "campaign/conquest/conquestsession.h"
#include "conquestmapspace.h"

namespace conquest::mapfleets {

float shipSpan(float zoom) { return 0.047f * std::clamp(std::pow(zoom / 2.2f, 0.4f), 0.75f, 1.35f); }

float classFactor(const std::string& archetype) {
    if (archetype == "Battleship") return 1.9f;
    if (archetype == "Corvette" || archetype == "Freighter") return 1.4f;
    if (archetype == "Gunship" || archetype == "Miner") return 1.2f;
    if (archetype == "Fighter" || archetype == "Courier") return 0.9f;
    return 1.0f;
}

float shipFade(float zoom) { return std::clamp((zoom - 0.5f) / 0.2f, 0.0f, 1.0f); }

const HullInfo& leadHull(const ConquestSession& session, FleetId id) {
    if (session.playerFleet() == id && !session.ships().empty()) return hullInfo(session.ships().front().hull);
    const auto* fleet = session.world().fleet(id);
    return hullInfo(!fleet || fleet->ships.empty() ? std::uint8_t(0) : fleet->ships.front().hull);
}

std::map<FleetId, glm::vec2> places(const ConquestSession& session) {
    // An emblem with its count, which is all there is of a fleet far out, needs this much room.
    constexpr float EmblemRoom = 0.034f, FightRoom = 1.7f;
    // The count stands under the ship, so fleets need more room above each other than side by side.
    const glm::vec2 metric(1.0f, 0.62f);
    struct Spot {
        FleetId id;
        glm::vec2 position;
        float room;
        std::uint32_t engagement;
        bool pinned;
    };
    const float zoom = session.viewZoom(), toScreen = zoom * mapspace::Scale;
    const float span = shipSpan(zoom), fade = shipFade(zoom);
    const auto own = session.playerFleet();
    std::vector<Spot> spots;
    for (const auto& entry : session.world().fleets()) {
        const auto& fleet = entry.second;
        if (fleet.docked || !session.fleetVisible(entry.first)) continue;
        const float room = glm::mix(EmblemRoom, span * classFactor(leadHull(session, entry.first).archetype), fade);
        // Fleets on the very same spot part in a direction of their own that never changes.
        const float angle = float(entry.first) * 2.4f;
        const bool pinned = own == entry.first;
        const auto nudge = pinned ? glm::vec2(0) : glm::vec2(std::cos(angle), std::sin(angle)) * 0.003f;
        spots.push_back({entry.first, fleet.position * toScreen + nudge, room, std::uint32_t(fleet.engagement), pinned});
    }
    const auto fighting = [&](const Spot& a, const Spot& b) {
        if (a.engagement && a.engagement == b.engagement) return true;
        for (const auto& combat : session.world().pendingCombats())
            if ((combat.first == a.id && combat.second == b.id) || (combat.first == b.id && combat.second == a.id)) return true;
        return false;
    };
    for (int pass = 0; pass < 24; ++pass) {
        bool moved = false;
        for (std::size_t i = 0; i < spots.size(); ++i)
            for (std::size_t j = i + 1; j < spots.size(); ++j) {
                auto& a = spots[i];
                auto& b = spots[j];
                const glm::vec2 delta = (b.position - a.position) * metric;
                // Opponents keep a gap between them that their shots can cross.
                const float widest = (a.room + b.room) * 0.55f * FightRoom;
                if (std::abs(delta.x) > widest || std::abs(delta.y) > widest) continue;
                const float room = fighting(a, b) ? widest : widest / FightRoom;
                const float distance = glm::length(delta);
                if (distance >= room) continue;
                const glm::vec2 apart = (distance > 1e-5f ? delta / distance : glm::vec2(1, 0)) * (room - distance) / metric;
                const float share = a.pinned ? 0.0f : b.pinned ? 1.0f : 0.5f;
                a.position -= apart * share;
                b.position += apart * (1.0f - share);
                moved = true;
            }
        if (!moved) break;
    }
    std::map<FleetId, glm::vec2> result;
    for (const auto& spot : spots) result[spot.id] = spot.pinned ? session.world().fleet(spot.id)->position : spot.position / toScreen;
    return result;
}

}
