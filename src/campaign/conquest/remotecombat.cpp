#ifndef __EMSCRIPTEN__

#include "remotecombat.h"

#include <algorithm>
#include <stdexcept>
#include <thread>

#include <SFML/Network/IpAddress.hpp>
#include <SFML/Network/TcpSocket.hpp>

#include "conquestarenaplan.h"
#include "conquestwire.h"

namespace conquest {

namespace instancewire {
    namespace {
        void putStacks(wire::Writer& out, const std::vector<std::vector<rockets::Stack>>& ships) {
            out.put(static_cast<std::uint16_t>(ships.size()));
            for (const auto& stacks : ships) {
                out.put(static_cast<std::uint16_t>(stacks.size()));
                for (const auto& stack : stacks) {
                    out.put(stack.type);
                    out.put(stack.count);
                }
            }
        }
        std::vector<std::vector<rockets::Stack>> getStacks(wire::Reader& in) {
            std::vector<std::vector<rockets::Stack>> ships(in.get<std::uint16_t>());
            for (auto& stacks : ships) {
                stacks.resize(in.get<std::uint16_t>());
                for (auto& stack : stacks) {
                    stack.type = in.get<std::uint8_t>();
                    stack.count = in.get<std::uint16_t>();
                }
            }
            return ships;
        }
        void putFlags(wire::Writer& out, const std::vector<bool>& flags) {
            out.put(static_cast<std::uint16_t>(flags.size()));
            for (const bool flag : flags) out.put(flag);
        }
        std::vector<bool> getFlags(wire::Reader& in) {
            std::vector<bool> flags(in.get<std::uint16_t>());
            for (std::size_t i = 0; i < flags.size(); ++i) flags[i] = in.getBool();
            return flags;
        }
    }

    std::vector<std::uint8_t> encode(const Status& status) {
        wire::Writer out;
        out.put(static_cast<std::uint8_t>(FromInstance::Status));
        out.put(status.finished);
        out.put(status.neverJoined);
        out.put(status.running);
        out.put(status.wingmanFree);
        out.put(status.flagshipAlive);
        out.put(status.alliesSurvived);
        out.put(status.hostilesRemaining);
        out.put(status.pendingGuests);
        putStacks(out, status.rocketsLeft);
        out.put(static_cast<std::uint16_t>(status.allies.size()));
        for (const auto& entry : status.allies) {
            out.put(entry.first);
            putFlags(out, entry.second);
        }
        out.put(static_cast<std::uint16_t>(status.guests.size()));
        for (const auto& entry : status.guests) {
            out.put(entry.first);
            out.put(entry.second.accepted);
            out.put(entry.second.gone);
            putFlags(out, entry.second.alive);
            putStacks(out, entry.second.rockets);
        }
        return out.data();
    }

    Status decodeStatus(wire::Reader& in) {
        Status status;
        status.finished = in.getBool();
        status.neverJoined = in.getBool();
        status.running = in.getBool();
        status.wingmanFree = in.getBool();
        status.flagshipAlive = in.getBool();
        status.alliesSurvived = in.get<unsigned>();
        status.hostilesRemaining = in.get<unsigned>();
        status.pendingGuests = in.get<unsigned>();
        status.rocketsLeft = getStacks(in);
        for (auto n = in.get<std::uint16_t>(); n > 0; --n) {
            const auto ticket = in.get<std::uint32_t>();
            status.allies[ticket] = getFlags(in);
        }
        for (auto n = in.get<std::uint16_t>(); n > 0; --n) {
            const auto ticket = in.get<std::uint32_t>();
            GuestStatus guest;
            guest.accepted = in.getBool();
            guest.gone = in.getBool();
            guest.alive = getFlags(in);
            guest.rockets = getStacks(in);
            status.guests[ticket] = std::move(guest);
        }
        return status;
    }
}

namespace {
    using Clock = std::chrono::steady_clock;
    constexpr auto StartTimeout = std::chrono::seconds(60);
    constexpr float ReportIntervalSeconds = 0.1f;

