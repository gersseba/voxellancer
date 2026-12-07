#ifndef __EMSCRIPTEN__

#include "conquestclient.h"

#include "conquesthost.h"

namespace conquest {

namespace {
    // Waiting longer than this for an acknowledgement means it was lost; show the state anyway.
    constexpr float MaxAckWaitSeconds = 1.0f;
}

std::unique_ptr<ConquestClient> ConquestClient::connectLocal(std::uint16_t port, std::string* error) {
    auto socket = std::make_unique<sf::TcpSocket>();
    if (socket->connect(sf::IpAddress::LocalHost, port, sf::seconds(2)) != sf::Socket::Status::Done) {
        if (error) *error = "Could not connect to the conquest server.";
        return nullptr;
    }
    return std::unique_ptr<ConquestClient>(new ConquestClient(std::move(socket)));
}

ConquestClient::ConquestClient(std::unique_ptr<sf::TcpSocket> socket): m_connection(std::move(socket)) {
    m_session = std::make_unique<ConquestSession>([this](const Command& command) { sendCommand(command); });
    wire::Writer hello;
    hello.put(static_cast<std::uint8_t>(Message::Hello));
    hello.put(ProtocolVersion);
    m_connection.send(hello.data());
    m_connection.pump();
}

void ConquestClient::sendCommand(const Command& command) {
    wire::Writer out;
    out.put(static_cast<std::uint8_t>(Message::Command));
    out.put(++m_sent);
    out.put(static_cast<std::uint8_t>(command.kind));
    out.put(command.a);
    out.put(command.b);
    out.put(command.c);
    out.put(command.x);
    out.put(command.y);
    m_connection.send(out.data());
    m_waited = 0;
    m_connection.pump();
}

void ConquestClient::update(float elapsedSeconds) {
    m_connection.pump();
    m_waited += elapsedSeconds;
    for (const auto& message : m_connection.take()) {
        try {
            wire::Reader in(message);
            const auto type = static_cast<Message>(in.get<std::uint8_t>());
            if (type == Message::Layout) {
                m_session->readLayout(in);
                m_haveLayout = true;
            } else if (type == Message::Combat) {
                m_combatPort = in.get<std::uint16_t>();
            } else if (type == Message::State && m_haveLayout) {
                const auto ack = in.get<std::uint32_t>();
                // A state from before the server saw our latest command would undo it.
                if (ack < m_sent && m_waited < MaxAckWaitSeconds) continue;
                m_session->readState(in);
                m_haveState = true;
            }
        } catch (const std::exception&) {
            m_connection.close();
        }
    }
}

}

#endif
