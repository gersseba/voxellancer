#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <optional>
#include <vector>

#include "ai/basictasks/fighttask.h"
#include "ai/fleetcommander.h"
#include "procedural/coverlayout.h"
#include "protocol/serverprotocol.h"
#include "world/god.h"

class Ship;
class World;

/**
 * A combat scene is a self-contained script: an CombatSpec describes the setup and
 * the exit conditions, an CombatRunner plays it, and an CombatResult reports what
 * happened. Nothing in here knows about credits, routes or loot; any system that wants to
 * wrap combat (the Conquest campaign, a test harness) builds a spec and reads the
 * result.
 */

// A ship that takes part in the scene. The caller builds, names, scales and positions it.
struct CombatShip {
    std::unique_ptr<Ship> ship;
    AiArchetype archetype = AiArchetype::Interceptor;
    PilotRank pilot = PilotRank::Regular;
    ShootingSkill skill = ShootingSkill::defaults();
    std::vector<StationAi> stations;   // see FightTask::setStations
    // Unset: the spec's engagement range.
    std::optional<float> engagementRange;
    // No AI at all: the ship holds still (a practice target). It still counts as a hostile or ally.
    bool passive = false;
};

struct CombatSpec {
    // Decides every random choice of the AI ships, see combat/fightseed.h.
    std::uint64_t seed = 0;
    // How the AI ships of each side fight together.
    FleetStyle friendlyStyle, hostileStyle;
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

// Success: every hostile is gone. Failure: nobody on the friendly side is left (players, allies and
// reinforcements); the scene goes on while any of them lives, even after every player ship is lost.
// Aborted: the scene was ended from outside with ships still fighting; the result is the state at that moment.
enum class CombatOutcome : std::uint8_t { Running, Success, Failure, Aborted };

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
    // Friendly AI ships that joined later and are still alive.
    std::size_t reinforcementsAlive = 0;
    std::uint64_t elapsedTicks = 0;
    std::vector<CombatShipResult> players;
    // Equipment carried by destroyed hostiles when they were removed.
    std::vector<RemovedShipEquipment> salvage;
    // How many ships of both sides were lost to each cause.
    std::array<unsigned, DefeatCauseCount> defeats{};

    std::size_t hostilesRemaining() const { return hostilesTotal - hostilesDefeated; }
};

class CombatRunner;

// What plugs into a running scene: a campaign, a test setup or a scripted scenario registers one and
// the runner calls it, so nobody has to poll the runner.
class CombatListener {
public:
    virtual ~CombatListener() = default;
    // Once per simulation tick while the scene runs, after the counts were refreshed.
    virtual void onCombatTick(CombatRunner&) {}
    // Once, when the scene ends (success, failure or abort); the result is final.
    virtual void onCombatFinished(const CombatResult&) {}
};

class CombatRunner {
public:
    CombatRunner(World& world, std::vector<voxellancer::protocol::EntityId> players,
        CombatSpec spec);

    ~CombatRunner();

    // Spawns hostiles, allies and cover. Players are expected to be in the world already. From here on the
    // runner follows the world's updates itself and calls its listeners.
    void start();
    // The listener must outlive the runner or be removed first. Listeners added after the scene ended are not called.
    void addListener(CombatListener* listener);
    void removeListener(CombatListener* listener);
    // Evaluates the exit conditions. start() already runs this after every world update, so calling it
    // by hand is only needed where the world is not updated (tests). The scene needs no player: AI-only
    // fights run the same way, and it goes on after the players are lost as long as anyone friendly lives.
    void update();
    // Ends a running scene now (the player left, say) and records the state it was in. Does nothing once
    // the scene has finished.
    void abort();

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
    // The crew stations a ship still had when it was removed (WorldObjectComponents::stationBits); unset if it was not.
    std::optional<std::uint32_t> stationsAtLoss(voxellancer::protocol::EntityId actor) const;
    procedural::CoverLayout coverLayout() const { return m_spec.coverLayout; }

    // Removes every world object except the listed keepers, e.g. the scene's leftovers.
    static void clearWorld(World& world, const std::vector<voxellancer::protocol::EntityId>& keep);

private:
    World& m_world;
    std::vector<voxellancer::protocol::EntityId> m_players;
    std::vector<voxellancer::protocol::EntityId> m_hostiles, m_allies, m_reinforcements;
    // How each AI ship was configured, so resumeAi hands a ship back to the same AI.
    std::vector<std::pair<voxellancer::protocol::EntityId, CombatShip>> m_ai;
    CombatSpec m_spec;
    std::shared_ptr<FleetCommander> m_friendlyFleet, m_hostileFleet;
    std::uint64_t m_startTick = 0;
    bool m_started = false;
    CombatResult m_result;
    std::vector<std::pair<voxellancer::protocol::EntityId, std::uint32_t>> m_stationsAtLoss;

    // Gives `ship` its FightTask; `config.ship` is not used. Returns null for a passive ship.
    std::shared_ptr<FightTask> assignAi(Ship* ship, const std::vector<Handle<WorldObject>>& targets,
        const CombatShip& config, bool engageNow);
    // Gives a ship that is in the world its own random streams and its place in the fleet; call it after assignAi.
    void enlist(Ship* ship);
    static CombatShip aiOf(const CombatShip& entry);
    void alertSquad();
    void collectSalvage();
    void refreshPlayers();
    void measure();
    void notifyFinished();
    std::vector<CombatListener*> m_listeners;
    // Lets the world observer know whether the runner still exists.
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};
