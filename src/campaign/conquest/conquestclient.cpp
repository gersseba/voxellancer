#ifndef __EMSCRIPTEN__

#include "conquestclient.h"

#include <fstream>
#include <random>

#include <SFML/Network/Dns.hpp>

#include "conquesthost.h"

namespace conquest {

namespace {
    std::uint64_t randomIdentity() {
        std::random_device device;
        return ((static_cast<std::uint64_t>(device()) << 32) | device()) | 1;
    }

    // Waiting longer than this for an acknowledgement means it was lost; show the state anyway.
    constexpr float MaxAckWaitSeconds = 1.0f;
}

std::unique_ptr<ConquestClient> ConquestClient::connectLocal(std::uint16_t port, std::string* error, std::uint64_t identity) {
    auto socket = std::make_unique<sf::TcpSocket>();
    if (socket->connect(sf::IpAddress::LocalHost, port, sf::seconds(2)) != sf::Socket::Status::Done) {
        if (error) *error = "Could not connect to the conquest server.";
        return nullptr;
    }
    return std::unique_ptr<ConquestClient>(new ConquestClient(std::move(socket), "", identity ? identity : randomIdentity()));
}

std::unique_ptr<ConquestClient> ConquestClient::connect(const std::string& address, std::uint16_t port, std::string* error, std::uint64_t identity) {
    const auto resolved = sf::Dns::resolve(address);
    auto socket = std::make_unique<sf::TcpSocket>();
    if (!resolved || resolved->empty() ||
        socket->connect(resolved->front(), port, sf::seconds(3)) != sf::Socket::Status::Done) {
        if (error) *error = "Could not connect to " + address + ".";
        return nullptr;
    }
    return std::unique_ptr<ConquestClient>(new ConquestClient(std::move(socket), address, identity ? identity : randomIdentity()));
}

void ConquestClient::joinFight(ConquestSession::Assist kind) {
    sendCommand({CommandKind::JoinFight, static_cast<std::int32_t>(kind)});
}

void ConquestClient::setReady(bool ready) {
    wire::Writer out;
    out.put(static_cast<std::uint8_t>(Message::Ready));
    out.put(static_cast<std::uint8_t>(ready ? 1 : 0));
    m_connection.send(out.data());
    m_connection.pump();
}

std::uint64_t ConquestClient::persistentIdentity() {
    const char* path = "conquest.player";
    std::uint64_t id = 0;
    if (std::ifstream file(path); file) file >> id;
    if (!id) {
        id = randomIdentity();
        std::ofstream(path) << id;
    }
    return id;
}

ConquestClient::ConquestClient(std::unique_ptr<sf::TcpSocket> socket, std::string address, std::uint64_t identity):
    m_connection(std::move(socket)), m_address(std::move(address)) {
    m_session = std::make_unique<ConquestSession>([this](const Command& command) { sendCommand(command); });
    wire::Writer hello;
    hello.put(static_cast<std::uint8_t>(Message::Hello));
    hello.put(ProtocolVersion);
    hello.put(identity);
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
            } else if (type == Message::Lobby) {
                m_started = in.get<std::uint8_t>() != 0;
                m_isHost = in.get<std::uint8_t>() != 0;
                m_players = in.get<std::uint8_t>();
                m_readyPlayers = in.get<std::uint8_t>();
                m_isReady = in.get<std::uint8_t>() != 0;
                m_haveLobby = true;
            } else if (type == Message::Combat) {
                m_combatPort = in.get<std::uint16_t>();
                m_worldState = in.get<std::uint8_t>();
                m_joinOffers = in.get<std::uint8_t>();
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
