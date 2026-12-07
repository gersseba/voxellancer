#ifndef __EMSCRIPTEN__

#include "conquesthost.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace conquest {

namespace {
    constexpr float StepSeconds = 1.0f / 30.0f;
    constexpr float StateIntervalSeconds = 0.05f;
    constexpr float MaxCatchUpSeconds = 0.25f;
}

ConquestHost::ConquestHost(std::uint32_t seed, std::uint16_t port): m_session(seed) {
    m_session.setDebugCommands(std::getenv("VL_CONQUEST_DEBUG") != nullptr);
    if (m_listener.listen(port, sf::IpAddress::LocalHost) != sf::Socket::Status::Done)
        throw std::runtime_error("Could not listen on the requested conquest port.");
    m_listener.setBlocking(false);
    m_port = m_listener.getLocalPort();
}

void ConquestHost::accept() {
    for (;;) {
        auto socket = std::make_unique<sf::TcpSocket>();
        if (m_listener.accept(*socket) != sf::Socket::Status::Done) return;
        // One player per game for now; later ones are turned away.
        if (m_player && m_player->connected()) {
            socket->disconnect();
            continue;
        }
        m_player = std::make_unique<Connection>(std::move(socket));
        m_greeted = false;
        m_dirty = true;
        m_sentLayout = 0;
        m_ack = 0;
    }
}

void ConquestHost::receive() {
    if (!m_player) return;
    m_player->pump();
    for (const auto& message : m_player->take()) {
        try {
            wire::Reader in(message);
            const auto type = static_cast<Message>(in.get<std::uint8_t>());
            if (type == Message::Hello) {
                if (in.get<std::uint8_t>() != ProtocolVersion) m_player->close();
                else { m_greeted = true; m_hadPlayer = true; }
            } else if (type == Message::Command && m_greeted) {
                const auto seq = in.get<std::uint32_t>();
                Command command;
                command.kind = static_cast<CommandKind>(in.get<std::uint8_t>());
                command.a = in.get<std::int32_t>();
                command.b = in.get<std::int32_t>();
                command.c = in.get<std::int32_t>();
                command.x = in.get<float>();
                command.y = in.get<float>();
                m_session.execute(command);
                m_ack = seq;
                m_dirty = true;
            }
        } catch (const std::exception&) {
            m_player->close();   // a malformed message ends the connection
        }
    }
}

void ConquestHost::publish() {
    if (!playerConnected()) return;
    if (m_sentLayout != m_session.layoutRevision()) {
        wire::Writer out;
        out.put(static_cast<std::uint8_t>(Message::Layout));
        m_session.writeLayout(out);
        m_player->send(out.data());
        m_sentLayout = m_session.layoutRevision();
        m_dirty = true;
    }
    if (!m_dirty && m_sinceState < StateIntervalSeconds) return;
    wire::Writer out;
    out.put(static_cast<std::uint8_t>(Message::State));
    out.put(m_ack);
    m_session.writeState(out);
    m_player->send(out.data());
    m_dirty = false;
    m_sinceState = 0;
    if (m_announcedCombat != combatPort()) {
        m_announcedCombat = combatPort();
        wire::Writer combat;
        combat.put(static_cast<std::uint8_t>(Message::Combat));
        combat.put(m_announcedCombat);
        m_player->send(combat.data());
    }
}

void ConquestHost::updateCombat(float elapsedSeconds) {
    if (!m_arena && m_session.mode() == ConquestSession::Mode::Combat && m_session.briefing()) {
        try {
            m_arena = std::make_unique<ConquestArena>(
                ConquestCombatScenario::Plan{m_session.briefing()->hostiles, m_session.ships()});
        } catch (const std::exception&) {
            // Without an arena the fleet cannot fight; the encounter is left as it was.
            m_session.endCombat(true, m_session.briefing()->allies, m_session.briefing()->hostiles);
        }
        m_dirty = true;
    }
    if (!m_arena) return;
    if (const auto forced = m_session.takeForcedResult()) m_arena->forceResult(*forced);
    m_arena->update(elapsedSeconds);
    if (!m_arena->finished()) return;
    m_session.endCombat(m_arena->flagshipAlive(), m_arena->alliesSurvived(), m_arena->hostilesRemaining());
    m_arena.reset();
    m_dirty = true;
}

void ConquestHost::update(float elapsedSeconds) {
    accept();
    receive();
    m_sinceState += elapsedSeconds;
    if (playerConnected()) {
        // The world runs in fixed steps, and only while its player is here.
        m_pending = std::min(m_pending + elapsedSeconds, MaxCatchUpSeconds);
        for (; m_pending >= StepSeconds; m_pending -= StepSeconds) m_session.update(StepSeconds);
    } else {
        m_pending = 0;
    }
    updateCombat(elapsedSeconds);
    publish();
    if (m_player) m_player->pump();
}

}

#endif
