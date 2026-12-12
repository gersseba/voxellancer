#pragma once

#ifndef __EMSCRIPTEN__

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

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
class ConquestArena {
public:
    // `remote` opens the fight to other machines (a multiplayer host).
    explicit ConquestArena(ConquestCombatScenario::Plan plan, float joinTimeoutSeconds = 30.0f, bool remote = false);
    ~ConquestArena();
    ConquestArena(const ConquestArena&) = delete;
    ConquestArena& operator=(const ConquestArena&) = delete;

    std::uint16_t port() const;
    void update(float elapsedSeconds);
    // True a moment after the fight ended, so the player still sees the last shots land.
    bool finished() const { return m_finished && m_linger <= 0; }
    // The player never joined; nothing was fought.
    bool neverJoined() const { return m_finished && !m_joined; }
    // Ends the fight now with a fixed result (testing only).
    void forceResult(bool victory);
    bool flagshipAlive() const;
    unsigned alliesSurvived() const;
    std::vector<std::vector<rockets::Stack>> rocketsLeft() const { return m_scenario->rocketsLeft(); }
    unsigned hostilesRemaining() const;
    // Distance from the player's ship to the closest enemy, or -1 when there is none.
    float nearestHostileDistance() const;
    // Where the player's flagship is, for deciding who is close enough to join.
    std::optional<glm::vec3> flagshipPosition() const;

    // Fleets of the world that join a running fight: friendly ones fly beside the player under AI (the
    // returned index tells which of them survive), hostile ones arrive from beyond the arena.
    std::size_t addAllies(const std::vector<conquest::OwnedShip>& fleet) { return m_scenario->addFleet(fleet); }
    std::vector<bool> alliesAlive(std::size_t index) const { return m_scenario->fleetAlive(index); }
    void addHostiles(const std::vector<conquest::OwnedShip>& ships) { m_scenario->addHostiles(ships); }

    // Other players can join a running fight. A guest is announced here first and then connects to the
    // arena's port; guests are served in the order they were added.
    enum class Role { Wingman, Spectator, Fleet };
    bool running() const;
    bool wingmanFree() const;
    // Returns the guest's number, or nothing when the role is not possible right now.
    std::optional<std::size_t> addGuest(Role role, const std::vector<conquest::OwnedShip>& fleet = {});
    std::size_t pendingGuests() const;
    // The guest flew a ship and has left the fight or lost that ship; spectators never do.
    bool guestGone(std::size_t guest) const;
    bool guestFlying(std::size_t guest) const;
    // What became of a guest fleet: the ships still alive and their rockets, in fleet order.
    std::vector<bool> guestShipsAlive(std::size_t guest) const;
    std::vector<std::vector<rockets::Stack>> guestRocketsLeft(std::size_t guest) const;

private:
    ConquestCombatScenario::Plan m_plan;
    World* m_world = nullptr;
    std::unique_ptr<SimulationSession> m_simulation;
    voxellancer::protocol::EntityId m_player;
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
    bool m_joined = false, m_finished = false, m_dropped = false;
};

}

#endif
