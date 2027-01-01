#include "fleetcommander.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ai/flightcontroller.h"
#include "combat/fightseed.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "utils/safenormalize.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"

namespace {
    constexpr std::uint64_t TicksPerSecond = 30;
    constexpr float ThreatRange = 900.0f;
    // Battle lines close up until they are this far from the enemy.
    constexpr float ContactRange = 750.0f;
    constexpr float RegroupRange = 900.0f;
    // Bombers of a battle line stop waiting for an opening after this long.
    constexpr std::uint64_t BomberPatience = 20 * TicksPerSecond;

    std::uint64_t ticks(float seconds) { return static_cast<std::uint64_t>(seconds * TicksPerSecond); }

    template<typename Ships, typename Score>
    Ship* best(const Ships& ships, const Score& score) {
        Ship* found = nullptr;
        float highest = -std::numeric_limits<float>::max();
        for (Ship* ship : ships)
            if (const float value = score(*ship); value > highest) {
                highest = value;
                found = ship;
            }
        return found;
    }

    glm::vec3 flat(const glm::vec3& direction) {
        return safeNormalize(glm::vec3(direction.x, 0, direction.z), glm::vec3(0, 0, -1));
    }
}

bool threatens(const WorldObject& ship, const WorldObject& target) {
    const auto offset = target.position() - ship.position();
    const float distance = glm::length(offset);
    return distance > 0 && distance < ThreatRange &&
        glm::dot(ship.orientation() * glm::vec3(0, 0, -1), offset / distance) > 0.94f;
}

bool shieldsDown(WorldObject& ship) {
    const auto& slots = ship.components().shieldSlots();
    return std::none_of(slots.begin(), slots.end(), [](const auto& slot) {
        return slot->shield() && !slot->shield()->depleted();
    });
}

void FleetStyle::validate() const {
    if (static_cast<std::size_t>(tactic) >= FleetTacticNames.size() || !std::isfinite(range) || !std::isfinite(breakOff) ||
            range < 0.25f || range > 4.0f || breakOff < 0.0f || breakOff > 4.0f)
        throw std::invalid_argument("Invalid fleet style.");
}

FleetCommander::FleetCommander(World& world, const FleetStyle& style, std::uint64_t seed):
    m_world(world), m_style(style), m_tactic(style.tactic)
{
    style.validate();
    m_random = combat::streamGenerator(seed, combat::SeedStream::Fleet, 0);
}

float FleetCommander::random(float from, float to) { return combat::uniform(m_random, from, to); }

void FleetCommander::add(Ship& ship, PilotRank rank) {
    if (auto* known = find(ship)) {
        known->player = false;
        known->rank = rank;
        return;
    }
    Member member;
    member.handle = ship.handle<WorldObject>();
    member.rank = rank;
    member.shipClass = ship.shipClass();
    member.startVoxels = static_cast<float>(std::max<std::size_t>(1, ship.voxelCount()));
    m_members.push_back(member);
}

void FleetCommander::addPlayer(Ship& ship) {
    add(ship, PilotRank::Ace);
    find(ship)->player = true;
}

const FleetCommander::Member* FleetCommander::find(const Ship& ship) const {
    for (const auto& member : m_members)
        if (member.handle.get() == &ship) return &member;
    return nullptr;
}

FleetCommander::Member* FleetCommander::find(const Ship& ship) {
    return const_cast<Member*>(static_cast<const FleetCommander*>(this)->find(ship));
}

std::vector<FleetCommander::Member*> FleetCommander::alive() {
    std::vector<Member*> ships;
    for (auto& member : m_members)
        if (member.handle.valid()) ships.push_back(&member);
    return ships;
}

const FleetOrder& FleetCommander::orderFor(const Ship& ship) const {
    static const FleetOrder none;
    const auto* member = find(ship);
    return member && !member->player ? member->order : none;
}

void FleetCommander::reportTarget(const Ship& ship, WorldObject* target) {
    if (auto* member = find(ship)) member->target = target ? target->handle<WorldObject>() : Handle<WorldObject>();
}

