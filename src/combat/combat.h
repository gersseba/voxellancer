#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "ai/basictasks/fighttask.h"
#include "procedural/coverlayout.h"
#include "protocol/serverprotocol.h"
#include "world/god.h"

class Ship;
class World;

/**
 * A combat scene is a self-contained script: an CombatSpec describes the setup and
 * the exit conditions, an CombatRunner plays it, and an CombatResult reports what
 * happened. Nothing in here knows about credits, routes or loot; any system that wants to
 * wrap combat (a meta game, a test harness) builds a spec and reads the
 * result.
 */

// A ship that takes part in the scene. The caller builds, names, scales and positions it.
struct CombatShip {
    std::unique_ptr<Ship> ship;
    AiArchetype archetype = AiArchetype::Interceptor;
    ShootingSkill skill = ShootingSkill::defaults();
};

struct CombatSpec {
    // Success when every hostile is destroyed; with no hostiles the scene succeeds at once.
    std::vector<CombatShip> hostiles;
    // Friendly AI ships fighting alongside the players.
    std::vector<CombatShip> allies;
    // Hostiles and allies hold position until a target is this close or they are hit; 0 engages at once.
    float engagementRange = 0;
    // Exit conditions that fail the scene.
    bool failIfAllyLost = false;
    std::optional<std::uint64_t> timeLimitTicks;
    // Procedural cover placed in the arena.
    procedural::CoverLayout coverLayout = procedural::CoverLayout::Empty;
    std::uint64_t coverSeed = 0;
    procedural::CoverArena coverArena;
};

enum class CombatOutcome : std::uint8_t { Running, Success, Failure };

struct CombatShipResult {
    voxellancer::protocol::EntityId actor;
    bool alive = false;
    std::size_t voxels = 0;          // voxels still attached
    std::size_t originalVoxels = 0;  // voxels when the scene started
};

struct CombatResult {
    CombatOutcome outcome = CombatOutcome::Running;
    std::size_t hostilesTotal = 0, hostilesDefeated = 0;
    std::size_t alliesTotal = 0, alliesSurvived = 0;
    std::uint64_t elapsedTicks = 0;
    std::vector<CombatShipResult> players;
    // Equipment carried by destroyed hostiles when they were removed.
    std::vector<RemovedShipEquipment> salvage;

    std::size_t hostilesRemaining() const { return hostilesTotal - hostilesDefeated; }
};

class CombatRunner {
public:
    CombatRunner(World& world, std::vector<voxellancer::protocol::EntityId> players,
        CombatSpec spec);

    // Spawns hostiles, allies and cover. Players are expected to be in the world already.
    void start();
    // Evaluates the exit conditions; call once per simulation tick.
    void update();

    bool started() const { return m_started; }
    bool finished() const { return m_result.outcome != CombatOutcome::Running; }
    bool isHostile(voxellancer::protocol::EntityId actor) const;
    // Friendly AI ships that arrive after the scene started (a second fleet joining the fight). They fight
    // on the players' side, the hostiles target them, and they are not part of the result's ally counts.
    // The returned ids are in input order.
    std::vector<voxellancer::protocol::EntityId> addReinforcements(std::vector<CombatShip> ships);
    // Hostile ships that arrive after the scene started (another enemy fleet joining). They count as hostiles
    // of the result, target the players and every friendly ship, and the friendly AI targets them.
    std::vector<voxellancer::protocol::EntityId> addHostileReinforcements(std::vector<CombatShip> ships);
    // Gives an ally (or reinforcement) back to the AI after a player stopped flying it.
    void resumeAi(voxellancer::protocol::EntityId actor);
    const CombatResult& result() const { return m_result; }
    procedural::CoverLayout coverLayout() const { return m_spec.coverLayout; }

    // Removes every world object except the listed keepers, e.g. the scene's leftovers.
    static void clearWorld(World& world, const std::vector<voxellancer::protocol::EntityId>& keep);

private:
    World& m_world;
    std::vector<voxellancer::protocol::EntityId> m_players;
    std::vector<voxellancer::protocol::EntityId> m_hostiles, m_allies, m_reinforcements;
    std::vector<AiArchetype> m_archetypes;   // of the reinforcements
    std::vector<ShootingSkill> m_skills;
    CombatSpec m_spec;
    std::uint64_t m_startTick = 0;
    bool m_started = false;
    CombatResult m_result;

    void alertSquad();
    void collectSalvage();
    void refreshPlayers();
};
