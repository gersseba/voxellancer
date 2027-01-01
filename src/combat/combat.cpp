#include "combat.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "ai/boardcomputer.h"
#include "ai/character.h"
#include "combat/fightseed.h"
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

CombatRunner::~CombatRunner() {
    *m_alive = false;
}

void CombatRunner::addListener(CombatListener* listener) {
    if (listener) m_listeners.push_back(listener);
}

void CombatRunner::removeListener(CombatListener* listener) {
    m_listeners.erase(std::remove(m_listeners.begin(), m_listeners.end(), listener), m_listeners.end());
}

void CombatRunner::notifyFinished() {
    const auto listeners = m_listeners;
    for (auto* listener : listeners) listener->onCombatFinished(m_result);
}

void CombatRunner::start() {
    if (m_started) throw std::logic_error("Combat already started.");
    m_started = true;
    m_startTick = m_world.simulationTickIndex();
    m_friendlyFleet = std::make_shared<FleetCommander>(m_world, m_spec.friendlyStyle, m_spec.seed);
    m_hostileFleet = std::make_shared<FleetCommander>(m_world, m_spec.hostileStyle, m_spec.seed + 1);
    for (EntityId id : m_players)
        if (auto* ship = dynamic_cast<Ship*>(m_world.worldObject(id))) m_friendlyFleet->addPlayer(*ship);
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
        assignAi(ship, targets, hostile, false);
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
    for (std::size_t i = 0; i < hostileShips.size(); ++i) {
        m_ai.emplace_back(m_hostiles[i], aiOf(m_spec.hostiles[i]));
        enlist(hostileShips[i]);
    }
    for (std::size_t i = 0; i < allyShips.size(); ++i) {
        const auto id = m_world.entityId(allyShips[i]);
        if (!id) throw std::runtime_error("Could not spawn a combat ally.");
        m_allies.push_back(*id);
        m_ai.emplace_back(*id, aiOf(m_spec.allies[i]));
        assignAi(allyShips[i], hostileHandles, m_spec.allies[i], false);
        enlist(allyShips[i]);
    }
    m_spec.hostiles.clear();
    m_spec.allies.clear();
    refreshPlayers();
    for (auto& player : m_result.players) player.originalVoxels = player.voxels;

    std::weak_ptr<bool> alive = m_alive;
    m_world.addUpdateObserver([this, alive]() {
        if (!alive.lock() || !*alive.lock()) return false;
        update();
        return !finished();
    });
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
        m_ai.emplace_back(*id, aiOf(ships[i]));
        assignAi(spawned[i], hostileHandles, ships[i], true);
        enlist(spawned[i]);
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
        m_hostiles.push_back(*id);
        m_ai.emplace_back(*id, aiOf(ships[i]));
        assignAi(spawned[i], targets, ships[i], true);
        enlist(spawned[i]);
        for (EntityId ally : friendly) {
            auto* object = dynamic_cast<Ship*>(m_world.worldObject(ally));
            if (!object || !object->character()) continue;
            if (auto fight = std::dynamic_pointer_cast<FightTask>(object->character()->task()))
                fight->addTarget(spawned[i]->handle<WorldObject>());
        }
        ++m_result.hostilesTotal;
    }
    return ids;
}

void CombatRunner::resumeAi(EntityId actor) {
    auto* ship = dynamic_cast<Ship*>(m_world.worldObject(actor));
    if (!ship || !ship->character()) return;
    ship->setPlayerControlled(false);
    // A ship the scene never configured (a player's flagship) flies as its hull suggests.
    CombatShip config;
    config.archetype = AiArchetype::Doctrine;
    const auto known = std::find_if(m_ai.begin(), m_ai.end(), [&](const auto& entry) { return entry.first == actor; });
    if (known != m_ai.end()) config = aiOf(known->second);
    std::vector<Handle<WorldObject>> hostileHandles;
    for (EntityId id : m_hostiles)
        if (auto* hostile = m_world.worldObject(id)) hostileHandles.push_back(hostile->handle<WorldObject>());
    assignAi(ship, hostileHandles, config, true);
    enlist(ship);
}