    std::vector<std::uint8_t> message(instancewire::ToInstance kind) {
        wire::Writer out;
        out.put(static_cast<std::uint8_t>(kind));
        return out.data();
    }

    void putShipMessage(wire::Writer& out, const std::vector<OwnedShip>& ships) { putOwnedShips(out, ships); }

    std::vector<OwnedShip> worldShips(wire::Reader& in) {
        std::vector<OwnedShip> ships;
        getOwnedShips(in, ships);
        return ships;
    }
}

RemoteCombatInstance::RemoteCombatInstance(const std::string& executable, ConquestCombatScenario::Plan plan,
        float joinTimeoutSeconds, bool remote) {
    sf::TcpListener listener;
    if (listener.listen(sf::Socket::AnyPort, sf::IpAddress::LocalHost) != sf::Socket::Status::Done)
        throw std::runtime_error("Could not open the combat control port.");
    listener.setBlocking(false);
    const std::string control = std::to_string(listener.getLocalPort());
    if (!m_process.start(executable, {"--combat-instance", control}))
        throw std::runtime_error("Could not start the combat process: " + m_process.lastError());

    try {
        const auto deadline = Clock::now() + StartTimeout;
        std::unique_ptr<sf::TcpSocket> socket(new sf::TcpSocket());
        while (listener.accept(*socket) != sf::Socket::Status::Done) {
            if (!m_process.running()) throw std::runtime_error("The combat process ended early.");
            if (Clock::now() > deadline) throw std::runtime_error("The combat process did not connect.");
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        m_link = std::make_unique<Connection>(std::move(socket));

        wire::Writer start;
        start.put(static_cast<std::uint8_t>(instancewire::ToInstance::Start));
        start.put(instancewire::ProtocolVersion);
        start.putBytes(encodePlan(plan));
        start.put(joinTimeoutSeconds);
        start.put(remote);
        m_link->send(start.data());

        for (;;) {
            if (!m_link->pump()) throw std::runtime_error("The combat process dropped the link.");
            for (const auto& bytes : m_link->take()) {
                wire::Reader in(bytes);
                const auto kind = static_cast<instancewire::FromInstance>(in.get<std::uint8_t>());
                if (kind == instancewire::FromInstance::Failed) throw std::runtime_error("The combat process could not start: " + in.getString());
                if (kind == instancewire::FromInstance::Ready) { m_port = in.get<std::uint16_t>(); return; }
            }
            if (Clock::now() > deadline) throw std::runtime_error("The combat process did not become ready.");
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    } catch (...) {
        stopProcess();
        throw;
    }
}

RemoteCombatInstance::~RemoteCombatInstance() {
    stopProcess();
}

void RemoteCombatInstance::stopProcess() {
    if (m_link) m_link->close();
    m_process.stop();
}

void RemoteCombatInstance::pump() {
    if (m_lost || !m_link) return;
    const bool linked = m_link->pump();
    try {
        for (const auto& bytes : m_link->take()) {
            wire::Reader in(bytes);
            if (static_cast<instancewire::FromInstance>(in.get<std::uint8_t>()) == instancewire::FromInstance::Status)
                m_status = instancewire::decodeStatus(in);
        }
    } catch (const std::exception&) {
        m_lost = true;
    }
    // A link that ends after the final report is the normal end.
    if (!linked && !m_status.finished) m_lost = true;
}

void RemoteCombatInstance::update(float) {
    pump();
}

void RemoteCombatInstance::forceResult(bool victory) {
    wire::Writer out;
    out.put(static_cast<std::uint8_t>(instancewire::ToInstance::Force));
    out.put(victory);
    if (m_link) m_link->send(out.data());
    m_link->pump();
}

void RemoteCombatInstance::abort() {
    if (m_link) m_link->send(message(instancewire::ToInstance::Abort));
    m_link->pump();
}

std::size_t RemoteCombatInstance::addAllies(const std::vector<OwnedShip>& fleet) {
    const auto ticket = m_nextAlly++;
    wire::Writer out;
    out.put(static_cast<std::uint8_t>(instancewire::ToInstance::AddAllies));
    out.put(ticket);
    putShipMessage(out, fleet);
    if (m_link) m_link->send(out.data());
    return ticket;
}

std::vector<bool> RemoteCombatInstance::alliesAlive(std::size_t fleet) const {
    const auto found = m_status.allies.find(static_cast<std::uint32_t>(fleet));
    return found == m_status.allies.end() ? std::vector<bool>() : found->second;
}

void RemoteCombatInstance::addHostiles(const std::vector<OwnedShip>& ships) {
    wire::Writer out;
    out.put(static_cast<std::uint8_t>(instancewire::ToInstance::AddHostiles));
    putShipMessage(out, ships);
    if (m_link) m_link->send(out.data());
}

std::optional<std::size_t> RemoteCombatInstance::addGuest(Role role, const std::vector<OwnedShip>& fleet) {
    if (!running() || (role == Role::Wingman && !wingmanFree()) || (role == Role::Fleet && fleet.empty())) return std::nullopt;
    const auto ticket = m_nextGuest++;
    wire::Writer out;
    out.put(static_cast<std::uint8_t>(instancewire::ToInstance::AddGuest));
    out.put(ticket);
    out.put(static_cast<std::uint8_t>(role));
    putShipMessage(out, fleet);
    m_link->send(out.data());
    m_guestsAsked.push_back(ticket);
    return ticket;
}

std::size_t RemoteCombatInstance::pendingGuests() const {
    // Guests that were sent but are not in a report yet count as waiting.
    std::size_t unreported = 0;
    for (const auto ticket : m_guestsAsked)
        if (!m_status.guests.count(ticket)) ++unreported;
    return m_status.pendingGuests + unreported;
}

bool RemoteCombatInstance::guestGone(std::size_t guest) const {
    if (guest >= m_nextGuest || m_lost) return true;
    const auto found = m_status.guests.find(static_cast<std::uint32_t>(guest));
    return found != m_status.guests.end() && found->second.gone;
}

std::vector<bool> RemoteCombatInstance::guestShipsAlive(std::size_t guest) const {
    const auto found = m_status.guests.find(static_cast<std::uint32_t>(guest));
    return found == m_status.guests.end() ? std::vector<bool>() : found->second.alive;
}

std::vector<std::vector<rockets::Stack>> RemoteCombatInstance::guestRocketsLeft(std::size_t guest) const {
    const auto found = m_status.guests.find(static_cast<std::uint32_t>(guest));
    return found == m_status.guests.end() ? std::vector<std::vector<rockets::Stack>>() : found->second.rockets;
}

int runCombatInstance(std::uint16_t hostPort) {
    auto socket = std::make_unique<sf::TcpSocket>();
    if (socket->connect(sf::IpAddress::LocalHost, hostPort, sf::seconds(5)) != sf::Socket::Status::Done) return 2;
    Connection link(std::move(socket));

    const auto deadline = Clock::now() + StartTimeout;
    std::unique_ptr<ConquestArena> arena;
    while (!arena) {
        if (!link.pump() || Clock::now() > deadline) return 2;
        for (const auto& bytes : link.take()) {
            wire::Reader in(bytes);
            if (static_cast<instancewire::ToInstance>(in.get<std::uint8_t>()) != instancewire::ToInstance::Start) continue;
            wire::Writer reply;
            try {
                const auto version = in.get<std::uint16_t>();
                if (version != instancewire::ProtocolVersion)
                    throw std::runtime_error("The combat process speaks protocol " + std::to_string(instancewire::ProtocolVersion) +
                        " but the campaign sent " + std::to_string(version) + ".");
                const auto plan = decodePlan(in.getBytes());
                const auto timeout = in.get<float>();
                const bool remote = in.getBool();
                arena = std::make_unique<ConquestArena>(plan, timeout, remote);
                reply.put(static_cast<std::uint8_t>(instancewire::FromInstance::Ready));
                reply.put(arena->port());
            } catch (const std::exception& error) {
                reply.put(static_cast<std::uint8_t>(instancewire::FromInstance::Failed));
                reply.put(std::string(error.what()));
            }
            link.send(reply.data());
        }
        link.pump();
        if (!arena) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    std::map<std::uint32_t, std::size_t> allies;
    std::map<std::uint32_t, std::optional<std::size_t>> guests;
    auto last = Clock::now();
    float sinceReport = ReportIntervalSeconds;
    bool reportedFinal = false;
    auto finishedAt = Clock::now();

    const auto report = [&] {
        instancewire::Status status;
        status.finished = arena->finished();
        status.neverJoined = arena->neverJoined();
        status.running = arena->running();
        status.wingmanFree = arena->wingmanFree();
        status.flagshipAlive = arena->flagshipAlive();
        status.alliesSurvived = arena->alliesSurvived();
        status.hostilesRemaining = arena->hostilesRemaining();
        status.pendingGuests = static_cast<unsigned>(arena->pendingGuests());
        status.rocketsLeft = arena->rocketsLeft();
        for (const auto& entry : allies) status.allies[entry.first] = arena->alliesAlive(entry.second);
        for (const auto& entry : guests) {
            instancewire::GuestStatus guest;
            guest.accepted = entry.second.has_value();
            guest.gone = !guest.accepted || arena->guestGone(*entry.second);
            if (guest.accepted) {
                guest.alive = arena->guestShipsAlive(*entry.second);
                guest.rockets = arena->guestRocketsLeft(*entry.second);
            }
            status.guests[entry.first] = std::move(guest);
        }
        link.send(instancewire::encode(status));
        return status.finished;
    };

    while (link.pump()) {
        for (const auto& bytes : link.take()) {
            wire::Reader in(bytes);
            try {
                switch (static_cast<instancewire::ToInstance>(in.get<std::uint8_t>())) {
                case instancewire::ToInstance::AddAllies: {
                    const auto ticket = in.get<std::uint32_t>();
                    const auto ships = worldShips(in);
                    if (!ships.empty() && arena->running()) allies[ticket] = arena->addAllies(ships);
                    break;
                }
                case instancewire::ToInstance::AddHostiles: arena->addHostiles(worldShips(in)); break;
                case instancewire::ToInstance::AddGuest: {
                    const auto ticket = in.get<std::uint32_t>();
                    const auto role = static_cast<CombatInstance::Role>(in.get<std::uint8_t>());
                    std::vector<OwnedShip> fleet;
                    getOwnedShips(in, fleet);
                    guests[ticket] = arena->addGuest(role, fleet);
                    break;
                }
                case instancewire::ToInstance::Force: arena->forceResult(in.getBool()); break;
                case instancewire::ToInstance::Abort: arena->abort(); break;
                case instancewire::ToInstance::Start: break;
                }
            } catch (const std::exception&) {
                // A malformed message from the host is dropped; the fight goes on.
            }
        }
        const auto now = Clock::now();
        const float elapsed = std::min(0.25f, std::chrono::duration<float>(now - last).count());
        last = now;
        arena->update(elapsed);
        sinceReport += elapsed;
        if (arena->finished() || sinceReport >= ReportIntervalSeconds) {
            sinceReport = 0;
            const bool finished = report();
            if (finished && !reportedFinal) { reportedFinal = true; finishedAt = now; }
        }
        // After the final report the host ends the process; do not wait for it forever.
        if (reportedFinal && now - finishedAt > std::chrono::seconds(30)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return 0;
}

}

#endif
