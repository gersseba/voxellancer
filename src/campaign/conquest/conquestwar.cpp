// The strategic layer of the world: crime and heat, strikes on criminal bases, and the wars
// between the lawful factions with their assaults and captures.
#include <random>
#include "conquestworld.h"

#include <algorithm>

#include "conquestbattle.h"

#include <glm/geometric.hpp>

namespace conquest {

namespace {
    constexpr float AssaultMargin = 1.2f;       // an operation needs this much more rating than the defenders
    constexpr unsigned MaxOperationFleets = 3;
    constexpr float AttackersWaitSeconds = 25.0f; // the siege starts this long after the first fleet arrives
    constexpr float OperationTimeout = 900.0f;

    std::pair<FactionId, FactionId> pairOf(FactionId a, FactionId b) {
        a = majorFaction(a);
        b = majorFaction(b);
        return {std::min(a, b), std::max(a, b)};
    }

    // The sub faction whose ships hold a base of this owner.
    FactionId garrisonFaction(FactionId owner) {
        if (factionRole(owner) != Role::None) return owner;
        const auto subs = subFactions(majorFaction(owner));
        for (const auto role : {Role::Police, Role::Military})
            for (const auto sub : subs)
                if (factionRole(sub) == role) return sub;
        return subs.empty() ? owner : subs.front();
    }

