#include "conquestworld.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "conquestbattle.h"

#include <glm/geometric.hpp>

namespace conquest {

namespace {
    constexpr float ConvoyLossHealth = 0.08f;
    constexpr float TwoPi = 6.2831853f;
    // After a fight the survivors cannot be engaged again for a while, so a player can sail off.
    constexpr float GraceSeconds = 8.0f;
    // Fleets that fought each other regroup this long before they take on anybody else.
    constexpr float RegroupSeconds = 150.0f;
    // Share of its hull a fleet that rests at a base repairs per second.
    constexpr float RepairPerSecond = 0.01f;
    constexpr float RetreatDistance = 0.8f;
    constexpr float StopRange = 0.02f;
    constexpr float PlayerSpeed = 0.15f;

    // Bases a fleet can dock at; belts and jump points are open space.
    bool dockable(NodeKind kind) { return kind == NodeKind::Station || kind == NodeKind::Planet || kind == NodeKind::Moon; }
    constexpr float PatrolCheckSeconds = 30.0f;

    float speedOf(Role role) {
        switch (role) {
        case Role::Police: return 0.10f;
        case Role::Military: return 0.07f;
        case Role::Trader: return 0.06f;
        case Role::Miner: return 0.05f;
        case Role::Raider: return 0.09f;
        case Role::Smuggler: return 0.08f;
        case Role::Enforcer: return 0.09f;
        default: return 0.075f;
        }
    }

