#pragma once

#ifndef __EMSCRIPTEN__

#include <cstdint>
#include <memory>
#include <string>

#include "conquestconnection.h"
#include "conquestsession.h"

namespace conquest {

/**
 * The player's side of a conquest game running on a server: a replica session that shows the
 * latest server state. Commands issued on the session are sent to the server, and the replica
 * waits for the state that acknowledges them so it never flashes back to stale data.
 */
class ConquestClient {
public:
    // Connects to a server on this machine; null if it does not answer.
    static std::unique_ptr<ConquestClient> connectLocal(std::uint16_t port, std::string* error = nullptr);

    ConquestSession& session() { return *m_session; }
    // Reads server messages; call once per frame, then update() the session as usual.
    void update(float elapsedSeconds);
    bool connected() const { return m_connection.connected(); }
    // True once the first layout and state arrived and the session can be shown.
    // The port of the combat server to join; 0 while the server runs no fight.
    std::uint16_t combatPort() const { return m_combatPort; }
    bool ready() const { return m_haveLayout && m_haveState; }

private:
    explicit ConquestClient(std::unique_ptr<sf::TcpSocket> socket);
    void sendCommand(const Command& command);

    Connection m_connection;
    std::unique_ptr<ConquestSession> m_session;
    std::uint32_t m_sent = 0;
    float m_waited = 0;
    std::uint16_t m_combatPort = 0;
    bool m_haveLayout = false, m_haveState = false;
};

}

#endif