unsigned FleetCommander::attackers(const WorldObject* target, const Ship& except) const {
    return static_cast<unsigned>(std::count_if(m_members.begin(), m_members.end(), [&](const Member& member) {
        return member.handle.valid() && member.handle.get() != &except && target && member.target.get() == target;
    }));
}

const Ship* FleetCommander::leader() const { return static_cast<const Ship*>(m_leader.get()); }

bool FleetCommander::confused() const { return m_world.simulationTickIndex() < m_confusedUntil; }

bool FleetCommander::hasFriends(const Ship& ship) const {
    return std::any_of(m_members.begin(), m_members.end(), [&](const Member& member) {
        return member.handle.valid() && member.handle.get() != &ship && !isCargoClass(member.shipClass);
    });
}

FleetTactic FleetCommander::fitting(const std::vector<Member*>& ships) const {
    std::size_t cargo = 0, heavy = 0, battleships = 0;
    for (const auto* ship : ships) {
        cargo += isCargoClass(ship->shipClass);
        heavy += isHeavyClass(ship->shipClass);
        battleships += ship->shipClass == ShipClass::Battleship;
    }
    if (m_style.tactic == FleetTactic::Independent || m_style.tactic == FleetTactic::Swarm) return m_style.tactic;
    if (cargo && cargo < ships.size()) return FleetTactic::Convoy;
    if (m_style.tactic == FleetTactic::Convoy) return FleetTactic::WingPairs;
    if (m_style.tactic == FleetTactic::BattleLine && heavy < 2 && !battleships) return FleetTactic::WingPairs;
    return m_style.tactic;
}

void FleetCommander::updateLeader(const std::vector<Member*>& ships) {
    if (m_leader.valid() && m_leader->components().hasCaptain()) return;
    std::vector<Member*> captains;
    for (auto* ship : ships)
        if (ship->handle->components().hasCaptain()) captains.push_back(ship);
    if (captains.empty()) {
        m_leader = Handle<WorldObject>();
        return;
    }
    const auto* next = *std::max_element(captains.begin(), captains.end(),
        [](const Member* a, const Member* b) { return a->rank < b->rank; });
    m_leader = next->handle;
    // A tactician takes over at once.
    const bool tactician = std::any_of(ships.begin(), ships.end(),
        [](const Member* ship) { return ship->handle->components().crew(CrewRole::Tactician) > 0; });
    if (!tactician && m_hadLeader && m_tactic != FleetTactic::Swarm && m_tactic != FleetTactic::Independent)
        m_confusedUntil = m_world.simulationTickIndex() + ticks(random(3, 5));
    m_hadLeader = true;
}

void FleetCommander::update(std::vector<Handle<WorldObject>>& targets) {
    const auto tick = m_world.simulationTickIndex();
    if (tick < m_nextPlan) return;
    m_nextPlan = tick + TicksPerSecond;
    const auto ships = alive();
    Enemies enemies;
    for (auto& target : targets)
        if (auto* ship = dynamic_cast<Ship*>(target.get())) enemies.push_back(ship);
    for (auto* ship : ships) ship->order = FleetOrder();
    m_tactic = fitting(ships);
    updateLeader(ships);
    if (enemies.empty() || confused()) return;
    switch (m_tactic) {
    case FleetTactic::Independent: break;
    case FleetTactic::WingPairs: guard(ships); pairs(ships, enemies); break;
    case FleetTactic::BattleLine: battleLine(ships, enemies); break;
    case FleetTactic::FocusFire: focusFire(ships, enemies); break;
    case FleetTactic::HitAndRun: hitAndRun(ships, enemies); break;
    case FleetTactic::Swarm: swarm(ships, enemies); break;
    case FleetTactic::Convoy: convoy(ships, enemies); break;
    }
}

// Gunships stay with the ship that needs them most: the player's, otherwise the largest other one.
void FleetCommander::guard(const std::vector<Member*>& ships) {
    for (auto* ship : ships) {
        if (ship->shipClass != ShipClass::Gunship) continue;
        const Member* ward = nullptr;
        for (const auto* other : ships) {
            if (other == ship || (other->shipClass == ShipClass::Gunship && !other->player)) continue;
            if (!ward || (other->player && !ward->player) ||
                    (other->player == ward->player && other->startVoxels > ward->startVoxels)) ward = other;
        }
        if (ward) ship->order.ward = ward->handle;
    }
}

