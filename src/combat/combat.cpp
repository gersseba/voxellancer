#include "combat.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "ai/character.h"
#include "procedural/covergenerator.h"
#include "world/world.h"
#include "worldobject/ship.h"

using voxellancer::protocol::EntityId;

namespace {
    std::size_t aliveCount(World& world, const std::vector<EntityId>& ids) {
        return static_cast<std::size_t>(std::count_if(ids.begin(), ids.end(),
            [&world](EntityId id) { return world.worldObject(id) != nullptr; }));
    }
}

CombatRunner::CombatRunner(World& world, std::vector<EntityId> players, CombatSpec spec):
    m_world(world),
    m_players(std::move(players)),
    m_spec(std::move(spec))
{
    m_result.hostilesTotal = m_spec.hostiles.size();
    m_result.alliesTotal = m_result.alliesSurvived = m_spec.allies.size();
}

void CombatRunner::start() {
    if (m_started) throw std::logic_error("Combat already started.");
    m_started = true;
    m_startTick = m_world.simulationTickIndex();
    m_world.god().setSalvageTracking(true);
    m_world.god().drainSalvage();

    std::vector<Handle<WorldObject>> playerTargets;
    for (EntityId id : m_players)
        if (auto* ship = m_world.worldObject(id)) playerTargets.push_back(ship->handle<WorldObject>());

    // Allies are scheduled first so hostiles can target them as well.
    auto targets = playerTargets;
    for (auto& ally : m_spec.allies) {
        targets.push_back(ally.ship->handle<WorldObject>());
        m_world.god().scheduleSpawn(ally.ship.get());
    }
    std::vector<Ship*> hostileShips, allyShips;
    for (auto& ally : m_spec.allies) allyShips.push_back(ally.ship.release());
    std::vector<Handle<WorldObject>> hostileHandles;
    for (auto& hostile : m_spec.hostiles) {
        Ship* ship = hostile.ship.get();
        auto task = std::make_shared<FightTask>(
            ship->boardComputer(), targets, hostile.archetype, hostile.skill);
        task->setEngagementRange(m_spec.engagementRange);
        ship->character()->setTask(task);
        hostileHandles.push_back(ship->handle<WorldObject>());
        m_world.god().scheduleSpawn(ship);
        hostileShips.push_back(hostile.ship.release());
    }
    for (const auto& cover : procedural::generateCoverLayout(
            m_spec.coverLayout, m_spec.coverSeed, m_spec.coverArena))
        m_world.god().scheduleSpawn(procedural::buildCover(m_world, cover.piece, cover.position));
    m_world.god().spawn();

    for (Ship* ship : hostileShips) {
        const auto id = m_world.entityId(ship);
        if (!id) throw std::runtime_error("Could not spawn a combat hostile.");
        m_hostiles.push_back(*id);
    }
    for (std::size_t i = 0; i < allyShips.size(); ++i) {
        const auto id = m_world.entityId(allyShips[i]);
        if (!id) throw std::runtime_error("Could not spawn a combat ally.");
        m_allies.push_back(*id);
        auto task = std::make_shared<FightTask>(allyShips[i]->boardComputer(),
            hostileHandles, m_spec.allies[i].archetype, m_spec.allies[i].skill);
        task->setEngagementRange(m_spec.engagementRange);
        allyShips[i]->character()->setTask(task);
    }
    m_spec.hostiles.clear();
    m_spec.allies.clear();
    refreshPlayers();
    for (auto& player : m_result.players) player.originalVoxels = player.voxels;
}

std::vector<EntityId> CombatRunner::addReinforcements(std::vector<CombatShip> ships) {
    if (!m_started) throw std::logic_error("Combat has not started.");
    std::vector<Ship*> spawned;
    for (auto& entry : ships) {
        m_world.god().scheduleSpawn(entry.ship.get());
        spawned.push_back(entry.ship.release());
    }
    m_world.god().spawn();
    std::vector<Handle<WorldObject>> hostileHandles;
    for (EntityId id : m_hostiles)
        if (auto* hostile = m_world.worldObject(id)) hostileHandles.push_back(hostile->handle<WorldObject>());
    std::vector<EntityId> ids;
    for (std::size_t i = 0; i < spawned.size(); ++i) {
        const auto id = m_world.entityId(spawned[i]);
        if (!id) throw std::runtime_error("Could not spawn a combat reinforcement.");
        ids.push_back(*id);
        m_reinforcements.push_back(*id);
        m_archetypes.push_back(ships[i].archetype);
        m_skills.push_back(ships[i].skill);
        auto task = std::make_shared<FightTask>(spawned[i]->boardComputer(), hostileHandles, ships[i].archetype, ships[i].skill);
        task->setEngagementRange(m_spec.engagementRange);
        task->engage();
        spawned[i]->character()->setTask(task);
        for (EntityId hostile : m_hostiles) {
            auto* object = dynamic_cast<Ship*>(m_world.worldObject(hostile));
            if (!object || !object->character()) continue;
            if (auto fight = std::dynamic_pointer_cast<FightTask>(object->character()->task()))
                fight->addTarget(spawned[i]->handle<WorldObject>());
        }
    }
    return ids;
}