void CombatRunner::enlist(Ship* ship) {
    const auto id = m_world.entityId(ship);
    if (!id) throw std::logic_error("Only a spawned combat ship can be seeded.");
    // The place in the list of AI ships, which is the same whenever the same fight is set up. A ship that was
    // never configured (a player's flagship handed to the AI) uses the place after the last one.
    const auto known = std::find_if(m_ai.begin(), m_ai.end(), [&](const auto& entry) { return entry.first == *id; });
    const auto place = static_cast<std::uint32_t>(known - m_ai.begin());
    ship->boardComputer()->seedRandom(combat::streamSeed(m_spec.seed, combat::SeedStream::Flight, place));
    if (auto task = std::dynamic_pointer_cast<FightTask>(ship->character()->task())) {
        task->shooting().seed(static_cast<std::uint32_t>(
            combat::streamSeed(m_spec.seed, combat::SeedStream::Shooting, place)));
        auto& fleet = isHostile(*id) ? m_hostileFleet : m_friendlyFleet;
        fleet->add(*ship, task->pilot());
        task->setFleet(fleet);
    }
}

CombatShip CombatRunner::aiOf(const CombatShip& entry) {
    CombatShip config;
    config.archetype = entry.archetype;
    config.pilot = entry.pilot;
    config.skill = entry.skill;
    config.stations = entry.stations;
    config.engagementRange = entry.engagementRange;
    config.passive = entry.passive;
    return config;
}

std::shared_ptr<FightTask> CombatRunner::assignAi(Ship* ship, const std::vector<Handle<WorldObject>>& targets,
        const CombatShip& config, bool engageNow) {
    if (config.passive) {
        ship->character()->setTask(nullptr);
        return nullptr;
    }
    auto task = std::make_shared<FightTask>(ship->boardComputer(), targets, config.archetype, config.skill);
    task->setPilot(config.pilot);
    task->setStations(config.stations);
    ship->setPilotMarks(static_cast<std::uint8_t>(config.pilot) + 1);
    task->setEngagementRange(config.engagementRange.value_or(m_spec.engagementRange));
    if (engageNow) task->engage();
    ship->character()->setTask(task);
    return task;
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

void CombatRunner::measure() {
    collectSalvage();
    const auto remaining = aliveCount(m_world, m_hostiles);
    m_result.hostilesDefeated = m_result.hostilesTotal - remaining;
    m_result.alliesSurvived = aliveCount(m_world, m_allies);
    m_result.reinforcementsAlive = aliveCount(m_world, m_reinforcements);
    m_result.elapsedTicks = m_world.simulationTickIndex() - m_startTick;
    refreshPlayers();
}

void CombatRunner::update() {
    if (!m_started || finished()) return;
    alertSquad();
    measure();
    const auto listeners = m_listeners;
    for (auto* listener : listeners) listener->onCombatTick(*this);
    if (finished()) return;   // a listener ended the scene

    const auto playersAlive = static_cast<std::size_t>(std::count_if(m_result.players.begin(), m_result.players.end(),
        [](const CombatShipResult& player) { return player.alive; }));
    const bool friendlyLeft = playersAlive + m_result.alliesSurvived + m_result.reinforcementsAlive > 0;
    if (m_result.hostilesRemaining() == 0) m_result.outcome = CombatOutcome::Success;
    else if (!friendlyLeft) m_result.outcome = CombatOutcome::Failure;
    else if (m_spec.failIfAllyLost && m_result.alliesSurvived < m_result.alliesTotal)
        m_result.outcome = CombatOutcome::Failure;
    else if (m_spec.timeLimitTicks && m_result.elapsedTicks >= *m_spec.timeLimitTicks)
        m_result.outcome = CombatOutcome::Failure;
    if (finished()) {
        collectSalvage();
        notifyFinished();
    }
}

void CombatRunner::abort() {
    if (!m_started || finished()) return;
    measure();
    m_result.outcome = CombatOutcome::Aborted;
    notifyFinished();
}

void CombatRunner::collectSalvage() {
    for (auto& record : m_world.god().drainSalvage()) {
        ++m_result.defeats[static_cast<std::size_t>(record.defeat)];
        m_stationsAtLoss.emplace_back(record.actor, record.stations);
        if (isHostile(record.actor)) m_result.salvage.push_back(std::move(record));
    }
}

std::optional<std::uint32_t> CombatRunner::stationsAtLoss(EntityId actor) const {
    const auto found = std::find_if(m_stationsAtLoss.begin(), m_stationsAtLoss.end(),
        [&](const auto& entry) { return entry.first == actor; });
    return found == m_stationsAtLoss.end() ? std::nullopt : std::optional<std::uint32_t>(found->second);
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
