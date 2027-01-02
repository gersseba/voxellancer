#pragma once

#ifndef __EMSCRIPTEN__

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "combatinstance.h"
#include "conquestcombatscenario.h"
#include "protocol/serverprotocol.h"

class SimulationSession;
class TcpServer;
class World;

namespace conquest {

/**
 * One authoritative conquest fight: a combat world, its simulation and a combat server the
 * player flies in. It waits for the player to join before the simulation runs, and finishes
 * when the combat layer reports a result or the player drops out. The server process owns the
 * (single) world, so only one arena can exist at a time.
 */
class ConquestArena : public CombatInstance, private CombatListener {
public:
    // `remote` opens the fight to other machines (a multiplayer host).
    explicit ConquestArena(ConquestCombatScenario::Plan plan, float joinTimeoutSeconds = 30.0f, bool remote = false);
    ~ConquestArena() override;
    ConquestArena(const ConquestArena&) = delete;
    ConquestArena& operator=(const ConquestArena&) = delete;

    std::uint16_t port() const override;
    void update(float elapsedSeconds) override;
    // True a moment after the fight ended, so the player still sees the last shots land.
    bool finished() const override { return m_finished && m_linger <= 0; }
    // The player never joined; nothing was fought.
    bool neverJoined() const override { return m_finished && !m_joined; }
    // Ends the fight now with a fixed result (testing only).
    void forceResult(bool victory) override;
    // The player ended the fight: the state at that moment is reported and the enemy party counts as defeated.
    void abort() override;
    bool flagshipAlive() const override;
    bool playerFlying() const override;
    unsigned alliesSurvived() const override;
    FleetReport fleetReport() const override { return m_scenario->report(); }
    unsigned hostilesRemaining() const override;
    // Distance from the player's ship to the closest enemy, or -1 when there is none.
    float nearestHostileDistance() const;
    // Where the player's flagship is, for deciding who is close enough to join.
    std::optional<glm::vec3> flagshipPosition() const;

    // Fleets of the world that join a running fight: friendly ones fly beside the player under AI (the
    // returned index tells which of them survive), hostile ones arrive from beyond the arena.
    std::size_t addAllies(const Force& fleet) override { return m_scenario->addFleet(fleet.ships, fleet.ai); }
    std::vector<bool> alliesAlive(std::size_t index) const override { return m_scenario->groupAlive(index); }
    void addHostiles(const Force& ships) override { m_scenario->addHostiles(ships.ships, ships.ai); }

    // See CombatInstance for the guests.
    using Role = CombatInstance::Role;
    bool running() const override;
    bool wingmanFree() const override;
    // Returns the guest's number, or nothing when the role is not possible right now.
    std::optional<std::size_t> addGuest(Role role, const Force& fleet = Force()) override;
    std::size_t pendingGuests() const override;
    // The guest flew a ship and has left the fight or lost that ship; spectators never do.
    bool guestGone(std::size_t guest) const override;
    bool guestFlying(std::size_t guest) const;
    FleetReport guestReport(std::size_t guest) const override;

private:
    ConquestCombatScenario::Plan m_plan;
    World* m_world = nullptr;
    std::unique_ptr<SimulationSession> m_simulation;
    voxellancer::protocol::EntityId m_player;
    // The ship the player flies now: the flagship or the wingman they took over, and how long it is lost.
    voxellancer::protocol::EntityId m_flying;
    float m_shipless = 0;
    void takeOverWingman(float elapsedSeconds);
    std::optional<voxellancer::protocol::EntityId> freeWingman() const;
    void onCombatFinished(const CombatResult& result) override;
    std::unique_ptr<ConquestCombatScenario> m_scenario;
    std::unique_ptr<TcpServer> m_server;
    float m_waiting = 0, m_joinTimeout, m_linger = 0;
    struct Guest {
        Role role;
        voxellancer::protocol::EntityId actor;
        std::size_t fleet = 0;
        bool claimed = false, left = false;
        float waited = 0;
    };
    std::vector<Guest> m_guests;
    std::optional<bool> m_forced;
    bool m_aborted = false;
    bool m_joined = false, m_finished = false, m_dropped = false;
};

}

#endif