void FleetCommander::pairs(std::vector<Member*> ships, const Enemies& enemies) {
    ships.erase(std::remove_if(ships.begin(), ships.end(), [](const Member* ship) {
        return isHeavyClass(ship->shipClass) || isCargoClass(ship->shipClass);
    }), ships.end());
    for (std::size_t i = 1; i < ships.size(); i += 2) {
        auto *lead = ships[i - 1], *wingman = ships[i];
        // The player flies as the leader of its pair.
        if (wingman->player) std::swap(lead, wingman);
        const auto& leader = *lead->handle.get();
        auto* pursuer = best(enemies, [&](const Ship& enemy) {
            return threatens(enemy, leader) ? -glm::distance(enemy.position(), leader.position())
                : -std::numeric_limits<float>::max();
        });
        wingman->order.ward = lead->handle;
        wingman->order.target = pursuer ? pursuer->handle<WorldObject>() : lead->target;
        // From the other side than the leader.
        wingman->order.flank = true;
        wingman->order.side = i % 4 == 1 ? 0.0f : glm::pi<float>();
    }
}

void FleetCommander::battleLine(const std::vector<Member*>& ships, const Enemies& enemies) {
    const auto anchor = *std::max_element(ships.begin(), ships.end(), [](const Member* a, const Member* b) {
        return std::pair(isHeavyClass(a->shipClass), a->startVoxels) < std::pair(isHeavyClass(b->shipClass), b->startVoxels);
    });
    const auto place = anchor->handle->position();
    auto* nearest = best(enemies, [&](const Ship& enemy) { return -glm::distance(enemy.position(), place); });
    const auto front = flat(nearest->position() - place), across = glm::vec3(-front.z, 0, front.x);
    const bool contact = glm::distance(nearest->position(), place) < ContactRange;
    if (contact && !m_contactTick) m_contactTick = m_world.simulationTickIndex();
    auto* opening = best(enemies, [&](Ship& enemy) {
        return isHeavyClass(enemy.shipClass()) && shieldsDown(enemy) ? 1.0f / (1 + glm::distance(enemy.position(), place))
            : -std::numeric_limits<float>::max();
    });
    const bool anyHeavyEnemy = std::any_of(enemies.begin(), enemies.end(),
        [](const Ship* enemy) { return isHeavyClass(enemy->shipClass()); });
    const bool released = opening || !anyHeavyEnemy ||
        (m_contactTick && m_world.simulationTickIndex() > m_contactTick + BomberPatience);
    float left = flight::radius(*anchor->handle.get()), right = left;
    int place_ = 0;
    for (auto* ship : ships) {
        if (ship == anchor) continue;
        ship->order.ward = anchor->handle;
        const float size = flight::radius(*ship->handle.get());
        if (isHeavyClass(ship->shipClass)) {
            float& side = place_++ % 2 ? left : right;
            side += size + 50;
            ship->order.station = across * (&side == &left ? -side : side);
            side += size;
            ship->order.formUp = !contact;
        } else if (ship->shipClass == ShipClass::Bomber) {
            ship->order.station = front * -(flight::radius(*anchor->handle.get()) + size + 80) +
                across * (place_++ % 2 ? -60.0f : 60.0f);
            ship->order.formUp = !released;
            if (opening) ship->order.target = opening->handle<WorldObject>();
        } else if (!isCargoClass(ship->shipClass)) {
            // The screen takes whoever comes closest to the line.
            ship->order.target = nearest->handle<WorldObject>();
            ship->order.station = front * (flight::radius(*anchor->handle.get()) + 120) + across * (place_++ % 2 ? -90.0f : 90.0f);
            ship->order.formUp = !contact;
        }
    }
}

