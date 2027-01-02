#include "conquestworld.h"
#include "conquestworlddetail.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "conquestbattle.h"

#include <glm/geometric.hpp>


namespace conquest {

using namespace worlddetail;

glm::vec2 ConquestWorld::outsideBodies(glm::vec2 point) const {
    for (const auto& entry : m_nodes) {
        const auto& body = entry.second;
        if (body.radius <= 0) continue;
        const float limit = body.radius + BodyClearance;
        glm::vec2 away = point - body.position;
        const float distance = glm::length(away);
        if (distance >= limit) continue;
        away = distance > 1e-4f ? away / distance : glm::vec2(0, 1);
        point = body.position + away * limit;
    }
    return point;
}

// Bends the course around any body the straight line to the goal would cross.
glm::vec2 ConquestWorld::steer(glm::vec2 from, glm::vec2 goal, NodeId target) const {
    glm::vec2 aim = goal;
    float nearest = glm::length(goal - from);
    for (const auto& entry : m_nodes) {
        const auto& body = entry.second;
        if (body.radius <= 0 || entry.first == target) continue;
        const float limit = body.radius + BodyClearance;
        const auto line = goal - from;
        const float length = glm::length(line);
        if (length < 1e-4f) continue;
        const auto direction = line / length;
        const float along = glm::dot(body.position - from, direction);
        if (along <= 0 || along >= length + limit) continue;
        const auto closest = from + direction * std::min(along, length);
        const auto offset = closest - body.position;
        if (glm::length(offset) >= limit || along >= nearest) continue;
        glm::vec2 side = glm::length(offset) > 1e-4f ? glm::normalize(offset)
            : glm::vec2(-direction.y, direction.x);
        aim = body.position + side * limit * 1.2f;
        nearest = along;
    }
    return aim;
}

float ConquestWorld::flyToward(Fleet& fleet, glm::vec2 aim, float runway, float seconds, float boost, bool brake) const {
    const float top = std::max(fleet.speed * boost, 1e-5f);
    const float handling = std::max(fleetHandling(fleet.ships), 0.05f);
    const float acceleration = fleet.speed / (AccelerationSeconds / handling);
    const float radius = TurnRadius / handling;

    const auto toAim = aim - fleet.position;
    const float aimLength = glm::length(toAim);
    float error = 0;
    if (aimLength > 1e-4f) {
        const auto wanted = toAim / aimLength;
        error = std::atan2(fleet.heading.x * wanted.y - fleet.heading.y * wanted.x, glm::dot(fleet.heading, wanted));
        const float turn = std::clamp(error, -std::max(fleet.current, 0.3f * top) / radius * seconds,
            std::max(fleet.current, 0.3f * top) / radius * seconds);
        const float c = std::cos(turn), s = std::sin(turn);
        fleet.heading = glm::normalize(glm::vec2(fleet.heading.x * c - fleet.heading.y * s, fleet.heading.x * s + fleet.heading.y * c));
        error -= turn;
    }

    // Slow down for sharp turns and, when asked, to stop right at the end of the runway.
    float target = top * std::max(0.3f, std::cos(std::min(std::abs(error), 1.5f)));
    if (brake) target = std::min(target, std::max(CrawlShare * top, std::sqrt(2 * acceleration * BrakeFactor * std::max(runway, 0.0f))));
    if (fleet.current < target) fleet.current = std::min(target, fleet.current + acceleration * seconds);
    else fleet.current = std::max(target, fleet.current - acceleration * BrakeFactor * seconds);
    fleet.current = std::min(fleet.current, top);

    float step = fleet.current * seconds;
    if (brake) step = std::min(step, std::max(runway, 0.0f));
    fleet.position = outsideBodies(fleet.position + fleet.heading * step);
    return step;
}

void ConquestWorld::arrive(Fleet& fleet) {
    fleet.moving = false;
    fleet.current = 0;
    NodeId node = fleet.follow;
    if (!node) {
        float best = 1e9f;
        for (const auto& entry : m_nodes) {
            if (entry.second.kind == NodeKind::Sun) continue;
            const float distance = glm::length(entry.second.dockPoint() - fleet.position);
            if (distance <= arriveRange(entry.second.kind) + 0.03f && distance < best) { best = distance; node = entry.first; }
        }
    }
    fleet.follow = 0;
    fleet.at = node;
    if (node) fleet.offset = fleet.position - m_nodes.at(node).dockPoint();
    if (node && !fleet.player) unloadConvoy(fleet, node);
    if (node && !fleet.player && !fleet.ward && fleet.mission == Mission::None && dockable(m_nodes.at(node).kind)) startDocking(fleet);
    emit(EventKind::Arrived, fleet.id, node);
}

void ConquestWorld::startDocking(Fleet& fleet) {
    fleet.dockProgress = 1e-3f;
    fleet.docked = false;
    // The fleet stays docked a while after the docking itself.
    fleet.restTimer = DockSeconds + 6.0f + float(m_random() % 100) * 0.1f;
}

void ConquestWorld::advanceFleet(Fleet& fleet, float seconds) {
    if (fleet.state == FleetState::InCombat) { fleet.current = 0; return; }
    fleet.grace = std::max(0.0f, fleet.grace - seconds);
    if (fleet.joining) {
        // Heading for a fight to take part in it.
        glm::vec2 where = fleet.position;
        bool found = false;
        for (const auto& engagement : m_engagements) if (engagement.id == fleet.joining) { where = engagement.position; found = true; }
        for (const auto& combat : m_combats) if (combat.id == fleet.joining) { where = combat.position; found = true; }
        if (!found) fleet.joining = 0;
        else {
            const auto delta = where - fleet.position;
            const float distance = glm::length(delta);
            if (distance > JoinRange * 0.5f) {
                flyToward(fleet, where, distance - JoinRange * 0.5f, seconds, 1.3f, true);
            }
            return;
        }
    }
    if (fleet.guard) {
        const auto ward = m_fleets.find(fleet.guard);
        if (ward == m_fleets.end() || ward->second.docked || ward->second.dockProgress > 0) {
            fleet.guard = 0;
            fleet.moving = false;
        } else {
            const auto delta = ward->second.position + fleet.guardSlot - fleet.position;
            const float distance = glm::length(delta);
            if (distance > 0.005f) {
                flyToward(fleet, ward->second.position + fleet.guardSlot, distance, seconds, 1.3f, true);
            }
            fleet.at = 0;
            return;
        }
    }
    if (fleet.roaming && fleet.mission == Mission::None && !fleet.docked && fleet.dockProgress == 0) pursue(fleet);
    if (fleet.chase) {
        const auto target = m_fleets.find(fleet.chase);
        if (target == m_fleets.end() || target->second.docked || target->second.state == FleetState::InCombat) {
            fleet.chase = 0;
            fleet.moving = false;
        } else {
            const auto delta = target->second.position - fleet.position;
            const float distance = glm::length(delta);
            if (distance <= InteractRange) {
                fleet.chase = 0;
                fleet.moving = false;
                emit(EventKind::Contact, fleet.id, 0, target->first);
                return;
            }
            const auto aim = steer(fleet.position, target->second.position, 0);
            flyToward(fleet, aim, distance - InteractRange * 0.5f, seconds, fleet.player ? PlayerChaseBoost : 1.0f, false);
            return;
        }
    }
    if (fleet.moving) {
        const auto goal = fleet.follow ? m_nodes.at(fleet.follow).dockPoint() : fleet.destination;
        const float range = fleet.follow ? arriveRange(m_nodes.at(fleet.follow).kind) : StopRange;
        const auto delta = goal - fleet.position;
        const float distance = glm::length(delta);
        if (distance > range) {
            const auto aim = steer(fleet.position, goal, fleet.follow);
            const float step = flyToward(fleet, aim, distance - range, seconds, 1.0f, true);
            if (distance - step <= range + 1e-4f) arrive(fleet);
        } else arrive(fleet);
        return;
    }
    fleet.current = 0;
    if (fleet.at) fleet.position = m_nodes.at(fleet.at).dockPoint() + fleet.offset;
    if (fleet.dockProgress > 0 && !fleet.docked) {
        fleet.dockProgress = std::min(1.0f, fleet.dockProgress + seconds / DockSeconds);
        fleet.docked = fleet.dockProgress >= 1.0f;
    }
    if (!fleet.roaming && fleet.slot && fleet.home && fleet.at != fleet.home) {
        // A home fleet that was drawn into a fight returns to its base.
        order(fleet.id, fleet.home);
        return;
    }
    if (!fleet.roaming || fleet.mission != Mission::None) return;
    fleet.restTimer -= seconds;
    if (fleet.restTimer > 0) return;
    fleet.restTimer = 6.0f + float(m_random() % 100) * 0.1f;
    if (const auto destination = chooseDestination(fleet)) {
        loadConvoy(fleet);
        fleet.bound = destination;
        order(fleet.id, destination);
        assignGuards(fleet);
    }
}

NodeId ConquestWorld::groupOf(NodeId id) const {
    const auto found = m_nodes.find(id);
    if (found == m_nodes.end()) return 0;
    if (found->second.kind == NodeKind::Planet) return id;
    const auto parent = m_nodes.find(found->second.orbit.parent);
    return parent != m_nodes.end() && parent->second.kind == NodeKind::Planet ? parent->first : 0;
}

// Fleets keep away from bases of factions they fight with; secret bases are only known to their own.
bool ConquestWorld::welcome(const Fleet& fleet, const Node& node) const {
    if (node.hidden && !node.revealed && majorFaction(node.owner) != majorFaction(fleet.faction)) return false;
    if (node.owner == 0 || !factionInfo(node.owner)) return true;
    if (factionRole(fleet.faction) == Role::Smuggler) return factionInfo(node.owner)->alignment == Alignment::Evil || majorFaction(node.owner) == majorFaction(fleet.faction);
    return !atWar(fleet.faction, node.owner);
}

NodeId ConquestWorld::chooseDestination(const Fleet& fleet) {
    const auto role = factionRole(fleet.faction);
    const NodeId here = fleet.at ? fleet.at : fleet.home;
    const NodeId homeGroup = groupOf(fleet.home);
    const auto strained = [&](NodeId id) { const auto it = m_nodes.find(id); return it == m_nodes.end() ? 0.0f : it->second.pressure; };
    // A raider whose home base goes hungry leaves the belts and hunts the convoys between bases.
    const bool lucky = m_random() % 100 < 75 && !(role == Role::Raider && strained(fleet.home) >= 0.4f);
    const auto kindOk = [&](const Node& node) {
        return node.kind == NodeKind::Station || node.kind == NodeKind::Planet || node.kind == NodeKind::Belt ||
            (role == Role::Police && node.kind == NodeKind::Moon);
    };
    std::vector<NodeId> options;
    const auto gather = [&](auto accept) {
        options.clear();
        for (const auto& entry : m_nodes) {
            const auto& node = entry.second;
            if (entry.first == fleet.at || !kindOk(node) || !welcome(fleet, node) || !accept(node)) continue;
            options.push_back(entry.first);
        }
    };
    const auto friendly = [&](const Node& node) {
        return node.owner && relation(fleet.faction, node.owner) >= 20;
    };
    const auto elsewhere = [&](const Node& node) { return groupOf(node.id) != groupOf(here); };

    switch (role) {
    case Role::Police:
    case Role::Enforcer:
        if (role == Role::Police && m_random() % 100 < 70) {
            // The hottest friendly base of the neighbourhood draws the police.
            NodeId hottest = 0;
            float heat = PoliceHeat;
            for (const auto& entry : m_nodes) {
                const auto& node = entry.second;
                if (entry.first != fleet.at && node.heat >= heat && kindOk(node) && welcome(fleet, node) &&
                    node.owner && relation(fleet.faction, node.owner) >= 20) {
                    hottest = entry.first;
                    heat = node.heat;
                }
            }
            if (hottest) return hottest;
        }
        // Police also look in on strained bases of their own side.
        if (role == Role::Police && m_random() % 100 < 50) {
            NodeId tense = 0;
            float pressure = 0.4f;
            for (const auto& entry : m_nodes) {
                const auto& node = entry.second;
                if (entry.first != fleet.at && node.pressure >= pressure && kindOk(node) && node.owner &&
                    relation(fleet.faction, node.owner) >= 20) { tense = entry.first; pressure = node.pressure; }
            }
            if (tense) return tense;
        }
        gather([&](const Node& node) { return friendly(node) && (!lucky || groupOf(node.id) == homeGroup); });
        break;
    case Role::Military:
        // After a long strain even a free port gets relief from the navy; otherwise it keeps to its own side.
        for (const auto& entry : m_nodes) {
            const auto& node = entry.second;
            if (entry.first != fleet.at && node.strainedFor >= EscalationSeconds && kindOk(node) && welcome(fleet, node) &&
                (node.owner == 0 || relation(fleet.faction, node.owner) >= 0) && m_random() % 100 < 40) return entry.first;
        }
        gather([&](const Node& node) {
            const bool raid = fleet.strength >= 8 && m_random() % 100 < 15 &&
                node.owner && atWar(fleet.faction, node.owner);
            return elsewhere(node) && (raid || friendly(node));
        });
        break;
    case Role::Trader:
        // Trading companies sail where goods are short.
        if (m_random() % 100 < 60) {
            NodeId needy = 0;
            float pressure = 0.3f;
            for (const auto& entry : m_nodes) {
                const auto& node = entry.second;
                if (entry.first != fleet.at && node.trades && node.pressure >= pressure && kindOk(node) && welcome(fleet, node)) {
                    needy = entry.first;
                    pressure = node.pressure;
                }
            }
            if (needy) return needy;
        }
        gather([&](const Node& node) { return node.trades && (!lucky || elsewhere(node)); });
        break;
    case Role::Miner: {
        const bool atBelt = m_nodes.count(here) && m_nodes.at(here).kind == NodeKind::Belt;
        gather([&](const Node& node) { return atBelt ? node.trades && node.kind == NodeKind::Station : node.kind == NodeKind::Belt; });
        break;
    }
    case Role::Raider:
        gather([&](const Node& node) {
            return lucky ? node.kind == NodeKind::Belt || node.id == fleet.home : node.trades && elsewhere(node);
        });
        break;
    case Role::Smuggler: {
        // Between its own (secret) bases and the stations of other planets.
        const auto own = [&](NodeId id) {
            return m_nodes.count(id) && majorFaction(m_nodes.at(id).owner) == majorFaction(fleet.faction);
        };
        const bool atOwn = own(here);
        gather([&](const Node& node) { return atOwn ? node.trades && !own(node.id) && elsewhere(node) : own(node.id); });
        break;
    }
    default:
        gather([](const Node&) { return true; });
    }
    if (options.empty()) gather([](const Node& node) { return node.trades; });
    return options.empty() ? 0 : options[m_random() % options.size()];
}

// Armed fleets go after fleets they fight with that come close.
void ConquestWorld::pursue(Fleet& fleet) {
    if (!armed(factionRole(fleet.faction)) || fleet.state != FleetState::Idle || fleet.grace > 0) return;
    const Fleet* target = nullptr;
    float nearest = PursuitRange;
    for (const auto& entry : m_fleets) {
        const auto& other = entry.second;
        if (other.id == fleet.id || other.state != FleetState::Idle || other.grace > 0 || other.docked ||
            !hostile(fleet, other)) continue;
        if (other.at && m_nodes.at(other.at).hidden && !m_nodes.at(other.at).revealed) continue;
        const float distance = glm::length(other.position - fleet.position);
        if (distance < nearest) { nearest = distance; target = &other; }
    }
    if (!target) return;
    fleet.moving = true;
    fleet.follow = 0;
    fleet.at = 0;
    fleet.destination = target->position;
}

}
