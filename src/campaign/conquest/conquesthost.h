#pragma once

#ifndef __EMSCRIPTEN__

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <SFML/Network/TcpListener.hpp>

#include "combatinstance.h"
#include "conquestconnection.h"
#include "conquestsession.h"

namespace conquest {

// Message types on the wire. Client to server: Hello (version and player identity), Command, Ready
// (the player is ready, or not any more). Server to client: Layout, State, Combat (the port of the
// combat server this player flies in, 0 when there is none, and whether the world is halted by
// somebody else's fight) and Lobby (who is connected, who is ready, whether the game has started).
enum class Message : std::uint8_t { Hello = 0, Command = 1, Layout = 2, State = 3, Combat = 4, Lobby = 5, Ready = 6 };
constexpr std::uint8_t ProtocolVersion = 24;
constexpr std::uint16_t DefaultMultiplayerPort = 27802;
constexpr std::size_t MaxPlayers = 8;

/**
 * The server side of a conquest game: owns the authoritative campaign and runs it in real time.
 * A single-player game serves one player and starts at once. A multiplayer game opens a lobby on
 * all interfaces; the game starts when every connected player is ready (the first player on this
 * machine is the host, and the game ends with the host). It continues the campaign in the save
 * file. Every player has a session of their own on the one shared world: a fleet, wallet and jobs,
 * kept under the identity the client greets with, so a returning player finds their fleet again
 * and a new one starts with a fresh fleet. The world runs while some player is on the map and no
 * player is in a briefing or fight; a fight is flown in a ConquestArena by the player it concerns
 * (one at a time). Everything players do arrives as a Command and is validated by their session.
 * The campaign is saved whenever a player docks at a base.
 */
class ConquestHost {
public:
    // With a save path the campaign is picked up from that file (if it holds one) and written
    // back while the player is here and when the host ends; without one it is never saved.
    ConquestHost(std::uint32_t seed, std::uint16_t port, std::string savePath = "", bool multiplayer = false);
    ~ConquestHost();

    std::uint16_t port() const { return m_port; }
    // Fights are run by a process of their own (this executable with --combat-instance) instead of in
    // this one. If such a process cannot be started the fight runs here.
    void setCombatProcess(std::string executable) { m_combatProcess = std::move(executable); }
    // The host (the only player of a single-player game) is connected.
    bool playerConnected() const;
    // True once the host has been connected and left again.
    bool playerLeft() const { return m_hadPlayer && !playerConnected(); }
    bool started() const { return m_started; }
    // Players that have greeted the server, host included.
    std::size_t playerCount() const;
    // The host's session, which owns the world.
    ConquestSession& session() { return m_session; }
    // The session of a connected player by identity; null if there is none.
    ConquestSession* sessionOf(std::uint64_t identity);
    bool allReady() const;
    bool combatRunning() const { return m_arena != nullptr; }
    std::uint16_t combatPort() const { return m_arena ? m_arena->port() : 0; }

    // Accepts, reads commands, advances the game by the elapsed time and sends updates.
    void update(float elapsedSeconds);

private:
    struct Peer {
        std::unique_ptr<Connection> link;
        bool greeted = false, host = false, dirty = true, ready = false;
        std::uint8_t sentHalted = 0;   // 0 running, 1 waiting for another pilot's fight, 2 everybody is docked
        std::uint64_t id = 0;
        std::uint32_t ack = 0;
        unsigned sentLayout = 0;
        std::uint16_t sentCombat = 0;
        std::unique_ptr<ConquestSession> guest;   // the host plays m_session
        std::uint8_t sentOffers = 0;
        ConquestSession::Assist wanted = ConquestSession::Assist::None;   // asked for, not yet granted
        std::optional<std::size_t> arenaGuest;                           // number in the running fight
    };

    void accept();
    void startGame();
    void attach(Peer& peer);
    void detach(Peer& peer);
    ConquestSession* sessionOf(Peer& peer);
    std::vector<ConquestSession*> sessions();
    void step(float seconds);
    ConquestSession* fighter();
    Peer* peerOf(const ConquestSession* session);
    void receive(Peer& peer);
    void publish();
    void publishLobby();
    void updateCombat(float elapsedSeconds);
    void feedArena();
    // Which ways (bit 0 wingman, 1 spectate, 2 own fleet) a player may join the running fight.
    std::uint8_t joinOffers(Peer& peer);
    void serviceGuests();
    void finishGuest(Peer& peer, bool won);
    void loadGame();
    void saveGame();
    Peer* host();
    const Peer* host() const;

    ConquestSession m_session;
    sf::TcpListener m_listener;
    std::uint16_t m_port = 0;
    std::vector<Peer> m_peers;
    std::unique_ptr<CombatInstance> m_arena;
    std::string m_combatProcess;
    ConquestSession* m_fighting = nullptr;
    bool m_allDocked = false;
    // The world waits while every pilot is docked or in a fight.
    bool m_paused = false;
    // Friendly fleets that joined the running fight: their world fleet, arena index and ships.
    struct Ally {
        FleetId fleet;
        std::size_t index;
        FleetShips ships;
    };
    std::vector<Ally> m_allies;
    std::uint32_t m_arrived = 0;   // hostile ships that joined a running fight so far, which picks their crews
    std::map<std::uint64_t, std::vector<std::uint8_t>> m_stored;   // players that are away
    std::uint64_t m_primaryId = 0;
    conquest::PlayerKey m_nextKey = 2;
    bool m_debug = false;
    bool m_multiplayer, m_started, m_hadPlayer = false, m_lobbyDirty = true, m_wasDocked = false;
    float m_sinceState = 0, m_pending = 0, m_sinceSave = 0;
    std::string m_savePath;
};

}

#endif
