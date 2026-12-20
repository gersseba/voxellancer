#include "conquestworld.h"

#include <algorithm>
#include <cmath>

#include "conquestbattle.h"

#include <glm/geometric.hpp>

// Fights between fleets of the world that play out tick by tick, fleets that guard others, and the
// escort missions of players.

namespace conquest {

namespace {
    constexpr float RegroupSeconds = 150.0f;
    constexpr float WardBudget = 3.0f;
    constexpr float WardSpeedShare = 0.9f;
    constexpr float JoinStep = 0.5f;   // how often passing fleets look for a fight

    bool armedRole(Role role) {
        return role == Role::Police || role == Role::Military || role == Role::Raider || role == Role::Enforcer;
    }

    bool free(const Fleet& fleet) {
        return !fleet.player && !fleet.ward && fleet.state == FleetState::Idle && fleet.grace <= 0 && !fleet.docked &&
            fleet.dockProgress == 0 && fleet.mission == Mission::None;
    }
}

void ConquestWorld::startEngagement(FleetId first, FleetId second, NodeId node) {
    const auto a = m_fleets.find(first);
    const auto b = m_fleets.find(second);
    if (a == m_fleets.end() || b == m_fleets.end()) return;
    Engagement engagement;
    engagement.id = m_nextCombat++;
    engagement.node = node;
    engagement.position = (a->second.position + b->second.position) * 0.5f;
    int side = 0;
    for (auto* fleet : {&a->second, &b->second}) {
        engagement.leads[side] = *fleet;
        EngagementMember member{fleet->id, 0, fleet->ships.size(), fleet->ships};
        member.begin = engagement.battle.add(side == 0, battleSide(fleet->ships));
        engagement.sides[side].push_back(std::move(member));
        fleet->state = FleetState::InCombat;
        fleet->moving = false;
        fleet->chase = 0;
        fleet->joining = 0;
        fleet->engagement = engagement.id;
        ++side;
    }
    ++m_stats.battles;
    m_engagements.push_back(std::move(engagement));
}

void ConquestWorld::syncEngagement(Engagement& engagement) {
    for (int side = 0; side < 2; ++side) {
        for (auto& member : engagement.sides[side]) {
            if (!member.fleet) continue;
            const auto fleet = m_fleets.find(member.fleet);
            if (fleet == m_fleets.end()) {
                engagement.battle.kill(side == 0, member.begin, member.count);
                member.fleet = 0;
                continue;
            }
            const auto left = survivors(member.before, engagement.battle.health(side == 0, member.begin, member.count));
            if (left.empty()) {
                const auto id = member.fleet;
                member.fleet = 0;
                removeFleet(id, engagement.node);
            } else {
                setShips(member.fleet, left);
            }
        }
    }
}

void ConquestWorld::finishEngagement(Engagement& engagement) {
    if (engagement.sides[0].empty() && engagement.sides[1].empty()) return;   // became a played fight
    syncEngagement(engagement);
    const bool alive[2] = {engagement.battle.alive(true) > 0, engagement.battle.alive(false) > 0};
    FleetId reported = 0;
    if (alive[0] != alive[1]) {
        const int winner = alive[0] ? 0 : 1;
        const auto& won = engagement.leads[winner];
        const auto& lost = engagement.leads[1 - winner];
        raid(won, lost, engagement.node);
        if (factionRole(won.faction) == Role::Raider && lost.cargo) {
            const auto fleet = m_fleets.find(won.id);
            if (fleet != m_fleets.end()) fleet->second.notoriety += 2.0f;
        }
        reported = won.id;
    }
    for (const auto& side : engagement.sides)
        for (const auto& member : side) {
            if (!member.fleet) continue;
            auto& fleet = m_fleets.at(member.fleet);
            fleet.state = FleetState::Idle;
            fleet.engagement = 0;
            fleet.joining = 0;
            fleet.moving = false;
            fleet.restTimer = 0;
            fleet.grace = RegroupSeconds;
            if (!reported) reported = member.fleet;
        }
    emit(EventKind::CombatResolved, reported ? reported : engagement.leads[0].id, engagement.node);
}

void ConquestWorld::tickEngagements(float seconds) {
    for (auto& engagement : m_engagements) {
        engagement.tickTimer += seconds;
        bool done = false;
        while (engagement.tickTimer >= LiveBattle::TickSeconds && !done) {
            engagement.tickTimer -= LiveBattle::TickSeconds;
            engagement.battle.step(m_random);
            syncEngagement(engagement);
            done = engagement.battle.over() || engagement.battle.stalemate() || engagement.battle.elapsed() >= MaxEngagementSeconds;
        }
        if (done) engagement.tickTimer = -1e9f;
    }
    for (std::size_t i = 0; i < m_engagements.size();) {
        if (m_engagements[i].tickTimer > -1e8f) { ++i; continue; }
        const auto finished = std::move(m_engagements[i]);
        m_engagements.erase(m_engagements.begin() + static_cast<std::ptrdiff_t>(i));
        auto copy = finished;
        finishEngagement(copy);
    }
}

namespace {
    // Which of two leading fleets a fleet would fight beside: 0, 1, or -1 if it keeps out of it.
    int sideFor(const ConquestWorld& world, const Fleet& fleet, const Fleet& a, const Fleet& b) {
        const bool againstA = world.hostileFleets(fleet, a), againstB = world.hostileFleets(fleet, b);
        if (againstA == againstB) return -1;
        return againstA ? 1 : 0;
    }
}

bool ConquestWorld::hostileFleets(const Fleet& a, const Fleet& b) const {
    return hostile(a, b);
}

void ConquestWorld::joinFights(float seconds) {
    m_joinTimer += seconds;
    if (m_joinTimer < JoinStep) return;
    m_joinTimer = 0;
    for (auto& entry : m_fleets) {
        auto& fleet = entry.second;
        if (fleet.state != FleetState::Idle || fleet.player || fleet.ward) continue;
        // A fleet that is on its way to a fight joins once it is close enough.
        if (fleet.joining) {
            const auto fight = fleet.joining;
            const auto it = std::find_if(m_engagements.begin(), m_engagements.end(), [&](const auto& e) { return e.id == fight; });
            const auto pending = std::find_if(m_combats.begin(), m_combats.end(), [&](const auto& c) { return c.id == fight; });
            glm::vec2 where;
            if (it != m_engagements.end()) where = it->position;
            else if (pending != m_combats.end()) where = pending->position;
            else { fleet.joining = 0; fleet.moving = false; continue; }
            if (glm::length(where - fleet.position) > JoinRange) continue;
            fleet.joining = 0;
            fleet.moving = false;
            // The side is picked again from the fight as it is now.
            if (it != m_engagements.end()) {
                const auto ward = fleet.guard ? m_fleets.find(fleet.guard) : m_fleets.end();
                int side = -1;
                if (ward != m_fleets.end() && ward->second.engagement == fight) {
                    for (int s = 0; s < 2; ++s)
                        for (const auto& member : it->sides[s]) if (member.fleet == ward->first) side = s;
                }
                if (side < 0) side = sideFor(*this, fleet, it->leads[0], it->leads[1]);
                if (side >= 0 && it->sides[side].size() <= MaxJoinersPerSide) joinEngagement(fleet, *it, side);
            } else {
                const auto& a = m_fleets.find(pending->first);
                const auto& b = m_fleets.find(pending->second);
                if (a == m_fleets.end() || b == m_fleets.end() || (a->second.player.has_value() == b->second.player.has_value())) continue;
                const int side = sideFor(*this, fleet, a->second, b->second);
                if (side >= 0) joinCombat(fleet, *pending, side == 0);
            }
            break;   // the container may have changed; the others get their turn next time
        }
    }
    for (auto& entry : m_fleets) {
        auto& fleet = entry.second;
        if (fleet.joining || (!free(fleet) && !(fleet.guard && fleet.state == FleetState::Idle && !fleet.docked))) continue;
        if (!armedRole(factionRole(fleet.faction))) continue;
        // A guard heads for the fight of its ward.
        if (fleet.guard) {
            const auto ward = m_fleets.find(fleet.guard);
            if (ward != m_fleets.end() && ward->second.state == FleetState::InCombat && ward->second.engagement) {
                fleet.joining = ward->second.engagement;
                fleet.moving = false;
                fleet.chase = 0;
            }
            continue;
        }
        if (fleet.grace > 0) continue;
        const Fleet* chosen = nullptr;
        std::uint32_t fight = 0;
        float nearest = JoinSightRange;
        for (const auto& engagement : m_engagements) {
            const float distance = glm::length(engagement.position - fleet.position);
            if (distance >= nearest) continue;
            const int side = sideFor(*this, fleet, engagement.leads[0], engagement.leads[1]);
            if (side < 0 || engagement.sides[side].size() > MaxJoinersPerSide) continue;
            nearest = distance;
            chosen = &engagement.leads[side];
            fight = engagement.id;
        }
        for (const auto& combat : m_combats) {
            const float distance = glm::length(combat.position - fleet.position);
            if (distance >= nearest || combat.joiners.size() >= MaxJoinersPerSide) continue;
            const auto a = m_fleets.find(combat.first);
            const auto b = m_fleets.find(combat.second);
            if (a == m_fleets.end() || b == m_fleets.end() || a->second.player.has_value() == b->second.player.has_value()) continue;
            if (sideFor(*this, fleet, a->second, b->second) < 0) continue;
            nearest = distance;
            chosen = &a->second;
            fight = combat.id;
        }
        if (!chosen) continue;
        fleet.joining = fight;
        fleet.moving = false;
        fleet.at = 0;
        fleet.docked = false;
        fleet.dockProgress = 0;
    }
}

void ConquestWorld::joinEngagement(Fleet& fleet, Engagement& engagement, int side) {
    EngagementMember member{fleet.id, 0, fleet.ships.size(), fleet.ships};
    member.begin = engagement.battle.add(side == 0, battleSide(fleet.ships));
    engagement.sides[side].push_back(std::move(member));
    fleet.state = FleetState::InCombat;
    fleet.engagement = engagement.id;
    fleet.moving = false;
    fleet.chase = 0;
    fleet.joining = 0;
}

void ConquestWorld::joinCombat(Fleet& fleet, PendingCombat& combat, bool withFirst) {
    const auto first = m_fleets.find(combat.first);
    const auto second = m_fleets.find(combat.second);
    if (first == m_fleets.end() || second == m_fleets.end()) return;
    const bool playerSide = (withFirst ? first : second)->second.player.has_value();
    if (playerSide) {
        fleet.state = FleetState::InCombat;
        fleet.engagement = combat.id;
        fleet.moving = false;
        fleet.chase = 0;
        fleet.joining = 0;
        combat.joiners.push_back({fleet.id, withFirst});
        return;
    }
    // Hostile ships are merged into the fleet they fight beside; the played fight spawns them.
    auto& host = (withFirst ? first : second)->second;
    auto ships = fleet.ships;
    host.ships.insert(host.ships.end(), ships.begin(), ships.end());
    setShips(host.id, host.ships);
    combat.hostileArrivals += static_cast<unsigned>(ships.size());
    combat.pendingHostiles.push_back(ships);
    const auto joinerId = fleet.id;
    m_fleets.erase(joinerId);
}

std::vector<FleetShips> ConquestWorld::takeHostileArrivals(std::uint32_t combatId) {
    for (auto& combat : m_combats)
        if (combat.id == combatId) {
            combat.hostileArrivals = 0;
            return std::exchange(combat.pendingHostiles, {});
        }
    return {};
}

std::vector<FleetId> ConquestWorld::takeFriendlyArrivals(std::uint32_t combatId) {
    std::vector<FleetId> result;
    for (auto& combat : m_combats)
        if (combat.id == combatId)
            for (auto& joiner : combat.joiners)
                if (!joiner.told) { joiner.told = true; result.push_back(joiner.fleet); }
    return result;
}

// A fight of the world becomes one the player plays: the hostile fleets are merged into one opponent
// and the ward with its guards fight beside the player.
void ConquestWorld::convertToPlayed(Engagement& engagement, FleetId playerId) {
    const auto player = m_fleets.find(playerId);
    if (player == m_fleets.end()) return;
    int wardSide = -1;
    for (int s = 0; s < 2; ++s)
        for (const auto& member : engagement.sides[s])
            if (member.fleet) {
                const auto fleet = m_fleets.find(member.fleet);
                if (fleet != m_fleets.end() && fleet->second.ward) wardSide = s;
            }
    if (wardSide < 0) return;
    syncEngagement(engagement);
    FleetId opponent = 0;
    std::vector<FleetId> hostiles, friends;
    for (const auto& member : engagement.sides[1 - wardSide]) if (member.fleet) hostiles.push_back(member.fleet);
    for (const auto& member : engagement.sides[wardSide]) if (member.fleet) friends.push_back(member.fleet);
    if (hostiles.empty()) return;
    opponent = hostiles.front();
    auto& boss = m_fleets.at(opponent);
    for (std::size_t i = 1; i < hostiles.size(); ++i) {
        auto& extra = m_fleets.at(hostiles[i]);
        boss.ships.insert(boss.ships.end(), extra.ships.begin(), extra.ships.end());
        m_fleets.erase(hostiles[i]);
    }
    setShips(opponent, boss.ships);
    PendingCombat combat{engagement.id, engagement.node, playerId, opponent, m_combatTimeout};
    combat.position = engagement.position;
    for (const auto id : friends) combat.joiners.push_back({id, true});
    const auto id = engagement.id;
    player->second.state = FleetState::InCombat;
    player->second.moving = false;
    player->second.engagement = id;
    boss.engagement = id;
    m_combats.push_back(std::move(combat));
    emit(EventKind::CombatRequested, playerId, engagement.node);
    engagement.tickTimer = -1e9f;   // removed by tickEngagements without finishing
    engagement.sides[0].clear();
    engagement.sides[1].clear();
}

bool ConquestWorld::joinEngagement(FleetId playerId, std::uint32_t engagementId, bool firstSide) {
    const auto player = m_fleets.find(playerId);
    if (player == m_fleets.end() || !player->second.player ||
        player->second.state != FleetState::Idle) return false;
    auto engagement = std::find_if(m_engagements.begin(), m_engagements.end(),
        [&](const Engagement& candidate) { return candidate.id == engagementId; });
    if (engagement == m_engagements.end()) return false;

    syncEngagement(*engagement);
    const int playerSide = firstSide ? 0 : 1;
    std::vector<FleetId> friends, hostiles;
    for (const auto& member : engagement->sides[playerSide])
        if (member.fleet && m_fleets.count(member.fleet)) friends.push_back(member.fleet);
    for (const auto& member : engagement->sides[1 - playerSide])
        if (member.fleet && m_fleets.count(member.fleet)) hostiles.push_back(member.fleet);
    if (friends.empty() || hostiles.empty()) return false;

    auto& flagship = player->second;
    flagship.position = engagement->position;
    flagship.heading = engagement->leads[playerSide].heading;
    flagship.state = FleetState::InCombat;
    flagship.moving = false;
    flagship.follow = 0;
    flagship.chase = 0;
    flagship.joining = 0;
    flagship.engagement = engagementId;

    PendingCombat combat{engagementId, engagement->node, playerId, hostiles.front(), m_combatTimeout};
    combat.position = engagement->position;
    for (const auto id : friends) {
        auto& fleet = m_fleets.at(id);
        fleet.position = engagement->position;
        fleet.state = FleetState::InCombat;
        fleet.moving = false;
        fleet.follow = 0;
        fleet.chase = 0;
        fleet.joining = 0;
        fleet.engagement = engagementId;
        combat.joiners.push_back({id, true});
    }

    auto& opponent = m_fleets.at(hostiles.front());
    FleetShips opposingShips = opponent.ships;
    for (std::size_t i = 1; i < hostiles.size(); ++i) {
        const auto extra = m_fleets.find(hostiles[i]);
        opposingShips.insert(opposingShips.end(), extra->second.ships.begin(), extra->second.ships.end());
        m_fleets.erase(extra);
    }
    setShips(opponent.id, std::move(opposingShips));
    opponent.position = engagement->position;
    opponent.state = FleetState::InCombat;
    opponent.moving = false;
    opponent.follow = 0;
    opponent.chase = 0;
    opponent.joining = 0;
    opponent.engagement = engagementId;

    m_engagements.erase(engagement);
    m_combats.push_back(std::move(combat));
    emit(EventKind::CombatRequested, playerId, m_combats.back().node);
    return true;
}

bool ConquestWorld::guard(FleetId guardId, FleetId wardId) {
    const auto guarding = m_fleets.find(guardId);
    if (guarding == m_fleets.end()) return false;
    auto& fleet = guarding->second;
    if (!wardId) {
        fleet.guard = 0;
        fleet.moving = false;
        return true;
    }
    const auto ward = m_fleets.find(wardId);
    if (ward == m_fleets.end() || guardId == wardId || fleet.player || fleet.state == FleetState::InCombat) return false;
    fleet.guard = wardId;
    fleet.chase = 0;
    fleet.moving = false;
    fleet.at = 0;
    fleet.docked = false;
    fleet.dockProgress = 0;
    unsigned guards = 0;
    for (const auto& entry : m_fleets) guards += entry.second.guard == wardId;
    const float angle = 2.4f + 1.7f * static_cast<float>(guards);
    fleet.guardSlot = glm::vec2(std::cos(angle), std::sin(angle)) * 0.03f;
    return true;
}

// Strained routes make police escort the convoys that sail them.
void ConquestWorld::assignGuards(Fleet& convoy) {
    const auto route = m_nodes.find(convoy.bound);
    if (route == m_nodes.end() || route->second.routeHealth > 0.7f || !convoy.cargo) return;
    Fleet* best = nullptr;
    float nearest = 0.8f;
    for (auto& entry : m_fleets) {
        auto& other = entry.second;
        if (!free(other) || !other.roaming || other.guard || factionRole(other.faction) != Role::Police ||
            majorFaction(other.faction) != majorFaction(convoy.faction)) continue;
        const float distance = glm::length(other.position - convoy.position);
        if (distance < nearest) { nearest = distance; best = &other; }
    }
    if (best) guard(best->id, convoy.id);
}

FleetId ConquestWorld::spawnWard(PlayerKey player, NodeId from, NodeId to) {
    const auto base = m_nodes.find(from);
    if (base == m_nodes.end() || !m_nodes.count(to)) return 0;
    abortEscort(player);
    FactionId faction = majorFaction(base->second.owner == PlayerFaction ? base->second.formerOwner : base->second.owner);
    if (!faction) faction = majorFactions().front();
    for (const auto sub : subFactions(faction))
        if (factionRole(sub) == Role::Trader) { faction = sub; break; }
    auto ships = composeFleet(faction, WardBudget, m_random, base->second.base);
    if (ships.empty()) return 0;
    const auto id = addFleet(faction, std::move(ships), from, false);
    auto& ward = m_fleets.at(id);
    ward.ward = true;
    ward.restTimer = 0;
    ward.position += glm::vec2(0.03f, 0.02f);
    ward.offset = ward.position - base->second.dockPoint();
    EscortMission mission;
    mission.player = player;
    mission.ward = id;
    mission.from = from;
    mission.to = to;
    mission.timer = EscortWaitSeconds;
    m_escorts.push_back(mission);
    return id;
}

const EscortMission* ConquestWorld::escort(PlayerKey player) const {
    for (const auto& mission : m_escorts)
        if (mission.player == player) return &mission;
    return nullptr;
}

bool ConquestWorld::startEscort(PlayerKey player) {
    for (auto& mission : m_escorts) {
        if (mission.player != player || mission.state != EscortState::Waiting) continue;
        const auto fleetId = playerFleet(player);
        const auto ward = m_fleets.find(mission.ward);
        if (!fleetId || ward == m_fleets.end()) return false;
        const auto& mine = m_fleets.at(*fleetId);
        if (mine.state == FleetState::InCombat || ward->second.state == FleetState::InCombat) return false;
        if (glm::length(mine.position - ward->second.position) > InteractRange * 1.5f) return false;
        if (!order(mission.ward, mission.to)) return false;
        const float base = ward->second.speed / std::max(ward->second.pace, 0.1f);
        setPace(mission.ward, std::min(1.0f, WardSpeedShare * mine.speed / std::max(base, 1e-4f)));
        mission.state = EscortState::Underway;
        mission.outside = 0;
        emit(EventKind::EscortStarted, *fleetId, mission.to, mission.ward);
        return true;
    }
    return false;
}

void ConquestWorld::releaseWard(FleetId wardId) {
    const auto found = m_fleets.find(wardId);
    if (found == m_fleets.end()) return;
    auto& ward = found->second;
    ward.ward = false;
    ward.roaming = true;
    ward.restTimer = 0;
    ward.pace = 1.0f;
    updateSpeed(ward);
}

void ConquestWorld::endEscort(EscortMission& mission, EventKind kind) {
    const auto fleetId = playerFleet(mission.player);
    emit(kind, fleetId ? *fleetId : 0, mission.to, mission.ward);
    if (kind == EventKind::EscortCompleted) {
        m_fleets.erase(mission.ward);
    } else {
        releaseWard(mission.ward);
        if (const auto* base = node(mission.from)) adjustStanding(mission.player, majorFaction(base->owner), -3.0f);
    }
}

void ConquestWorld::abortEscort(PlayerKey player, bool failed) {
    for (auto it = m_escorts.begin(); it != m_escorts.end(); ++it) {
        if (it->player != player) continue;
        auto mission = *it;
        m_escorts.erase(it);
        endEscort(mission, failed ? EventKind::EscortFailed : EventKind::EscortAborted);
        return;
    }
}

void ConquestWorld::tickEscorts(float seconds) {
    for (std::size_t i = 0; i < m_escorts.size();) {
        auto& mission = m_escorts[i];
        const auto ward = m_fleets.find(mission.ward);
        const auto fleetId = playerFleet(mission.player);
        std::optional<EventKind> ended;
        if (ward == m_fleets.end()) {
            ended = EventKind::EscortFailed;
        } else if (!fleetId) {
            ended = EventKind::EscortAborted;
        } else if (mission.state == EscortState::Waiting) {
            mission.timer -= seconds;
            if (mission.timer <= 0) ended = EventKind::EscortFailed;
        } else {
            auto& mine = m_fleets.at(*fleetId);
            auto& convoy = ward->second;
            const float distance = glm::length(mine.position - convoy.position);
            if (convoy.state == FleetState::Idle && !convoy.moving && convoy.at == mission.to) {
                ended = EventKind::EscortCompleted;
            } else if (convoy.state == FleetState::Idle && !convoy.moving) {
                // A fight is over: the convoy sails on.
                order(convoy.id, mission.to);
                convoy.grace = 0;
            } else if (convoy.state == FleetState::InCombat) {
                const auto fight = std::find_if(m_engagements.begin(), m_engagements.end(), [&](const auto& e) { return e.id == convoy.engagement; });
                if (fight != m_engagements.end() && mine.state == FleetState::Idle && !mine.docked && distance <= EscortRange * 1.5f)
                    convertToPlayed(*fight, *fleetId);
            }
            if (!ended && mine.state != FleetState::InCombat && convoy.state != FleetState::InCombat) {
                if (distance > EscortRange) mission.outside += seconds;
                else mission.outside = std::max(0.0f, mission.outside - seconds * 0.5f);
                if (mission.outside > EscortSlackSeconds) ended = EventKind::EscortAborted;
            }
        }
        if (!ended) { ++i; continue; }
        auto finished = mission;
        m_escorts.erase(m_escorts.begin() + static_cast<std::ptrdiff_t>(i));
        endEscort(finished, *ended);
    }
}

}