void FleetCommander::focusFire(const std::vector<Member*>& ships, const Enemies& enemies) {
    guard(ships);
    std::vector<Member*> hunters;
    for (auto* ship : ships)
        if (!ship->player && !isCargoClass(ship->shipClass)) hunters.push_back(ship);
    Enemies left = enemies;
    for (std::size_t first = 0; first < hunters.size(); first += 3) {
        const auto place = hunters[first]->handle->position();
        // The weakest first: few hull left, no shield, close.
        auto* prey = best(left, [&](Ship& enemy) {
            const float toughness = static_cast<float>(enemy.voxelCount()) * (shieldsDown(enemy) ? 0.5f : 1.0f);
            const bool current = hunters[first]->target.get() == &enemy;
            return -toughness * (300 + glm::distance(enemy.position(), place)) * (current ? 0.6f : 1.0f);
        });
        if (left.size() > 1) left.erase(std::find(left.begin(), left.end(), prey));
        for (std::size_t i = first; i < std::min(first + 3, hunters.size()); ++i) {
            hunters[i]->order.target = prey->handle<WorldObject>();
            hunters[i]->order.flank = true;
            hunters[i]->order.side = static_cast<float>(i - first) * glm::two_pi<float>() / 3;
        }
    }
}

void FleetCommander::hitAndRun(const std::vector<Member*>& ships, const Enemies& enemies) {
    const auto tick = m_world.simulationTickIndex();
    float health = 0;
    glm::vec3 center(0), enemyCenter(0);
    for (const auto* ship : ships) {
        health += static_cast<float>(ship->handle->voxelCount());
        center += ship->handle->position() / static_cast<float>(ships.size());
    }
    for (const auto* enemy : enemies) enemyCenter += enemy->position() / static_cast<float>(enemies.size());
    if (!m_phaseUntil) {
        // The first attack counts from contact.
        auto* nearest = best(enemies, [&](const Ship& enemy) { return -glm::distance(enemy.position(), center); });
        if (glm::distance(nearest->position(), center) < ContactRange) {
            m_phaseUntil = tick + ticks(random(16, 24));
            m_phaseHealth = health;
        }
    } else if (tick >= m_phaseUntil || (!m_scattering && health < 0.85f * m_phaseHealth)) {
        m_scattering = !m_scattering;
        m_phaseUntil = tick + ticks(m_scattering ? random(4, 6) : random(16, 24));
        m_phaseHealth = health;
    }
    if (!m_scattering) {
        focusFire(ships, enemies);
        return;
    }
    const auto away = flat(center - enemyCenter);
    for (std::size_t i = 0; i < ships.size(); ++i) {
        // Apart at first, so the pursuers have to choose, but towards a common side.
        const float angle = ships.size() < 2 ? 0 : -0.7f + 1.4f * static_cast<float>(i) / static_cast<float>(ships.size() - 1);
        ships[i]->order.regroup = true;
        ships[i]->order.rally = enemyCenter + glm::angleAxis(angle, glm::vec3(0, 1, 0)) * away * RegroupRange;
    }
}

void FleetCommander::swarm(const std::vector<Member*>& ships, const Enemies& enemies) {
    glm::vec3 center(0);
    for (const auto* ship : ships) center += ship->handle->position() / static_cast<float>(ships.size());
    auto* prey = best(enemies, [&](const Ship& enemy) { return -glm::distance(enemy.position(), center); });
    for (std::size_t i = 0; i < ships.size(); ++i) {
        ships[i]->order.target = prey->handle<WorldObject>();
        ships[i]->order.flank = true;
        ships[i]->order.side = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(ships.size());
    }
}

void FleetCommander::convoy(const std::vector<Member*>& ships, const Enemies& enemies) {
    std::vector<Member*> cargo;
    for (auto* ship : ships)
        if (isCargoClass(ship->shipClass)) cargo.push_back(ship);
    std::size_t next = 0;
    for (auto* ship : ships) {
        if (isCargoClass(ship->shipClass)) continue;
        auto* ward = cargo[next++ % cargo.size()];
        const auto place = ward->handle->position();
        auto* attacker = best(enemies, [&](const Ship& enemy) { return -glm::distance(enemy.position(), place); });
        ship->order.ward = ward->handle;
        ship->order.target = attacker->handle<WorldObject>();
        ship->order.station = flat(attacker->position() - place) *
            (flight::radius(*ward->handle.get()) + flight::radius(*ship->handle.get()) + 90);
        ship->order.formUp = glm::distance(attacker->position(), place) > ContactRange;
    }
}
