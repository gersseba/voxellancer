#include "conquestsession.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <sstream>
#include <stdexcept>

#include "conquestbattle.h"
#include "conquestsessiondetail.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    // The map opens close on the home planet. Stations and moons show above StationZoom (hysteresis keeps
    // the voxel models from being rebuilt while the zoom hovers around it).
    constexpr float StartZoom = 2.2f, StationZoom = 1.2f, ZoomHysteresis = 0.15f;
    // A fleet is seen from SightBase plus SightPerRating times the square root of its rating (map units;
    // the whole system is about one unit wide).
    // Fractions of the sight range: fully seen at RevealFull, details known at KnownAt.
    constexpr float RevealFull = 0.75f, KnownAt = 0.5f;
    constexpr float SightBase = 0.22f, SightPerRating = 0.1f;
}

void ConquestSession::zoomView(float factor) { setZoom(m_zoomTarget * factor); }

void ConquestSession::setZoom(float zoom) { m_zoomTarget = std::clamp(zoom, MinZoom, MaxZoom); }

void ConquestSession::panView(glm::vec2 delta) {
    m_pan = glm::clamp(m_pan + delta, glm::vec2(-1.5f), glm::vec2(1.5f));
}

void ConquestSession::resetView() {
    m_viewReady = true;
    m_pan = glm::vec2(0);
    m_viewZoom = m_zoomTarget = StartZoom;
    m_detailed = true;
    const auto fleet = playerFleet();
    m_viewCenter = fleet ? m_world.fleet(*fleet)->position : glm::vec2(0);
}

bool ConquestSession::nodeShown(const Node& node) const {
    if (m_detailed) return true;
    // Everything that orbits a planet, or a moon of one, only shows once the map zooms in on it.
    for (const auto* parent = m_world.node(node.orbit.parent); parent; parent = m_world.node(parent->orbit.parent))
        if (parent->kind == NodeKind::Planet) return false;
    return true;
}

float ConquestSession::sightRange(const Fleet& fleet) {
    return SightBase + SightPerRating * std::sqrt(fleetRating(fleet.ships));
}

// Nebulas and other biomes shorten the distance a fleet inside can be seen from.
float ConquestSession::sightOf(const Fleet& fleet) const {
    return sightRange(fleet) * m_world.concealmentAt(fleet.position);
}

float ConquestSession::revealOf(float distance, float range) {
    return std::clamp((1.0f - distance / range) / (1.0f - RevealFull), 0.0f, 1.0f);
}

float ConquestSession::fleetReveal(FleetId id) const {
    const auto own = playerFleet();
    const auto* fleet = m_world.fleet(id);
    if (!fleet) return 0.0f;
    if (!own || id == *own || id == m_contact) return 1.0f;
    // Fights the player is part of stay in view; other fights are only seen from within detection range.
    for (const auto& combat : m_world.pendingCombats())
        if ((combat.first == id && combat.second == *own) || (combat.second == id && combat.first == *own)) return 1.0f;
    for (const auto& engagement : m_world.engagements()) {
        bool involvesPlayer = false, involvesFleet = false;
        for (const auto& side : engagement.sides)
            for (const auto& member : side) {
                involvesPlayer |= member.fleet == *own;
                involvesFleet |= member.fleet == id;
            }
        if (involvesPlayer && involvesFleet) return 1.0f;
    }
    return revealOf(glm::length(fleet->position - m_world.fleet(*own)->position), sightOf(*fleet));
}

bool ConquestSession::fleetKnown(FleetId id) const {
    const auto own = playerFleet();
    const auto* fleet = m_world.fleet(id);
    if (!fleet || !own || id == *own || id == m_contact) return fleet != nullptr;
    for (const auto& combat : m_world.pendingCombats())
        if (combat.first == id || combat.second == id) return true;
    for (const auto& engagement : m_world.engagements())
        for (const auto& side : engagement.sides)
            for (const auto& member : side)
                if (member.fleet == id) return true;
    return glm::length(fleet->position - m_world.fleet(*own)->position) <= sightOf(*fleet) * KnownAt;
}

// Zoomed out the camera rests on the sun; zoomed in it follows the player's fleet.
void ConquestSession::updateView(float deltaSeconds) {
    const float k = std::min(1.0f, deltaSeconds * 4.0f);
    m_viewZoom *= std::pow(m_zoomTarget / m_viewZoom, k);
    if (!m_detailed && m_viewZoom > StationZoom + ZoomHysteresis) m_detailed = true;
    if (m_detailed && m_viewZoom < StationZoom - ZoomHysteresis) m_detailed = false;
    const auto fleet = playerFleet();
    const glm::vec2 ours = fleet ? m_world.fleet(*fleet)->position + m_pan : glm::vec2(0);
    const float follow = std::clamp((m_viewZoom - MinZoom) / (StationZoom - MinZoom), 0.0f, 1.0f);
    m_viewCenter = glm::mix(m_viewCenter, glm::mix(glm::vec2(0), ours, follow), k);
}

}
