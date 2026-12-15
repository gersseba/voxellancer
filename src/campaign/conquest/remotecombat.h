#pragma once

#ifndef __EMSCRIPTEN__

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <SFML/Network/TcpListener.hpp>

#include "combatinstance.h"
#include "conquestarena.h"
#include "conquestconnection.h"
#include "conquestwire.h"
#include "platform/childprocess.h"

namespace conquest {

// Messages between the campaign host and a combat process over one loopback link. The host sends what the
// campaign decides (the plan, joining fleets, guests, the end request) at any time while the fight runs;
// the process reports its state a few times a second.
namespace instancewire {
    // Bumped whenever a message below changes; Start carries it so a host and a combat executable
    // from different builds refuse each other instead of misreading the stream.
    constexpr std::uint16_t ProtocolVersion = 1;

    enum class ToInstance : std::uint8_t { Start, AddAllies, AddHostiles, AddGuest, Force, Abort };
    enum class FromInstance : std::uint8_t { Ready, Failed, Status };

    struct GuestStatus {
        bool accepted = false, gone = true;
        std::vector<bool> alive;
        std::vector<std::vector<rockets::Stack>> rockets;
    };
    // Everything the host reads about the fight between two reports.
    struct Status {
        bool finished = false, neverJoined = false, running = false, wingmanFree = false, flagshipAlive = true;
        unsigned alliesSurvived = 0, hostilesRemaining = 0, pendingGuests = 0;
        std::vector<std::vector<rockets::Stack>> rocketsLeft;
        std::map<std::uint32_t, std::vector<bool>> allies;   // by the number the host got from addAllies
        std::map<std::uint32_t, GuestStatus> guests;         // by the number the host got from addGuest
    };

    std::vector<std::uint8_t> encode(const Status& status);
    Status decodeStatus(wire::Reader& in);
}

/**
 * The campaign's end of a fight that runs in a process of its own (voxellancer-server --combat-instance).
 * The host listens on a loopback port, starts the process with that port, and the process connects back
 * and receives the plan. From then on the fight is isolated: it has its own world, its own players'
 * connection port and its own lifetime, and the campaign keeps running and feeding it.
 */
class RemoteCombatInstance : public CombatInstance {
public:
    // Starts the process and waits for it to be ready. Throws std::runtime_error if that does not work
    // (also on platforms that cannot start a process).
    RemoteCombatInstance(const std::string& executable, ConquestCombatScenario::Plan plan, float joinTimeoutSeconds, bool remote);
    ~RemoteCombatInstance() override;
    RemoteCombatInstance(const RemoteCombatInstance&) = delete;
    RemoteCombatInstance& operator=(const RemoteCombatInstance&) = delete;

    std::uint16_t port() const override { return m_port; }
    void update(float elapsedSeconds) override;
    bool finished() const override { return m_lost || m_status.finished; }
    bool neverJoined() const override { return !m_lost && m_status.neverJoined; }
    bool running() const override { return !m_lost && m_status.running; }
    void forceResult(bool victory) override;
    void abort() override;
    bool flagshipAlive() const override { return !m_lost && m_status.flagshipAlive; }
    unsigned alliesSurvived() const override { return m_status.alliesSurvived; }
    unsigned hostilesRemaining() const override { return m_lost ? 0 : m_status.hostilesRemaining; }
    std::vector<std::vector<rockets::Stack>> rocketsLeft() const override { return m_status.rocketsLeft; }
    std::size_t addAllies(const std::vector<OwnedShip>& fleet) override;
    std::vector<bool> alliesAlive(std::size_t fleet) const override;
    void addHostiles(const std::vector<OwnedShip>& ships) override;
    bool wingmanFree() const override { return !m_lost && m_status.wingmanFree; }
    std::optional<std::size_t> addGuest(Role role, const std::vector<OwnedShip>& fleet = {}) override;
    std::size_t pendingGuests() const override;
    bool guestGone(std::size_t guest) const override;
    std::vector<bool> guestShipsAlive(std::size_t guest) const override;
    std::vector<std::vector<rockets::Stack>> guestRocketsLeft(std::size_t guest) const override;

    // The process stopped answering or ended without reporting a result: the fight counts as lost.
    bool lost() const { return m_lost; }

private:
    void pump();
    void stopProcess();

    std::unique_ptr<Connection> m_link;
    platform::ChildProcess m_process;
    std::uint16_t m_port = 0;
    instancewire::Status m_status;
    std::uint32_t m_nextAlly = 0, m_nextGuest = 0;
    std::vector<std::uint32_t> m_guestsAsked;
    bool m_lost = false;
};

/**
 * The combat process's end: runs one ConquestArena in real time, applies what the host sends and reports.
 * Returns when the fight is over and reported, or the host is gone.
 */
int runCombatInstance(std::uint16_t hostPort);

}

#endif
