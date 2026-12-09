#pragma once

#ifndef __EMSCRIPTEN__

#include <cstdint>
#include <memory>
#include <optional>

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
    explicit ConquestArena(ConquestCombatScenario::Plan plan, float joinTimeoutSeconds = 30.0f);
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

private:
    ConquestCombatScenario::Plan m_plan;
    World* m_world = nullptr;
    std::unique_ptr<SimulationSession> m_simulation;
    voxellancer::protocol::EntityId m_player;
    std::unique_ptr<ConquestCombatScenario> m_scenario;
    std::unique_ptr<TcpServer> m_server;
    float m_waiting = 0, m_joinTimeout, m_linger = 0;
    std::optional<bool> m_forced;
    bool m_joined = false, m_finished = false, m_dropped = false;
};

}

#endif
