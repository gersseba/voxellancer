#pragma once

#ifndef __EMSCRIPTEN__

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include <SFML/Network/TcpListener.hpp>

#include "conquestarena.h"
#include "conquestconnection.h"
#include "conquestsession.h"

namespace conquest {

// Message types on the wire. Client to server: Hello, Command. Server to client: Layout, State,
// Combat (the port of the combat server to join, 0 when there is no fight).
enum class Message : std::uint8_t { Hello = 0, Command = 1, Layout = 2, State = 3, Combat = 4 };
constexpr std::uint8_t ProtocolVersion = 10;

/**
 * The server side of a conquest game: owns the authoritative session, runs it in real time and
 * serves one player. The map only runs while that player is connected. Everything the player
 * does arrives as a Command and is validated by the session; the player only ever sees the
 * state the server sends. When the fleet engages, the host also runs the fight in a
 * ConquestArena and reports its result to the session itself.
 */
class ConquestHost {
public:
    // With a save path the campaign is picked up from that file (if it holds one) and written
    // back while the player is here and when the host ends; without one it is never saved.
    ConquestHost(std::uint32_t seed, std::uint16_t port, std::string savePath = "");
    ~ConquestHost();

    std::uint16_t port() const { return m_port; }
    bool playerConnected() const { return m_player && m_player->connected() && m_greeted; }
    // True once a player has been connected and left again.
    bool playerLeft() const { return m_hadPlayer && !playerConnected(); }
    ConquestSession& session() { return m_session; }
    bool combatRunning() const { return m_arena != nullptr; }
    std::uint16_t combatPort() const { return m_arena ? m_arena->port() : 0; }

    // Accepts, reads commands, advances the game by the elapsed time and sends updates.
    void update(float elapsedSeconds);

private:
    void accept();
    void receive();
    void publish();
    void updateCombat(float elapsedSeconds);
    void loadGame();
    void saveGame();

    ConquestSession m_session;
    sf::TcpListener m_listener;
    std::uint16_t m_port = 0;
    std::unique_ptr<Connection> m_player;
    std::unique_ptr<ConquestArena> m_arena;
    std::uint16_t m_announcedCombat = 0;
    bool m_greeted = false, m_hadPlayer = false, m_dirty = false;
    std::uint32_t m_ack = 0;
    unsigned m_sentLayout = 0;
    float m_sinceState = 0, m_pending = 0, m_sinceSave = 0;
    std::string m_savePath;
};

}

#endif
