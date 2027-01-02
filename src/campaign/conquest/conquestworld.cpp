#include "conquestworld.h"
#include "conquestworlddetail.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "conquestbattle.h"

#include <glm/geometric.hpp>

namespace conquest {

using namespace worlddetail;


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
    m_nodes[id].rightful = owner;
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
    fleet.offset = m_nodes.at(at).kind == NodeKind::Planet ? glm::vec2(0) : glm::vec2(0, -arriveRange(m_nodes.at(at).kind));
    fleet.position = m_nodes.at(at).dockPoint() + fleet.offset;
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

void ConquestWorld::setPlanet(NodeId node, float radius, std::uint8_t look) {
    const auto found = m_nodes.find(node);
    if (found == m_nodes.end()) return;
    found->second.radius = radius;
    found->second.look = look;
}

void ConquestWorld::setBiome(NodeId node, BiomeType type, float extent, std::uint8_t look) {
    const auto found = m_nodes.find(node);
    if (found == m_nodes.end()) return;
    found->second.biome = type;
    found->second.extent = extent;
    found->second.look = look;
}

BiomeEffect ConquestWorld::biomeAt(glm::vec2 point, const FleetShips& ships) const {
    BiomeEffect total;
    for (const auto& entry : m_nodes) {
        const auto& node = entry.second;
        if (node.biome == BiomeType::None || glm::distance(node.position, point) > node.extent) continue;
        const auto effect = biomeEffect(node.biome, ships);
        total.speed *= effect.speed;
        total.concealment *= effect.concealment;
        total.damage += effect.damage;
        total.blocksDocking = total.blocksDocking || effect.blocksDocking;
    }
    return total;
}

const Node* ConquestWorld::biomeNodeAt(glm::vec2 point) const {
    const Node* found = nullptr;
    for (const auto& entry : m_nodes) {
        const auto& node = entry.second;
        if (node.biome == BiomeType::None || glm::distance(node.position, point) > node.extent) continue;
        if (!found || node.extent < found->extent) found = &node;
    }
    return found;
}

BiomeType ConquestWorld::biomeTypeAt(glm::vec2 point) const {
    const auto* node = biomeNodeAt(point);
    return node ? node->biome : BiomeType::None;
}

float ConquestWorld::concealmentAt(glm::vec2 point) const {
    return biomeAt(point, {}).concealment;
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
            const bool homeFleet = slot.budget >= CapitalFleetBudget;
            const float most = homeFleet ? HomeFleetCost : MaxTreasury;
            if (!free && money < std::min(most, slot.budget * CostPerRating)) {
                if (!homeFleet) ++m_stats.rebuildsDelayed;
                break;
            }
            auto ships = composeFleet(slot.faction, slot.budget, m_random, m_nodes.at(slot.home).base);
            if (!free) money = std::max(0.0f, money - std::min(most, fleetRating(ships) * CostPerRating));
            const auto id = addFleet(slot.faction, std::move(ships), slot.home, !homeFleet);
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
    // A member is treated as its faction is: only diplomacy counts while the player's own reputation is frozen.
    if (const auto side = member(player)) return majorFaction(faction) == side ? MaxStanding : relation(side, faction);
    const auto found = m_standing.find(player);
    if (found == m_standing.end()) return 0;
    const auto value = found->second.find(majorFaction(faction));
    return value == found->second.end() ? 0 : value->second;
}

void ConquestWorld::adjustStanding(PlayerKey player, FactionId faction, float delta) {
    const auto major = majorFaction(faction);
    auto found = m_standing.find(player);
    if (!major || major == PlayerFaction || found == m_standing.end() || member(player)) return;
    for (auto& entry : found->second) {
        // The acting faction takes the full change, the others a share by how they relate to it.
        const float share = entry.first == major ? 1.0f : relation(major, entry.first) / 100.0f * TransitiveShare;
        entry.second = std::clamp(entry.second + delta * share, -MaxStanding, MaxStanding);
    }
}

FactionId ConquestWorld::member(PlayerKey player) const {
    const auto found = m_member.find(player);
    return found == m_member.end() ? 0 : found->second;
}

void ConquestWorld::joinFaction(PlayerKey player, FactionId faction) {
    if (majorFaction(faction)) m_member[player] = majorFaction(faction);
}

// The old reputation comes back, but time has passed: it moves part of the way to neutral.
void ConquestWorld::leaveFaction(PlayerKey player) {
    if (!m_member.erase(player)) return;
    for (auto& entry : m_standing[player]) entry.second *= LeaveRetention;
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
    it->second.market.lawful = lawAbiding(owner);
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
    fleet.speed = TopMapSpeed * fleetSpeedFactor(fleet.ships) * fleet.pace * biomeAt(fleet.position, fleet.ships).speed;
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
        if (fleet.moving) {
            const auto biome = biomeAt(fleet.position, fleet.ships);
            updateSpeed(fleet);
            if (biome.damage > 0)
                for (auto& ship : fleet.ships) ship.health = std::max(std::min(ship.health, BiomeDamageFloor), ship.health - biome.damage * seconds);
        }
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
            if (fleet.at && m_nodes.count(fleet.at)) fleet.position = m_nodes.at(fleet.at).dockPoint() + fleet.offset;
            continue;
        }
        const auto found = m_nodes.find(fleet.follow);
        const auto chased = m_fleets.find(fleet.chase);
        if (fleet.chase && chased != m_fleets.end()) {
            const auto delta = chased->second.position - fleet.position;
            if (glm::length(delta) > InteractRange) {
                const auto aim = steer(fleet.position, chased->second.position, 0);
                flyToward(fleet, aim, glm::length(delta) - InteractRange * 0.5f, seconds, 1.0f, false);
            }
            continue;
        }
        const auto goal = fleet.follow && found != m_nodes.end() ? found->second.dockPoint() : fleet.destination;
        const float range = fleet.follow && found != m_nodes.end() ? arriveRange(found->second.kind) : StopRange;
        const float distance = glm::length(goal - fleet.position);
        if (distance <= range) continue;
        const auto aim = steer(fleet.position, goal, fleet.follow);
        flyToward(fleet, aim, distance - range, seconds, 1.0f, true);
    }
}

}