std::vector<EntityId> CombatRunner::addHostileReinforcements(std::vector<CombatShip> ships) {
    if (!m_started) throw std::logic_error("Combat has not started.");
    std::vector<Ship*> spawned;
    for (auto& entry : ships) {
        m_world.god().scheduleSpawn(entry.ship.get());
        spawned.push_back(entry.ship.release());
    }
    m_world.god().spawn();
    std::vector<Handle<WorldObject>> targets;
    for (EntityId id : m_players)
        if (auto* ship = m_world.worldObject(id)) targets.push_back(ship->handle<WorldObject>());
    std::vector<EntityId> friendly = m_allies;
    friendly.insert(friendly.end(), m_reinforcements.begin(), m_reinforcements.end());
    for (EntityId id : friendly)
        if (auto* ship = m_world.worldObject(id)) targets.push_back(ship->handle<WorldObject>());
    std::vector<EntityId> ids;
    for (std::size_t i = 0; i < spawned.size(); ++i) {
        const auto id = m_world.entityId(spawned[i]);
        if (!id) throw std::runtime_error("Could not spawn a hostile reinforcement.");
        ids.push_back(*id);
        auto task = std::make_shared<FightTask>(spawned[i]->boardComputer(), targets, ships[i].archetype, ships[i].skill);
        task->setEngagementRange(m_spec.engagementRange);
        task->engage();
        spawned[i]->character()->setTask(task);
        for (EntityId ally : friendly) {
            auto* object = dynamic_cast<Ship*>(m_world.worldObject(ally));
            if (!object || !object->character()) continue;
            if (auto fight = std::dynamic_pointer_cast<FightTask>(object->character()->task()))
                fight->addTarget(spawned[i]->handle<WorldObject>());
        }
        m_hostiles.push_back(*id);
        ++m_result.hostilesTotal;
    }
    return ids;
}

void CombatRunner::resumeAi(EntityId actor) {
    auto* ship = dynamic_cast<Ship*>(m_world.worldObject(actor));
    if (!ship || !ship->character()) return;
    AiArchetype archetype = AiArchetype::Fighter;
    ShootingSkill skill = ShootingSkill::defaults();
    const auto reinforcement = std::find(m_reinforcements.begin(), m_reinforcements.end(), actor);
    if (reinforcement != m_reinforcements.end()) {
        const auto index = static_cast<std::size_t>(reinforcement - m_reinforcements.begin());
        archetype = m_archetypes[index];
        skill = m_skills[index];
    } else if (ship->shipType() == ShipType::Cruiser) {
        archetype = AiArchetype::Cruiser;
    }
    std::vector<Handle<WorldObject>> hostileHandles;
    for (EntityId id : m_hostiles)
        if (auto* hostile = m_world.worldObject(id)) hostileHandles.push_back(hostile->handle<WorldObject>());
    auto task = std::make_shared<FightTask>(ship->boardComputer(), hostileHandles, archetype, skill);
    task->engage();
    ship->character()->setTask(task);
}

bool CombatRunner::isHostile(EntityId actor) const {
    return std::find(m_hostiles.begin(), m_hostiles.end(), actor) != m_hostiles.end();
}

void CombatRunner::refreshPlayers() {
    m_result.players.resize(m_players.size());
    for (std::size_t i = 0; i < m_players.size(); ++i) {
        auto& entry = m_result.players[i];
        const auto* ship = m_world.worldObject(m_players[i]);
        entry.actor = m_players[i];
        entry.alive = ship != nullptr;
        entry.voxels = ship ? ship->voxelMap().size() : 0;
    }
}

void CombatRunner::update() {
    if (!m_started || finished()) return;
    collectSalvage();
    alertSquad();
    const auto remaining = aliveCount(m_world, m_hostiles);
    m_result.hostilesDefeated = m_result.hostilesTotal - remaining;
    m_result.alliesSurvived = aliveCount(m_world, m_allies);
    m_result.elapsedTicks = m_world.simulationTickIndex() - m_startTick;
    refreshPlayers();

    const bool anyPlayer = std::any_of(m_result.players.begin(), m_result.players.end(),
        [](const CombatShipResult& player) { return player.alive; });
    if (!anyPlayer) m_result.outcome = CombatOutcome::Failure;
    else if (remaining == 0) m_result.outcome = CombatOutcome::Success;
    else if (m_spec.failIfAllyLost && m_result.alliesSurvived < m_result.alliesTotal)
        m_result.outcome = CombatOutcome::Failure;
    else if (m_spec.timeLimitTicks && m_result.elapsedTicks >= *m_spec.timeLimitTicks)
        m_result.outcome = CombatOutcome::Failure;
    if (finished()) collectSalvage();
}

void CombatRunner::collectSalvage() {
    for (auto& record : m_world.god().drainSalvage())
        if (isHostile(record.actor)) m_result.salvage.push_back(std::move(record));
}

void CombatRunner::alertSquad() {
    // Once any hostile engages, the whole squad and its allies join the fight.
    std::vector<std::shared_ptr<FightTask>> tasks;
    bool alerted = false;
    auto collect = [&](EntityId id) {
        auto* ship = dynamic_cast<Ship*>(m_world.worldObject(id));
        if (!ship || !ship->character()) return;
        auto task = std::dynamic_pointer_cast<FightTask>(ship->character()->task());
        if (!task) return;
        alerted = alerted || task->engaged();
        tasks.push_back(task);
    };
    for (EntityId id : m_hostiles) collect(id);
    for (EntityId id : m_allies) collect(id);
    for (EntityId id : m_reinforcements) collect(id);
    if (alerted) for (auto& task : tasks) task->engage();
}

void CombatRunner::clearWorld(World& world, const std::vector<EntityId>& keep) {
    world.god().spawn();
    for (WorldObject* object : world.worldObjects()) {
        const auto id = world.entityId(object);
        if (!id || std::find(keep.begin(), keep.end(), *id) == keep.end())
            world.god().scheduleRemoval(object);
    }
    world.god().remove();
}