    bool armed(Role role) {
        return role == Role::Police || role == Role::Military || role == Role::Raider || role == Role::Enforcer;
    }
}

ConquestWorld::ConquestWorld(std::uint32_t seed, float combatTimeoutSeconds)
    : m_random(seed), m_combatTimeout(combatTimeoutSeconds) {
    if (!(combatTimeoutSeconds > 0)) throw std::invalid_argument("Combat time-out must be positive.");
    for (const auto major : majorFactions()) m_treasury[major] = StartTreasury;
}

NodeId ConquestWorld::addNode(std::string name, NodeKind kind, FactionId owner, Orbit orbit) {
    if (orbit.parent && !m_nodes.count(orbit.parent)) throw std::invalid_argument("Unknown orbit parent.");
    const auto id = m_nextNode++;
    m_nodes[id] = {id, std::move(name), kind, owner, orbit};
    // Matches the voxel bodies drawn on the map (about 358 world units per map unit).
    m_nodes[id].defense = defenseOf(kind);
    m_nodes[id].radius = kind == NodeKind::Sun ? 0.16f : kind == NodeKind::Planet ? 0.13f : 0.0f;  // moons are decoration
    updateNodes();
    return id;
}

void ConquestWorld::updateNodes() {
    // Parents have lower ids than their children, so they are already placed.
    for (auto& entry : m_nodes) {
        auto& node = entry.second;
        const auto& orbit = node.orbit;
        const glm::vec2 center = orbit.parent ? m_nodes.at(orbit.parent).position : glm::vec2(0);
        const float angle = orbit.phase + (orbit.period > 0 ? TwoPi * m_time / orbit.period : 0.0f);
        node.position = center + glm::vec2(std::cos(angle) * orbit.radiusX, std::sin(angle) * orbit.radiusY);
    }
}

FleetId ConquestWorld::addFleet(FactionId faction, FleetShips ships, NodeId at, bool roaming) {
    if (!m_nodes.count(at) || ships.empty()) throw std::invalid_argument("Invalid fleet.");
    const auto id = m_nextFleet++;
    Fleet fleet;
    fleet.id = id;
    fleet.faction = faction;
    fleet.strength = fleetRating(ships);
    fleet.ships = std::move(ships);
    fleet.at = at;
    fleet.offset = {0, -arriveRange(m_nodes.at(at).kind)};
    fleet.position = m_nodes.at(at).position + fleet.offset;
    fleet.roaming = roaming;
    fleet.home = at;
    updateSpeed(fleet);
    fleet.restTimer = 3.0f + float(m_random() % 100) * 0.1f;
    m_fleets[id] = std::move(fleet);
    return id;
}

FleetId ConquestWorld::addPlayer(PlayerKey player, FleetShips ships, NodeId at) {
    if (playerFleet(player)) throw std::logic_error("Player is already on the map.");
    const auto id = addFleet(PlayerFaction, std::move(ships), at);
    m_fleets[id].player = player;
    updateSpeed(m_fleets[id]);
    if (!m_standing.count(player))
        for (const auto major : majorFactions()) m_standing[player][major] = startingStanding(major);
    return id;
}

void ConquestWorld::removePlayer(PlayerKey player) {
    const auto id = playerFleet(player);
    if (!id) return;
    abortEscort(player);
    // Leaving mid-combat cancels it and frees the opponent.
    for (auto it = m_combats.begin(); it != m_combats.end(); ++it)
        if (it->first == *id || it->second == *id) {
            unlock(*it);
            m_combats.erase(it);
            break;
        }
    m_fleets.erase(*id);
}

void ConquestWorld::addPatrol(FactionId faction, float budget, NodeId home, unsigned count, bool free) {
    if (!m_nodes.count(home)) throw std::invalid_argument("Unknown patrol base.");
    const auto id = static_cast<std::uint32_t>(m_slots.size() + 1);
    m_slots.push_back({id, faction, budget, home, count});
    replenish(free);
}

void ConquestWorld::setLooted(NodeId node) {
    if (const auto found = m_nodes.find(node); found != m_nodes.end()) found->second.looted = true;
}

void ConquestWorld::setBase(NodeId node, BaseType base) {
    const auto found = m_nodes.find(node);
    if (found != m_nodes.end()) found->second.base = base;
}

void ConquestWorld::setHidden(NodeId node, bool hidden) {
    const auto found = m_nodes.find(node);
    if (found == m_nodes.end()) return;
    found->second.hidden = hidden;
    found->second.revealed = false;
}

// Missing patrol fleets are rebuilt, each for its rating from the faction's treasury; a faction
// without the money waits for its bases to earn it.
void ConquestWorld::replenish(bool free) {
    for (const auto& slot : m_slots) {
        unsigned alive = 0;
        for (const auto& entry : m_fleets) alive += entry.second.slot == slot.id;
        auto& money = m_treasury[majorFaction(slot.faction)];
        for (; alive < slot.count; ++alive) {
            if (!free && money < slot.budget * CostPerRating) {
                ++m_stats.rebuildsDelayed;
                break;
            }
            auto ships = composeFleet(slot.faction, slot.budget, m_random, m_nodes.at(slot.home).base);
            if (!free) money = std::max(0.0f, money - fleetRating(ships) * CostPerRating);
            const auto id = addFleet(slot.faction, std::move(ships), slot.home, true);
            m_fleets[id].slot = slot.id;
            ++m_stats.fleetsBuilt;
        }
    }
}

float ConquestWorld::treasury(FactionId faction) const {
    const auto found = m_treasury.find(majorFaction(faction));
    return found == m_treasury.end() ? 0.0f : found->second;
}

void ConquestWorld::setTreasury(FactionId faction, float value) {
    m_treasury[majorFaction(faction)] = std::clamp(value, 0.0f, MaxTreasury);
}

// Every base pays its owner a little; a captured base pays its new owner.
void ConquestWorld::earn(float seconds) {
    for (const auto& entry : m_nodes) {
        const auto major = majorFaction(entry.second.owner);
        if (!major || major == PlayerFaction) continue;
        auto& money = m_treasury[major];
        money = std::min(MaxTreasury, money + baseIncome(entry.second.kind) * seconds);
    }
}

float ConquestWorld::standing(PlayerKey player, FactionId faction) const {
    const auto found = m_standing.find(player);
    if (found == m_standing.end()) return 0;
    const auto value = found->second.find(majorFaction(faction));
    return value == found->second.end() ? 0 : value->second;
}

void ConquestWorld::adjustStanding(PlayerKey player, FactionId faction, float delta) {
    const auto major = majorFaction(faction);
    auto found = m_standing.find(player);
    if (!major || major == PlayerFaction || found == m_standing.end()) return;
    for (auto& entry : found->second) {
        // The acting faction takes the full change, the others a share by how they relate to it.
        const float share = entry.first == major ? 1.0f : factionRelation(major, entry.first) / 100.0f * 0.4f;
        entry.second = std::clamp(entry.second + delta * share, -MaxStanding, MaxStanding);
    }
}

bool ConquestWorld::hostileToPlayer(PlayerKey player, FactionId faction) const {
    return majorFaction(faction) && hostileValue(standing(player, faction));
}

bool ConquestWorld::hostile(const Fleet& a, const Fleet& b) const {
    if (a.player || b.player) {
        const auto& other = a.player ? b : a;
        return !other.player && hostileToPlayer(a.player ? *a.player : *b.player, other.faction);
    }
    return majorFaction(a.faction) != majorFaction(b.faction) && atWar(a.faction, b.faction);
}

std::optional<FleetId> ConquestWorld::playerFleet(PlayerKey player) const {
    for (const auto& entry : m_fleets)
        if (entry.second.player == player) return entry.first;
    return std::nullopt;
}

void ConquestWorld::setMarket(NodeId id, const Market& market) {
    const auto it = m_nodes.find(id);
    if (it == m_nodes.end()) return;
    it->second.trades = true;
    it->second.market = market;
    const auto owner = it->second.owner == PlayerFaction ? it->second.formerOwner : it->second.owner;
    const auto* info = factionInfo(majorFaction(owner));
    it->second.market.lawful = info && info->alignment == Alignment::Lawful;
}

bool ConquestWorld::retreat(std::uint32_t combatId) {
    const auto found = std::find_if(m_combats.begin(), m_combats.end(),
        [&](const auto& combat) { return combat.id == combatId; });
    if (found == m_combats.end()) return false;
    const auto combat = *found;
    m_combats.erase(found);
    unlock(combat);
    const auto center = m_nodes.at(combat.node).position;
    for (const auto id : {combat.first, combat.second}) {
        auto& fleet = m_fleets.at(id);
        if (!fleet.player) continue;
        // Back off from the place of the fight, into open space.
        auto away = fleet.position - center;
        away = glm::length(away) > 1e-3f ? glm::normalize(away) : glm::vec2(-1, 0);
        fleet.position = center + away * RetreatDistance;
        fleet.at = 0;
    }
    return true;
}

void ConquestWorld::setShips(FleetId id, FleetShips ships) {
    const auto it = m_fleets.find(id);
    if (it == m_fleets.end()) return;
    it->second.strength = fleetRating(ships);
    it->second.ships = std::move(ships);
    updateSpeed(it->second);
}

void ConquestWorld::setPace(FleetId id, float pace) {
    const auto it = m_fleets.find(id);
    if (it == m_fleets.end()) return;
    it->second.pace = std::clamp(pace, 0.1f, 1.0f);
    updateSpeed(it->second);
}

void ConquestWorld::updateSpeed(Fleet& fleet) const {
    const float base = fleet.player ? PlayerSpeed : speedOf(factionRole(fleet.faction));
    fleet.speed = base * fleetSpeedFactor(fleet.ships) * fleet.pace;
}

bool ConquestWorld::order(FleetId id, NodeId destination) {
    const auto found = m_fleets.find(id);
    const auto target = m_nodes.find(destination);
    if (found == m_fleets.end() || target == m_nodes.end() || target->second.kind == NodeKind::Sun) return false;
    auto& fleet = found->second;
    if (fleet.state == FleetState::InCombat) return false;
    fleet.moving = true;
    fleet.follow = destination;
    fleet.chase = 0;
    fleet.at = 0;
    fleet.docked = false;
    fleet.dockProgress = 0;
    return true;
}

bool ConquestWorld::orderTo(FleetId id, glm::vec2 point) {
    const auto found = m_fleets.find(id);
    if (found == m_fleets.end() || found->second.state == FleetState::InCombat) return false;
    auto& fleet = found->second;
    fleet.moving = true;
    fleet.follow = 0;
    fleet.destination = {std::clamp(point.x, -MapHalfWidth, MapHalfWidth),
        std::clamp(point.y, -MapHalfHeight, MapHalfHeight)};
    fleet.destination = outsideBodies(fleet.destination);
    fleet.chase = 0;
    fleet.at = 0;
    fleet.docked = false;
    fleet.dockProgress = 0;
    return true;
}

bool ConquestWorld::orderFleet(FleetId id, FleetId target) {
    const auto found = m_fleets.find(id), other = m_fleets.find(target);
    if (found == m_fleets.end() || other == m_fleets.end() || id == target) return false;
    auto& fleet = found->second;
    if (fleet.state == FleetState::InCombat || other->second.state == FleetState::InCombat || other->second.docked)
        return false;
    fleet.moving = true;
    fleet.follow = 0;
    fleet.chase = target;
    fleet.at = 0;
    fleet.docked = false;
    fleet.dockProgress = 0;
    return true;
}

bool ConquestWorld::engage(FleetId attacker, FleetId target) {
    const auto found = m_fleets.find(attacker), other = m_fleets.find(target);
    if (found == m_fleets.end() || other == m_fleets.end() || attacker == target) return false;
    auto& a = found->second;
    auto& b = other->second;
    if (a.state != FleetState::Idle || b.state != FleetState::Idle || b.docked) return false;
    a.chase = b.chase = 0;
    const NodeId node = a.at ? a.at : b.at ? b.at : nearestNode((a.position + b.position) * 0.5f);
    openCombat(a, b, node);
    return true;
}

NodeId ConquestWorld::nearestNode(glm::vec2 point, float maxDistance) const {
    NodeId best = 0;
    float bestDistance = maxDistance;
    for (const auto& entry : m_nodes) {
        if (entry.second.kind == NodeKind::Sun) continue;
        if (const float distance = glm::length(entry.second.position - point); distance <= bestDistance) {
            bestDistance = distance;
            best = entry.first;
        }
    }
    return best;
}

bool ConquestWorld::running() const {
    for (const auto& entry : m_fleets)
        if (entry.second.player) return true;
    return false;
}

void ConquestWorld::emit(EventKind kind, FleetId fleet, NodeId node, FleetId other) {
    m_events.push_back({m_tick, kind, fleet, node, other});
}

std::vector<Event> ConquestWorld::takeEvents() {
    return std::exchange(m_events, {});
}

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

void ConquestWorld::arrive(Fleet& fleet) {
    fleet.moving = false;
    NodeId node = fleet.follow;
    if (!node) {
        float best = 1e9f;
        for (const auto& entry : m_nodes) {
            if (entry.second.kind == NodeKind::Sun) continue;
            const float distance = glm::length(entry.second.position - fleet.position);
            if (distance <= arriveRange(entry.second.kind) + 0.03f && distance < best) { best = distance; node = entry.first; }
        }
    }
    fleet.follow = 0;
    fleet.at = node;
    if (node) fleet.offset = fleet.position - m_nodes.at(node).position;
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
    if (fleet.state == FleetState::InCombat) return;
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
                fleet.heading = delta / std::max(distance, 1e-4f);
                fleet.position += fleet.heading * std::min(fleet.speed * 1.3f * seconds, distance);
                fleet.position = outsideBodies(fleet.position);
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
                fleet.heading = delta / distance;
                fleet.position += fleet.heading * std::min(fleet.speed * 1.3f * seconds, distance);
                fleet.position = outsideBodies(fleet.position);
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
            const auto toAim = aim - fleet.position;
            fleet.heading = toAim / std::max(glm::length(toAim), 1e-4f);
            fleet.position += fleet.heading * std::min(fleet.speed * seconds, distance - InteractRange * 0.5f);
            fleet.position = outsideBodies(fleet.position);
            return;
        }
    }
    if (fleet.moving) {
        const auto goal = fleet.follow ? m_nodes.at(fleet.follow).position : fleet.destination;
        const float range = fleet.follow ? arriveRange(m_nodes.at(fleet.follow).kind) : StopRange;
        const auto delta = goal - fleet.position;
        const float distance = glm::length(delta);
        if (distance > range) {
            const auto aim = steer(fleet.position, goal, fleet.follow);
            const auto toAim = aim - fleet.position;
            fleet.heading = toAim / std::max(glm::length(toAim), 1e-4f);
            fleet.position += fleet.heading * std::min(fleet.speed * seconds, distance - range);
            fleet.position = outsideBodies(fleet.position);
        }
        if (distance - fleet.speed * seconds <= range) arrive(fleet);
        return;
    }
    if (fleet.at) fleet.position = m_nodes.at(fleet.at).position + fleet.offset;
    if (fleet.dockProgress > 0 && !fleet.docked) {
        fleet.dockProgress = std::min(1.0f, fleet.dockProgress + seconds / DockSeconds);
        fleet.docked = fleet.dockProgress >= 1.0f;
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
    if (factionRole(fleet.faction) == Role::Smuggler) return factionInfo(node.owner)->alignment != Alignment::Lawful || majorFaction(node.owner) == majorFaction(fleet.faction);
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

void ConquestWorld::discover() {
    for (auto& entry : m_nodes) {
        auto& node = entry.second;
        if (!node.hidden || node.revealed) continue;
        for (const auto& candidate : m_fleets) {
            if (!candidate.second.player || glm::length(candidate.second.position - node.position) > DiscoverRange) continue;
            node.revealed = true;
            emit(EventKind::Discovered, candidate.first, entry.first);
            break;
        }
    }
}

void ConquestWorld::tick(float seconds) {
    if (running()) advance(seconds);
}

void ConquestWorld::catchUp(float seconds) {
    seconds = std::min(seconds, MaxAwaySeconds);
    for (; seconds > 0; seconds -= CatchUpStepSeconds) advance(std::min(seconds, CatchUpStepSeconds));
}

void ConquestWorld::advance(float seconds) {
    ++m_tick;
    m_time += seconds;
    updateNodes();
    for (m_marketTimer += seconds; m_marketTimer >= EconomyStepSeconds; m_marketTimer -= EconomyStepSeconds) economyStep();
    for (auto it = m_combats.begin(); it != m_combats.end();) {
        it->remainingSeconds -= seconds;
        if (it->remainingSeconds > 0) {
            ++it;
            continue;
        }
        // Nobody played it: the fleets fight it out on the map.
        const auto combat = *it;
        it = m_combats.erase(it);
        unlock(combat);
        if (m_fleets.count(combat.first) && m_fleets.count(combat.second)) startEngagement(combat.first, combat.second, combat.node);
    }
    joinFights(seconds);
    tickEngagements(seconds);
    tickEscorts(seconds);
    for (auto& entry : m_fleets) {
        auto& fleet = entry.second;
        advanceFleet(fleet, seconds);
        if (fleet.at && !fleet.moving && fleet.state == FleetState::Idle) {
            for (auto& ship : fleet.ships) ship.health = std::min(1.0f, ship.health + RepairPerSecond * seconds);
            fleet.strength = fleetRating(fleet.ships);
        }
    }
    for (auto& entry : m_nodes) {
        auto& node = entry.second;
        node.heat = std::max(0.0f, node.heat - HeatDecayPerSecond * seconds);
        node.defense = std::min(defenseOf(node.kind), node.defense + 0.05f * seconds);
    }
    earn(seconds);
    tickOperations(seconds);
    resolveEncounters();
    discover();
    if ((m_strategyTimer += seconds) >= StrategyCheckSeconds) {
        m_strategyTimer = 0;
        think();
    }
    if ((m_patrolTimer += seconds) >= PatrolCheckSeconds) {
        m_patrolTimer = 0;
        replenish();
    }
}

void ConquestWorld::unlock(const PendingCombat& combat) {
    std::vector<FleetId> ids{combat.first, combat.second};
    for (const auto& joiner : combat.joiners) ids.push_back(joiner.fleet);
    for (const auto id : ids) {
        const auto found = m_fleets.find(id);
        if (found == m_fleets.end()) continue;
        found->second.state = FleetState::Idle;
        found->second.moving = false;
        found->second.follow = 0;
        found->second.chase = 0;
        found->second.engagement = 0;
        found->second.joining = 0;
        found->second.grace = GraceSeconds;
    }
}

void ConquestWorld::resolveEncounters() {
    std::vector<FleetId> ids;
    for (const auto& entry : m_fleets) ids.push_back(entry.first);
    for (std::size_t i = 0; i < ids.size(); ++i)
        for (std::size_t j = i + 1; j < ids.size(); ++j) {
            const auto first = m_fleets.find(ids[i]), second = m_fleets.find(ids[j]);
            // An auto-resolved fight may already have removed one of them.
            if (first == m_fleets.end() || second == m_fleets.end()) continue;
            auto& a = first->second;
            auto& b = second->second;
            if (!hostile(a, b) || a.state != FleetState::Idle || b.state != FleetState::Idle ||
                a.grace > 0 || b.grace > 0 || a.docked || b.docked) continue;
            const bool sameNode = a.at && a.at == b.at && !a.moving && !b.moving;
            if (!sameNode && glm::length(a.position - b.position) > EncounterRange) continue;
            const NodeId node = a.at ? a.at : b.at ? b.at : nearestNode((a.position + b.position) * 0.5f);
            if (a.player || b.player) openCombat(a, b, node);
            else startEngagement(a.id, b.id, node);
        }
}

void ConquestWorld::removeFleet(FleetId id, NodeId node) {
    const auto lost = m_fleets.find(id);
    if (lost != m_fleets.end() && lost->second.cargo && lost->second.bound) {
        if (const auto bound = m_nodes.find(lost->second.bound); bound != m_nodes.end()) {
            bound->second.routeHealth = std::max(0.2f, bound->second.routeHealth - ConvoyLossHealth);
            economyReport(bound->first, std::string(factionName(majorFaction(lost->second.faction))) + " CONVOY TO " + bound->second.name +
                " WAS LOST: " + std::to_string(lost->second.cargo) + " " + goodInfo(lost->second.cargoGood).name);
        }
    }
    if (m_fleets.erase(id)) ++m_stats.fleetsLost;
    emit(EventKind::FleetDestroyed, id, node);
}

void ConquestWorld::openCombat(Fleet& a, Fleet& b, NodeId node) {
    a.state = b.state = FleetState::InCombat;
    a.moving = b.moving = false;
    a.joining = b.joining = 0;
    PendingCombat combat{m_nextCombat++, node, a.id, b.id, m_combatTimeout};
    combat.position = (a.position + b.position) * 0.5f;
    a.engagement = b.engagement = combat.id;
    m_combats.push_back(std::move(combat));
    emit(EventKind::CombatRequested, a.id, node);
}

void ConquestWorld::keepCombat(std::uint32_t combatId) {
    for (auto& combat : m_combats)
        if (combat.id == combatId) combat.remainingSeconds = m_combatTimeout;
}

bool ConquestWorld::completeCombat(std::uint32_t combatId, const std::vector<FleetOutcome>& outcomes) {
    const auto found = std::find_if(m_combats.begin(), m_combats.end(),
        [&](const auto& combat) { return combat.id == combatId; });
    if (found == m_combats.end()) return false;
    const auto combat = *found;
    m_combats.erase(found);
    unlock(combat);
    for (const auto& outcome : outcomes) {
        const bool joined = std::any_of(combat.joiners.begin(), combat.joiners.end(),
            [&](const CombatJoiner& joiner) { return joiner.fleet == outcome.fleet; });
        if (outcome.fleet != combat.first && outcome.fleet != combat.second && !joined) continue;
        const auto fleet = m_fleets.find(outcome.fleet);
        if (fleet == m_fleets.end()) continue;
        if (!outcome.ships.empty()) setShips(outcome.fleet, outcome.ships);
        else removeFleet(outcome.fleet, combat.node);
    }
    emit(EventKind::CombatResolved, combat.first, combat.node);
    return true;
}

const Fleet* ConquestWorld::fleet(FleetId id) const {
    const auto found = m_fleets.find(id);
    return found == m_fleets.end() ? nullptr : &found->second;
}

Market* ConquestWorld::market(NodeId id) {
    const auto found = m_nodes.find(id);
    return found == m_nodes.end() || !found->second.trades ? nullptr : &found->second.market;
}

const Node* ConquestWorld::node(NodeId id) const {
    const auto found = m_nodes.find(id);
    return found == m_nodes.end() ? nullptr : &found->second;
}

void ConquestWorld::extrapolate(float seconds) {
    m_time += seconds;
    updateNodes();
    for (auto& entry : m_fleets) {
        auto& fleet = entry.second;
        if (fleet.state == FleetState::InCombat) continue;
        if (!fleet.moving) {
            if (fleet.at && m_nodes.count(fleet.at)) fleet.position = m_nodes.at(fleet.at).position + fleet.offset;
            continue;
        }
        const auto found = m_nodes.find(fleet.follow);
        const auto chased = m_fleets.find(fleet.chase);
        if (fleet.chase && chased != m_fleets.end()) {
            const auto delta = chased->second.position - fleet.position;
            if (glm::length(delta) > InteractRange) {
                const auto aim = steer(fleet.position, chased->second.position, 0);
                const auto toAim = aim - fleet.position;
                fleet.heading = toAim / std::max(glm::length(toAim), 1e-4f);
                fleet.position = outsideBodies(fleet.position + fleet.heading * fleet.speed * seconds);
            }
            continue;
        }
        const auto goal = fleet.follow && found != m_nodes.end() ? found->second.position : fleet.destination;
        const float range = fleet.follow && found != m_nodes.end() ? arriveRange(found->second.kind) : StopRange;
        const float distance = glm::length(goal - fleet.position);
        if (distance <= range) continue;
        const auto aim = steer(fleet.position, goal, fleet.follow);
        const auto toAim = aim - fleet.position;
        fleet.heading = toAim / std::max(glm::length(toAim), 1e-4f);
        fleet.position = outsideBodies(fleet.position + fleet.heading * std::min(fleet.speed * seconds, distance - range));
    }
}

void ConquestWorld::writeLayout(wire::Writer& out) const {
    std::uint32_t count = 0;
    for (const auto& entry : m_nodes) count += !entry.second.hidden || entry.second.revealed;
    out.put(count);
    for (const auto& entry : m_nodes) {
        const auto& node = entry.second;
        if (node.hidden && !node.revealed) continue;
        out.put(node.id);
        out.put(node.name);
        out.put(static_cast<std::uint8_t>(node.kind));
        out.put(node.owner);
        out.put(node.orbit.parent);
        out.put(node.orbit.radiusX);
        out.put(node.orbit.radiusY);
        out.put(node.orbit.phase);
        out.put(node.orbit.period);
        out.put(node.radius);
        out.put(node.trades);
        out.put(node.hidden);
        out.put(static_cast<std::uint8_t>(node.base));
    }
}

void ConquestWorld::readLayout(wire::Reader& in) {
    m_nodes.clear();
    m_fleets.clear();
    m_combats.clear();
    const auto count = in.get<std::uint32_t>();
    for (std::uint32_t i = 0; i < count; ++i) {
        Node node;
        node.id = in.get<NodeId>();
        node.name = in.getString();
        node.kind = static_cast<NodeKind>(in.get<std::uint8_t>());
        node.owner = in.get<FactionId>();
        node.orbit.parent = in.get<NodeId>();
        node.orbit.radiusX = in.get<float>();
        node.orbit.radiusY = in.get<float>();
        node.orbit.phase = in.get<float>();
        node.orbit.period = in.get<float>();
        node.radius = in.get<float>();
        node.trades = in.getBool();
        node.hidden = in.getBool();
        node.base = static_cast<BaseType>(std::min<std::uint8_t>(in.get<std::uint8_t>(), 4));
        node.revealed = node.hidden;
        m_nextNode = std::max(m_nextNode, node.id + 1);
        m_nodes[node.id] = std::move(node);
    }
    updateNodes();
}

void ConquestWorld::writeState(wire::Writer& out, PlayerKey player) const {
    out.put(m_time);
    out.put(m_tick);
    const auto visible = [&](const Fleet& fleet) {
        const auto found = m_nodes.find(fleet.at);
        return fleet.moving || found == m_nodes.end() || !found->second.hidden || found->second.revealed;
    };
    std::uint32_t count = 0;
    for (const auto& entry : m_fleets) count += visible(entry.second);
    out.put(count);
    for (const auto& entry : m_fleets) {
        const auto& fleet = entry.second;
        if (!visible(fleet)) continue;
        out.put(fleet.id);
        out.put(fleet.faction);
        out.put(static_cast<std::uint8_t>(fleet.ships.size()));
        for (const auto& ship : fleet.ships) {
            out.put(ship.hull);
            out.put(ship.loadout);
            out.put(ship.health);
        }
        out.put(fleet.position);
        out.put(fleet.heading);
        out.put(fleet.speed);
        out.put(fleet.at);
        out.put(fleet.offset);
        out.put(fleet.moving);
        out.put(fleet.follow);
        out.put(fleet.destination);
        out.put(static_cast<std::uint8_t>(fleet.state));
        out.put(fleet.dockProgress);
        out.put(fleet.docked);
        out.put(fleet.chase);
        out.put(fleet.roaming);
        out.put(static_cast<std::uint8_t>(fleet.mission));
        out.put(fleet.missionTarget);
        out.put(static_cast<std::uint8_t>(fleet.cargoGood));
        out.put(fleet.cargo);
        out.put(fleet.notoriety);
        out.put(fleet.engagement);
        out.put(fleet.ward);
        out.put(fleet.player == player);
    }
    out.put(static_cast<std::uint32_t>(m_combats.size()));
    for (const auto& combat : m_combats) {
        out.put(combat.id);
        out.put(combat.node);
        out.put(combat.first);
        out.put(combat.second);
        out.put(combat.remainingSeconds);
    }
    std::uint32_t shown = 0;
    for (const auto& entry : m_nodes) shown += !entry.second.hidden || entry.second.revealed;
    out.put(shown);
    for (const auto& entry : m_nodes) {
        if (entry.second.hidden && !entry.second.revealed) continue;
        out.put(entry.first);
        out.put(entry.second.owner);
        out.put(entry.second.heat);
        out.put(entry.second.looted);
        out.put(entry.second.holder);
        out.put(entry.second.formerOwner);
        out.put(entry.second.pressure);
        out.put(entry.second.blockaded);
        out.put(entry.second.routeHealth);
    }
    out.put(static_cast<std::uint8_t>(m_news.size()));
    for (const auto& item : m_news) {
        out.put(item.time);
        out.put(item.text);
    }
    out.put(static_cast<std::uint8_t>(m_economyNews.size()));
    for (const auto& item : m_economyNews) {
        out.put(item.time);
        out.put(item.node);
        out.put(item.text);
    }
    const auto majors = majorFactions();
    out.put(static_cast<std::uint8_t>(majors.size()));
    for (const auto major : majors) {
        out.put(major);
        out.put(standing(player, major));
    }
}

void ConquestWorld::readState(wire::Reader& in, PlayerKey player) {
    m_time = in.get<float>();
    m_tick = in.get<std::uint64_t>();
    m_fleets.clear();
    const auto count = in.get<std::uint32_t>();
    for (std::uint32_t i = 0; i < count; ++i) {
        Fleet fleet;
        fleet.id = in.get<FleetId>();
        fleet.faction = in.get<FactionId>();
        fleet.ships.assign(in.get<std::uint8_t>(), FleetShip());
        for (auto& ship : fleet.ships) {
            ship.hull = in.get<std::uint8_t>();
            ship.loadout = in.get<std::uint8_t>();
            ship.health = in.get<float>();
        }
        fleet.strength = fleetRating(fleet.ships);
        fleet.position = in.getVec2();
        fleet.heading = in.getVec2();
        fleet.speed = in.get<float>();
        fleet.at = in.get<NodeId>();
        fleet.offset = in.getVec2();
        fleet.moving = in.getBool();
        fleet.follow = in.get<NodeId>();
        fleet.destination = in.getVec2();
        fleet.state = static_cast<FleetState>(in.get<std::uint8_t>());
        fleet.dockProgress = in.get<float>();
        fleet.docked = in.getBool();
        fleet.chase = in.get<FleetId>();
        fleet.roaming = in.getBool();
        fleet.mission = static_cast<Mission>(in.get<std::uint8_t>());
        fleet.missionTarget = in.get<NodeId>();
        fleet.cargoGood = static_cast<Good>(std::min<std::uint8_t>(in.get<std::uint8_t>(), GoodCount - 1));
        fleet.cargo = in.get<unsigned>();
        fleet.notoriety = in.get<float>();
        fleet.engagement = in.get<std::uint32_t>();
        fleet.ward = in.getBool();
        if (in.getBool()) fleet.player = player;
        m_fleets[fleet.id] = fleet;
    }
    m_combats.clear();
    const auto combats = in.get<std::uint32_t>();
    for (std::uint32_t i = 0; i < combats; ++i) {
        PendingCombat combat;
        combat.id = in.get<std::uint32_t>();
        combat.node = in.get<NodeId>();
        combat.first = in.get<FleetId>();
        combat.second = in.get<FleetId>();
        combat.remainingSeconds = in.get<float>();
        m_combats.push_back(combat);
    }
    const auto owners = in.get<std::uint32_t>();
    for (std::uint32_t i = 0; i < owners; ++i) {
        const auto id = in.get<NodeId>();
        const auto owner = in.get<FactionId>();
        const auto heat = in.get<float>();
        const auto looted = in.getBool();
        const auto holder = in.get<PlayerKey>();
        const auto former = in.get<FactionId>();
        const auto pressure = in.get<float>();
        const auto blockaded = in.getBool();
        const auto health = in.get<float>();
        if (const auto found = m_nodes.find(id); found != m_nodes.end()) {
            found->second.owner = owner;
            found->second.heat = heat;
            found->second.looted = looted;
            found->second.holder = holder;
            found->second.formerOwner = former;
            found->second.pressure = pressure;
            found->second.blockaded = blockaded;
            found->second.routeHealth = health;
        }
    }
    m_news.clear();
    for (auto count = in.get<std::uint8_t>(); count > 0; --count) {
        NewsItem item;
        item.time = in.get<float>();
        item.text = in.getString();
        m_news.push_back(std::move(item));
    }
    m_economyNews.clear();
    for (auto count = in.get<std::uint8_t>(); count > 0; --count) {
        NewsItem item;
        item.time = in.get<float>();
        item.node = in.get<NodeId>();
        item.text = in.getString();
        m_economyNews.push_back(std::move(item));
    }
    const auto standings = in.get<std::uint8_t>();
    for (unsigned i = 0; i < standings; ++i) {
        const auto faction = in.get<FactionId>();
        m_standing[player][faction] = in.get<float>();
    }
    updateNodes();
}

void ConquestWorld::writeMarket(wire::Writer& out, NodeId node) const {
    const auto found = m_nodes.find(node);
    const bool has = found != m_nodes.end() && found->second.trades;
    out.put(has);
    if (!has) return;
    out.put(node);
    for (const auto value : found->second.market.stock) out.put(value);
    for (const auto value : found->second.market.target) out.put(value);
    out.put(found->second.market.premium);
    out.put(found->second.market.lawful);
    out.put(found->second.readiness);
    out.put(static_cast<std::uint8_t>(found->second.worst));
}

void ConquestWorld::readMarket(wire::Reader& in) {
    if (!in.getBool()) return;
    const auto node = in.get<NodeId>();
    Market market;
    for (auto& value : market.stock) value = in.get<float>();
    for (auto& value : market.target) value = in.get<float>();
    market.premium = in.get<float>();
    market.lawful = in.getBool();
    const auto readiness = in.get<float>();
    const auto worst = static_cast<Good>(std::min<std::uint8_t>(in.get<std::uint8_t>(), GoodCount - 1));
    const auto found = m_nodes.find(node);
    if (found == m_nodes.end()) return;
    found->second.readiness = readiness;
    found->second.worst = worst;
    found->second.trades = true;
    found->second.market = market;
}

}