    bool lawful(FactionId faction) {
        const auto* info = factionInfo(majorFaction(faction));
        return info && info->alignment == Alignment::Good;
    }
}

float ConquestWorld::defenseOf(NodeKind kind) const {
    switch (kind) {
    case NodeKind::Planet: return 12.0f;
    case NodeKind::Station: return 6.0f;
    case NodeKind::Moon: return 4.0f;
    default: return 0.0f;
    }
}

const char* treatyName(Treaty treaty) {
    switch (treaty) {
    case Treaty::War: return "WAR";
    case Treaty::Peace: return "PEACE";
    case Treaty::Trade: return "TRADE AGREEMENT";
    case Treaty::Alliance: return "ALLIANCE";
    }
    return "";
}

float treatyRelation(Treaty treaty) {
    switch (treaty) {
    case Treaty::War: return -60.0f;
    case Treaty::Peace: return 0.0f;
    case Treaty::Trade: return 30.0f;
    case Treaty::Alliance: return 80.0f;
    }
    return 0.0f;
}

Treaty treatyOfRelation(float value) {
    if (hostileValue(value)) return Treaty::War;
    return value < 20 ? Treaty::Peace : value < 60 ? Treaty::Trade : Treaty::Alliance;
}

Treaty ConquestWorld::treaty(FactionId a, FactionId b) const {
    const auto found = m_treaties.find(pairOf(a, b));
    return found != m_treaties.end() ? found->second : treatyOfRelation(factionRelation(a, b));
}

void ConquestWorld::setTreaty(FactionId a, FactionId b, Treaty treaty) {
    if (fixedRelation(a, b)) return;
    m_treaties[pairOf(a, b)] = treaty;
}

float ConquestWorld::relation(FactionId a, FactionId b) const {
    if (fixedRelation(a, b)) return factionRelation(a, b);
    return treatyRelation(treaty(a, b));
}

void ConquestWorld::setRelation(FactionId a, FactionId b, float value) {
    setTreaty(a, b, treatyOfRelation(value));
}

unsigned ConquestWorld::raids(FactionId criminal, FactionId victim) const {
    const auto found = m_raids.find({criminal, majorFaction(victim)});
    return found == m_raids.end() ? 0 : found->second;
}

void ConquestWorld::report(std::string text) {
    m_news.push_back({m_time, std::move(text)});
    while (m_news.size() > NewsLimit) m_news.pop_front();
}

// A raider fleet that beats a lawful one heats up the area and counts towards a strike.
void ConquestWorld::raid(const Fleet& winner, const Fleet& loser, NodeId) {
    const auto* raider = factionInfo(winner.faction);
    if (!raider || raider->alignment != Alignment::Evil || raider->role != Role::Raider || !lawAbiding(loser.faction)) return;
    const auto victim = majorFaction(loser.faction);
    ++m_raids[{winner.faction, victim}];
    ++m_stats.raids;
    setTreasury(winner.faction, treasury(winner.faction) + loser.strength * LootShare * CostPerRating);
    const auto near = nearestNode(winner.position);
    if (near) {
        auto& node = m_nodes.at(near);
        node.heat = std::min(MaxHeat, node.heat + RaidHeat);
        report(std::string(factionName(winner.faction)) + " RAIDED A " + factionName(victim) + " FLEET NEAR " + node.name);
    }
}

void ConquestWorld::takeCargo(FleetId id) {
    const auto found = m_fleets.find(id);
    if (found != m_fleets.end()) found->second.cargo = 0;
}

void ConquestWorld::plunder(FleetId id) {
    const auto found = m_fleets.find(id);
    if (found == m_fleets.end()) return;
    auto& victim = found->second;
    victim.grace = std::max(victim.grace, PlunderSeconds);
    if (!lawful(victim.faction)) return;
    if (const auto near = nearestNode(victim.position)) {
        auto& node = m_nodes.at(near);
        node.heat = std::min(MaxHeat, node.heat + RaidHeat);
        report(std::string("A ") + factionName(majorFaction(victim.faction)) + " FLEET WAS ROBBED NEAR " + node.name);
    }
}

bool ConquestWorld::busy(FactionId major) const {
    const auto cooldown = m_cooldown.find(major);
    if (cooldown != m_cooldown.end() && cooldown->second > 0) return true;
    for (const auto& operation : m_operations)
        if (operation.attacker == major) return true;
    return false;
}

std::vector<FleetId> ConquestWorld::availableMilitary(FactionId major) const {
    std::vector<FleetId> found;
    for (const auto& entry : m_fleets) {
        const auto& fleet = entry.second;
        if (!fleet.player && fleet.roaming && fleet.mission == Mission::None && fleet.state == FleetState::Idle &&
            factionRole(fleet.faction) == Role::Military && majorFaction(fleet.faction) == major)
            found.push_back(entry.first);
    }
    std::stable_sort(found.begin(), found.end(), [&](FleetId a, FleetId b) {
        return m_fleets.at(a).strength > m_fleets.at(b).strength;
    });
    return found;
}

bool ConquestWorld::startOperation(Mission kind, FactionId attacker, NodeId target, float needed) {
    Operation operation{m_nextOperation, kind, attacker, target, {}};
    float force = 0;
    for (const auto id : availableMilitary(attacker)) {
        if (operation.fleets.size() >= MaxOperationFleets || force >= needed) break;
        operation.fleets.push_back(id);
        force += m_fleets.at(id).strength;
    }
    if (operation.fleets.empty() || force < needed) return false;
    ++m_nextOperation;
    for (const auto id : operation.fleets) {
        auto& fleet = m_fleets.at(id);
        fleet.mission = kind;
        fleet.missionTarget = target;
        order(id, target);
    }
    m_operations.push_back(std::move(operation));
    return true;
}

void ConquestWorld::think() {
    thinkStrikes();
    thinkDiplomacy();
    thinkWars();
    thinkReprisals();
}

// Enough raids on one faction and it hits back at the base of the raiders.
void ConquestWorld::thinkStrikes() {
    for (auto& entry : m_raids) {
        const auto criminal = entry.first.first, victim = entry.first.second;
        if (entry.second < StrikeRaids || busy(victim)) continue;
        const Node* base = nullptr;
        for (const auto& node : m_nodes)
            if (node.second.owner == criminal && (!node.second.hidden || node.second.revealed)) { base = &node.second; break; }
        if (!base) continue;
        float needed = base->defense;
        for (const auto& other : m_fleets)
            if (!other.second.player && other.second.at == base->id && !other.second.moving &&
                majorFaction(other.second.faction) == majorFaction(criminal))
                needed += other.second.strength;
        if (!startOperation(Mission::Strike, victim, base->id, needed * AssaultMargin)) continue;
        entry.second = 0;
        ++m_stats.strikes;
        report(std::string(factionName(victim)) + " LAUNCHES A STRIKE ON " + base->name);
    }
}

// Factions do not keep score of each other. Now and then a pair that is free to choose changes
// its state: peace turns into a trade agreement or a war, trade into an alliance, and so on.
void ConquestWorld::thinkDiplomacy() {
    std::vector<FactionId> majors;
    for (const auto major : majorFactions())
        if (major != faction::Ashen) majors.push_back(major);
    for (std::size_t i = 0; i < majors.size(); ++i)
        for (std::size_t j = i + 1; j < majors.size(); ++j) {
            const auto a = majors[i], b = majors[j];
            if (fixedRelation(a, b) || std::uniform_real_distribution<float>(0, 1)(m_random) >= TreatyChance) continue;
            const auto before = treaty(a, b);
            const auto roll = static_cast<unsigned>(m_random() % 100);
            auto after = before;
            switch (before) {
            case Treaty::Peace: after = roll < 40 ? Treaty::War : Treaty::Trade; break;
            case Treaty::Trade: after = roll < 15 ? Treaty::War : roll < 45 ? Treaty::Alliance : Treaty::Peace; break;
            case Treaty::Alliance: after = roll < 70 ? Treaty::Peace : Treaty::Trade; break;
            case Treaty::War: after = Treaty::Peace; break;
            }
            setTreaty(a, b, after);
            if (after == Treaty::War) ++m_stats.wars;
            if (before == Treaty::War) ++m_stats.ceasefires;
            report(after == Treaty::War ? std::string(factionName(a)) + " AND " + factionName(b) + " ARE AT WAR"
                : before == Treaty::War ? std::string(factionName(a)) + " AND " + factionName(b) + " MAKE PEACE"
                : std::string(factionName(a)) + " AND " + factionName(b) + ": " + treatyName(after));
        }
}

// At war each side picks the enemy base that
// is worth the most and the cheapest to take and marches on it.
void ConquestWorld::thinkWars() {
    std::vector<FactionId> majors;
    for (const auto major : majorFactions())
        if (lawful(major)) majors.push_back(major);
    for (std::size_t i = 0; i < majors.size(); ++i)
        for (std::size_t j = i + 1; j < majors.size(); ++j) {
            const auto a = majors[i], b = majors[j];
            if (!atWar(a, b)) continue;
            // A faction that cannot pay for its fleets any more makes peace.
            if (treasury(a) < ExhaustedTreasury || treasury(b) < ExhaustedTreasury) {
                setRelation(a, b, CeasefireRelation);
                ++m_stats.ceasefires;
                report(std::string("EXHAUSTED, ") + factionName(treasury(a) < treasury(b) ? a : b) + " SUES FOR PEACE");
                continue;
            }
            for (const auto attacker : {a, b}) {
                const auto defender = attacker == a ? b : a;
                if (busy(attacker)) continue;
                const auto military = availableMilitary(attacker);
                if (military.empty()) continue;
                const auto from = m_fleets.at(military.front()).position;
                const Node* best = nullptr;
                float bestScore = -1e9f, bestNeed = 0;
                for (const auto& entry : m_nodes) {
                    const auto& node = entry.second;
                    if (majorFaction(node.owner) != defender || node.hidden) continue;
                    if (node.kind != NodeKind::Station && node.kind != NodeKind::Moon && node.kind != NodeKind::Planet) continue;
                    // A planet falls only once its stations and moons are lost.
                    if (node.kind == NodeKind::Planet) {
                        bool held = false;
                        for (const auto& other : m_nodes)
                            held = held || (other.second.orbit.parent == node.id && majorFaction(other.second.owner) == defender);
                        if (held) continue;
                    }
                    float need = node.defense;
                    for (const auto& other : m_fleets)
                        if (!other.second.player && other.second.at == node.id && !other.second.moving &&
                            majorFaction(other.second.faction) == defender)
                            need += other.second.strength;
                    const float value = node.kind == NodeKind::Planet ? 3.0f : node.trades ? 2.0f : 1.0f;
                    const float score = value * 3.0f - need / 4.0f - glm::length(node.position - from);
                    if (score > bestScore) { bestScore = score; best = &node; bestNeed = need; }
                }
                if (best && startOperation(Mission::Assault, attacker, best->id, bestNeed * AssaultMargin)) {
                    ++m_stats.assaults;
                    report(std::string(factionName(attacker)) + " MARCHES ON " + best->name);
                }
            }
        }
}

void ConquestWorld::tickOperations(float seconds) {
    for (auto& entry : m_cooldown) entry.second = std::max(0.0f, entry.second - seconds);
    for (std::size_t i = 0; i < m_operations.size();) {
        auto& operation = m_operations[i];
        operation.elapsed += seconds;
        operation.fleets.erase(std::remove_if(operation.fleets.begin(), operation.fleets.end(),
            [&](FleetId id) { return !m_fleets.count(id); }), operation.fleets.end());
        std::size_t arrived = 0;
        for (const auto id : operation.fleets) {
            auto& fleet = m_fleets.at(id);
            if (fleet.at == operation.target && !fleet.moving) ++arrived;
            else if (fleet.state == FleetState::Idle && !fleet.moving && !fleet.chase) order(id, operation.target);
        }
        if (arrived) operation.arrivedFor += seconds;
        const bool ready = arrived && (arrived == operation.fleets.size() || operation.arrivedFor >= AttackersWaitSeconds);
        if (!ready && !operation.fleets.empty() && operation.elapsed < OperationTimeout) {
            ++i;
            continue;
        }
        auto finished = operation;
        m_operations.erase(m_operations.begin() + static_cast<std::ptrdiff_t>(i));
        if (ready) siege(finished);
        else endOperation(finished, OperationCooldown);
    }
}

// The fleets at the target fight the base's real fleets and its garrison in one battle.
void ConquestWorld::siege(Operation& operation) {
    auto& node = m_nodes.at(operation.target);
    const auto defenderMajor = majorFaction(node.owner);
    BattleSide attackers, defenders;
    std::vector<std::pair<FleetId, std::size_t>> attackerSlices, defenderSlices;
    for (const auto id : operation.fleets) {
        const auto& fleet = m_fleets.at(id);
        if (fleet.at != operation.target || fleet.moving) continue;
        const auto side = battleSide(fleet.ships);
        attackers.insert(attackers.end(), side.begin(), side.end());
        attackerSlices.push_back({id, side.size()});
    }
    for (const auto& entry : m_fleets) {
        const auto& fleet = entry.second;
        if (fleet.player || fleet.at != operation.target || fleet.moving || fleet.state != FleetState::Idle ||
            fleet.mission != Mission::None || majorFaction(fleet.faction) != defenderMajor) continue;
        const auto side = battleSide(fleet.ships);
        defenders.insert(defenders.end(), side.begin(), side.end());
        defenderSlices.push_back({entry.first, side.size()});
    }
    if (node.defense >= 0.5f) {
        const auto garrison = battleSide(composeFleet(garrisonFaction(node.owner == PlayerFaction ? node.formerOwner : node.owner), node.defense, m_random, node.base));
        defenders.insert(defenders.end(), garrison.begin(), garrison.end());
    }
    const auto report = defenders.empty() ? BattleReport{std::vector<float>(attackers.size(), 1.0f), {}, BattleReport::Winner::First}
        : resolveBattle(attackers, defenders, m_random);
    const bool won = report.winner == BattleReport::Winner::First;
    const auto apply = [&](const std::vector<std::pair<FleetId, std::size_t>>& slices, const std::vector<float>& health) {
        std::size_t offset = 0;
        for (const auto& slice : slices) {
            const std::vector<float> part(health.begin() + static_cast<std::ptrdiff_t>(offset),
                health.begin() + static_cast<std::ptrdiff_t>(offset + slice.second));
            offset += slice.second;
            const auto ships = survivors(m_fleets.at(slice.first).ships, part);
            if (ships.empty()) removeFleet(slice.first, operation.target);
            else {
                setShips(slice.first, ships);
                m_fleets.at(slice.first).grace = 8.0f;
            }
        }
    };
    apply(attackerSlices, report.first);
    apply(defenderSlices, report.second);
    node.defense = won ? 0.0f : node.defense * 0.5f;
    const std::string attackerName = factionName(operation.attacker);
    if (won) {
        node.heat = 0;
        if (operation.kind == Mission::Assault) capture(operation.target, operation.attacker);
        else this->report(attackerName + " DESTROYED THE DEFENCES OF " + node.name);
    } else {
        this->report(std::string(operation.kind == Mission::Assault ? "THE ASSAULT ON " : "THE STRIKE ON ") + node.name + " WAS REPELLED");
    }
    endOperation(operation, OperationCooldown);
}

void ConquestWorld::capture(NodeId id, FactionId attacker) {
    auto& node = m_nodes.at(id);
    const auto previous = node.owner;
    node.holder = 0;
    node.formerOwner = 0;
    const auto rightful = majorFaction(node.rightful);
    const bool restored = isGood(majorFaction(attacker)) && rightful && rightful != majorFaction(attacker) &&
        !isGood(rightful) && !isEvil(rightful) && node.kind != NodeKind::Planet;
    node.owner = restored ? node.rightful : node.kind == NodeKind::Planet ? attacker : garrisonFaction(attacker);
    for (auto& slot : m_slots)
        if (slot.home == id) slot.count = 0;
    addPatrol(restored ? node.rightful : garrisonFaction(attacker), 3.0f, id, 1, false);
    ++m_stats.captures;
    if (restored) report(std::string(factionName(attacker)) + " FREED " + node.name + " FROM " + factionName(previous) + " AND RETURNED IT TO " + factionName(rightful));
    else report(std::string(factionName(attacker)) + " CAPTURED " + node.name + " FROM " + factionName(previous));
}

// A faction that lost a base to the player marches to take it back once it is hostile to the holder.
void ConquestWorld::thinkReprisals() {
    for (const auto& entry : m_nodes) {
        const auto& node = entry.second;
        if (node.owner != PlayerFaction || !node.holder) continue;
        const auto attacker = majorFaction(node.formerOwner);
        if (!attacker || busy(attacker) || !hostileToPlayer(node.holder, attacker)) continue;
        float need = node.defense;
        for (const auto& other : m_fleets)
            if (!other.second.player && other.second.at == node.id && !other.second.moving &&
                majorFaction(other.second.faction) == PlayerFaction)
                need += other.second.strength;
        if (startOperation(Mission::Assault, attacker, node.id, need * AssaultMargin)) {
            ++m_stats.assaults;
            report(std::string(factionName(attacker)) + " MARCHES ON " + node.name + " TO TAKE IT BACK");
        }
    }
}

bool ConquestWorld::canClaim(PlayerKey player, NodeId id) const {
    const auto found = m_nodes.find(id);
    const auto fleet = playerFleet(player);
    if (found == m_nodes.end() || !fleet) return false;
    const auto& node = found->second;
    const auto& ours = m_fleets.at(*fleet);
    return (node.kind == NodeKind::Station || node.kind == NodeKind::Moon) && node.owner != PlayerFaction &&
        majorFaction(node.owner) && (!node.hidden || node.revealed) &&
        ours.at == id && !ours.moving && ours.state == FleetState::Idle;
}

ConquestWorld::Claim ConquestWorld::claimBase(PlayerKey player, NodeId id, const BattleSide& attackers) {
    Claim claim;
    auto& node = m_nodes.at(id);
    const auto owner = node.owner;
    const auto defenderMajor = majorFaction(owner);
    BattleSide defenders;
    FleetShips carried;   // the same ships, to name the ones that were lost
    std::vector<std::pair<FleetId, std::size_t>> slices;
    for (const auto& entry : m_fleets) {
        const auto& fleet = entry.second;
        if (fleet.player || fleet.at != id || fleet.moving || fleet.state != FleetState::Idle ||
            majorFaction(fleet.faction) != defenderMajor) continue;
        const auto side = battleSide(fleet.ships);
        defenders.insert(defenders.end(), side.begin(), side.end());
        carried.insert(carried.end(), fleet.ships.begin(), fleet.ships.end());
        slices.push_back({entry.first, side.size()});
    }
    if (node.defense >= 0.5f) {
        const auto ships = composeFleet(garrisonFaction(owner), node.defense, m_random, node.base);
        const auto garrison = battleSide(ships);
        defenders.insert(defenders.end(), garrison.begin(), garrison.end());
        carried.insert(carried.end(), ships.begin(), ships.end());
    }
    const auto battle = defenders.empty() ? BattleReport{std::vector<float>(attackers.size(), 1.0f), {}, BattleReport::Winner::First}
        : resolveBattle(attackers, defenders, m_random);
    claim.won = battle.winner == BattleReport::Winner::First;
    claim.health = battle.first;
    for (std::size_t i = 0; i < carried.size() && i < battle.second.size(); ++i)
        if (battle.second[i] <= 0) claim.destroyed.push_back(carried[i]);
    std::size_t offset = 0;
    for (const auto& slice : slices) {
        const std::vector<float> part(battle.second.begin() + static_cast<std::ptrdiff_t>(offset),
            battle.second.begin() + static_cast<std::ptrdiff_t>(offset + slice.second));
        offset += slice.second;
        const auto ships = survivors(m_fleets.at(slice.first).ships, part);
        if (ships.empty()) removeFleet(slice.first, id);
        else setShips(slice.first, ships);
    }
    node.defense = claim.won ? defenseOf(node.kind) * 0.5f : node.defense * 0.5f;
    if (!claim.won) return claim;
    node.heat = 0;
    node.formerOwner = owner;
    node.holder = player;
    node.owner = PlayerFaction;
    for (auto& slot : m_slots)
        if (slot.home == id) slot.count = 0;
    ++m_stats.captures;
    report(std::string("YOU TOOK ") + node.name + " FROM " + factionName(owner));
    return claim;
}

std::uint32_t ConquestWorld::incomeOf(PlayerKey player) const {
    std::uint32_t total = 0;
    for (const auto& entry : m_nodes) {
        if (entry.second.owner != PlayerFaction || entry.second.holder != player) continue;
        total += entry.second.kind == NodeKind::Moon ? 150u : 400u;
    }
    return total;
}

void ConquestWorld::endOperation(const Operation& operation, float cooldown) {
    for (const auto id : operation.fleets) {
        const auto found = m_fleets.find(id);
        if (found == m_fleets.end()) continue;
        found->second.mission = Mission::None;
        found->second.missionTarget = 0;
        found->second.restTimer = 0;
    }
    m_cooldown[operation.attacker] = cooldown;
    if (operation.kind != Mission::Assault) return;
    // A fought-out war cools down.
    for (const auto other : majorFactions())
        if (other != operation.attacker && lawful(other) && atWar(operation.attacker, other)) {
            setRelation(operation.attacker, other, CeasefireRelation);
            ++m_stats.ceasefires;
            report(std::string("CEASEFIRE BETWEEN ") + factionName(operation.attacker) + " AND " + factionName(other));
        }
}

}
