#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "conquestsession.h"
#ifndef __EMSCRIPTEN__
#include "conquestconnection.h"
#include "conquestreplica.h"
#endif

namespace conquest {

/**
 * The player's side of a conquest game running on a server: a replica session that shows the
 * latest server state. Commands issued on the session are sent to the server, and the replica
 * waits for the state that acknowledges them so it never flashes back to stale data.
 * In the browser there is no server to connect to: the same interface exists, connecting yields
 * nothing, so callers need no platform checks.
 */
class ConquestClient {
public:
    // Connects to a server on this machine; null if it does not answer.
    // `identity` tells the server which player this is, so a returning player gets their fleet back;
    // 0 picks a random one for this connection.
    static std::unique_ptr<ConquestClient> connectLocal(std::uint16_t port, std::string* error = nullptr, std::uint64_t identity = 0);
    // Connects to a server at an address (a host name or IP address).
    static std::unique_ptr<ConquestClient> connect(const std::string& address, std::uint16_t port, std::string* error = nullptr, std::uint64_t identity = 0);
    // The identity of this installation, kept in a file next to the game so a saved campaign
    // recognises its players again.
    static std::uint64_t persistentIdentity();

    ConquestSession& session();
    // Reads server messages; call once per frame, then update() the session as usual.
    void update(float elapsedSeconds);
    bool connected() const;
    // True once the first layout and state arrived and the session can be shown.
    // The port of the combat server to join; 0 while the server runs no fight.
    std::uint16_t combatPort() const { return m_combatPort; }
    bool ready() const { return m_started && m_haveLayout && m_haveState; }
    // Lobby: the host has not started the game yet.
    bool inLobby() const { return m_haveLobby && !m_started; }
    bool started() const { return m_started; }
    // True for the player who runs the server.
    bool isHost() const { return m_isHost; }
    unsigned players() const { return m_players; }
    unsigned readyPlayers() const { return m_readyPlayers; }
    // Another player's briefing or fight keeps the world from running.
    bool halted() const { return m_worldState == 1; }
    bool allDocked() const { return m_worldState == 2; }
    bool isReady() const { return m_isReady; }
    // How this player may join another player's running fight: bit 0 take a wingman, 1 watch, 2 join
    // with their own fleet. Zero when there is no fight to join.
    std::uint8_t joinOffers() const { return m_joinOffers & 7; }
    bool spectating() const { return (m_joinOffers & 0x80) != 0; }
    void joinFight(ConquestSession::Assist kind);
    // The lobby starts the game once everybody is ready.
    void setReady(bool ready);
    // Where the server runs; empty for a server on this machine.
    const std::string& address() const { return m_address; }

private:
#ifndef __EMSCRIPTEN__
    ConquestClient(std::unique_ptr<sf::TcpSocket> socket, std::string address, std::uint64_t identity);
    void sendCommand(const Command& command);

    Connection m_connection;
    std::unique_ptr<ConquestReplica> m_session;
#else
    ConquestClient() = default;
#endif
    std::uint32_t m_sent = 0;
    float m_waited = 0;
    std::uint16_t m_combatPort = 0;
    std::string m_address;
    unsigned m_players = 0, m_readyPlayers = 0;
    bool m_isReady = false;
    std::uint8_t m_worldState = 0, m_joinOffers = 0;
    bool m_haveLayout = false, m_haveState = false, m_haveLobby = false, m_started = false, m_isHost = false;
};

}
