#include "tcpserver.h"

#include "benchmark/benchmarkprofiler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

#include "ai/character.h"
#include "equipment/engine.h"
#include "equipment/engineslot.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapon.h"
#include "simulation/simulationsession.h"
#ifndef __EMSCRIPTEN__
#include "protocol/localstream_sfml.h"
#endif
#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/voxel.h"
#include "world/world.h"
#include "world/worldlogic.h"
#include "missions/missionsystem.h"
#include "campaign/campaign.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobject.h"

namespace {
    using voxellancer::protocol::EntityId;

    constexpr std::size_t FrameHeaderSize = 4;
    std::uint64_t entityIdKey(EntityId id) {
        return (static_cast<std::uint64_t>(id.generation) << 32) | id.index;
    }

    void writeFrameLength(std::uint8_t* data, std::uint32_t length) {
        data[0] = static_cast<std::uint8_t>(length);
        data[1] = static_cast<std::uint8_t>(length >> 8);
        data[2] = static_cast<std::uint8_t>(length >> 16);
        data[3] = static_cast<std::uint8_t>(length >> 24);
    }

    std::uint32_t readFrameLength(const std::uint8_t* data) {
        return static_cast<std::uint32_t>(data[0]) |
            (static_cast<std::uint32_t>(data[1]) << 8) |
            (static_cast<std::uint32_t>(data[2]) << 16) |
            (static_cast<std::uint32_t>(data[3]) << 24);
    }

    std::uint16_t equipmentGroup(const EquipmentSlot& slot) {
        const int group = slot.group();
        if (group < 0 ||
            group > std::numeric_limits<std::uint16_t>::max()) {
            throw std::runtime_error("World object has an unsupported equipment slot group.");
        }
        return static_cast<std::uint16_t>(group);
    }

    std::vector<voxellancer::protocol::EntityEquipmentState>
    collectEquipmentState(WorldObjectComponents& components) {
        std::vector<voxellancer::protocol::EntityEquipmentState> equipment;
        equipment.reserve(
            components.engineSlots().size() +
            components.hardpoints().size() +
            components.shieldSlots().size() +
            components.shieldGenerators().size() + components.energyGenerators().size());
        for (const auto& slot : components.engineSlots()) {
            if (!slot || slot->voxel() == nullptr) {
                throw std::runtime_error("World object has an invalid engine slot.");
            }
            const auto& engine = slot->engine();
            equipment.push_back({
                voxellancer::protocol::EquipmentSlotKind::Engine,
                equipmentGroup(*slot),
                slot->voxel()->cell(),
                engine ? engine->equipmentKey() : std::string()
            });
        }
        for (const auto& slot : components.hardpoints()) {
            if (!slot || !slot->voxel()) {
                throw std::runtime_error("World object has an invalid hardpoint.");
            }
            const auto& weapon = slot->weapon();
            equipment.push_back({
                voxellancer::protocol::EquipmentSlotKind::Weapon,
                equipmentGroup(*slot),
                slot->voxel()->cell(),
                weapon ? weapon->equipmentKey() : std::string()
            });
        }
        for (const auto& slot : components.shieldSlots()) {
            if (!slot) {
                throw std::runtime_error("World object has an invalid shield slot.");
            }
            const auto& shield = slot->shield();
            equipment.push_back({
                voxellancer::protocol::EquipmentSlotKind::Shield,
                equipmentGroup(*slot),
                glm::ivec3(0),
                shield ? shield->equipmentKey() : std::string()
            });
        }
        for (const auto* generator : components.shieldGenerators()) {
            if (!generator) throw std::runtime_error("World object has an invalid shield generator.");
            equipment.push_back({
                voxellancer::protocol::EquipmentSlotKind::ShieldGenerator,
                0,
                generator->cell(),
                {}
            });
        }
        for (const auto* generator : components.energyGenerators()) {
            if (!generator) throw std::runtime_error("World object has an invalid energy generator.");
            equipment.push_back({voxellancer::protocol::EquipmentSlotKind::EnergyGenerator,
                0, generator->cell(), {}});
        }
        std::sort(
            equipment.begin(),
            equipment.end(),
            [](const auto& left, const auto& right) {
                return std::tie(
                    left.kind,
                    left.group,
                    left.cell.x,
                    left.cell.y,
                    left.cell.z
                ) < std::tie(
                    right.kind,
                    right.group,
                    right.cell.x,
                    right.cell.y,
                    right.cell.z
                );
            });
        return equipment;
    }
}

TcpServer::TcpServer(
    World& world,
    SimulationSession& session,
    std::uint16_t port,
    float interestRadius,
    std::optional<voxellancer::protocol::EntityId> preferredActor,
    std::size_t targetPlayers,
    std::unique_ptr<LocalStream> localStream,
    bool anyInterface
) :
    m_world(world),
    m_session(session),
    m_localStream(std::move(localStream)),
    m_inProcess(m_localStream != nullptr),
    m_port(port),
    m_interestRadiusSquared(interestRadius * interestRadius),
    m_preferredActor(preferredActor),
    m_targetPlayers(targetPlayers),
    m_worldStarted(targetPlayers == 0)
{
    if (targetPlayers > MaxClients) {
        throw std::invalid_argument("Target player count exceeds the server client limit.");
    }
    if (!std::isfinite(interestRadius) || interestRadius <= 0.0f ||
        !std::isfinite(m_interestRadiusSquared)) {
        throw std::invalid_argument("Interest radius must be a positive finite value.");
    }
    if (m_inProcess) {
        if (port != 0 || targetPlayers > 1 || !m_localStream->connected()) {
            throw std::invalid_argument("Invalid in-process server configuration.");
        }
    } else {
#ifndef __EMSCRIPTEN__
        const sf::Socket::Status listenStatus =
            m_listener.listen(port, anyInterface ? sf::IpAddress::Any : sf::IpAddress::LocalHost);
        if (listenStatus != sf::Socket::Status::Done) {
            throw std::runtime_error("Could not listen on the requested local TCP port.");
        }
        m_listener.setBlocking(false);
        m_port = m_listener.getLocalPort();
#else
        throw std::invalid_argument("TCP listeners are unavailable in the browser.");
#endif
    }
    m_world.worldLogic().setVoxelReplicationEnabled(true);
    m_world.worldLogic().setShieldHitEventReplicationEnabled(true);
    m_world.worldLogic().setWeaponEventReplicationEnabled(true);
    m_world.missionSystem().setStateEventReplicationEnabled(true);
}

TcpServer::~TcpServer() {
    m_world.worldLogic().setVoxelReplicationEnabled(false);
    m_world.worldLogic().setShieldHitEventReplicationEnabled(false);
    m_world.worldLogic().setWeaponEventReplicationEnabled(false);
    m_world.missionSystem().setStateEventReplicationEnabled(false);
    for (Connection& connection : m_connections) {
        connection.disconnect();
    }
}

void TcpServer::Connection::disconnect() {
    if (localStream) {
        localStream->disconnect();
    }
#ifndef __EMSCRIPTEN__
    else if (socket) {
        socket->disconnect();
    }
#endif
}

LocalStream::Status TcpServer::Connection::receive(
    void* data, std::size_t size, std::size_t& received)
{
    if (localStream) return localStream->receive(data, size, received);
#ifndef __EMSCRIPTEN__
    return socket ? localStreamStatus(socket->receive(data, size, received))
                  : LocalStream::Status::Error;
#else
    return LocalStream::Status::Error;
#endif
}

LocalStream::Status TcpServer::Connection::send(
    const void* data, std::size_t size, std::size_t& sent)
{
    if (localStream) return localStream->send(data, size, sent);
#ifndef __EMSCRIPTEN__
    return socket ? localStreamStatus(socket->send(data, size, sent))
                  : LocalStream::Status::Error;
#else
    return LocalStream::Status::Error;
#endif
}

std::uint16_t TcpServer::port() const {
    return m_port;
}

std::size_t TcpServer::clientCount() const {
    return m_connections.size();
}

bool TcpServer::worldStarted() const {
    return m_worldStarted;
}

void TcpServer::startWorldForPlayers(
    const std::vector<voxellancer::protocol::EntityId>& actors
) {
    if (m_targetPlayers == 0 || m_worldStarted ||
        m_connections.size() != m_targetPlayers ||
        actors.size() != m_targetPlayers) {
        throw std::logic_error(
            "The lobby cannot start until every target player has an actor.");
    }
    std::unordered_set<std::uint64_t> assignedActors;
    for (std::size_t index = 0; index < actors.size(); ++index) {
        const auto actor = actors[index];
        WorldObject* object = m_world.worldObject(actor);
        if (!actor.valid() || object == nullptr ||
            object->objectType() != WorldObjectType::Ship ||
            m_controlledActors.find(entityIdKey(actor)) != m_controlledActors.end() ||
            !assignedActors.insert(entityIdKey(actor)).second) {
            throw std::logic_error("A lobby player actor is invalid or already assigned.");
        }
        static_cast<Ship*>(object)->character()->setTask(nullptr);
        m_connections[index].actor = actor;
        m_controlledActors.insert(entityIdKey(actor));
    }

    std::vector<voxellancer::protocol::EntitySnapshot> worldState;
    {
        BenchmarkCpuScope scope(BenchmarkMetric::ServerSnapshotBuild);
        if (!m_session.createSnapshotState(worldState)) {
            throw std::runtime_error(
                "Could not create the initial authoritative snapshot.");
        }
    }

    m_worldStarted = true;
    for (Connection& connection : m_connections) {
        voxellancer::protocol::EntityIdPacket actorPacket{};
        if (!voxellancer::protocol::encodeEntityId(
                connection.actor, actorPacket) ||
            !queuePacket(connection, actorPacket.data(), actorPacket.size()) ||
            !sendSnapshot(connection, ++m_snapshotSequence, worldState)) {
            throw std::runtime_error("Could not initialize a multiplayer player connection.");
        }
    }
    broadcastLobbyStatus();
}

std::vector<TcpServer::ClientStatistics> TcpServer::clientStatistics() const {
    std::vector<ClientStatistics> statistics;
    statistics.reserve(m_connections.size());
    for (const Connection& connection : m_connections) {
        statistics.push_back(ClientStatistics{
            connection.actor,
            connection.bytesSent,
            connection.snapshotBaseline.size()
        });
    }
    return statistics;
}

void TcpServer::poll() {
    BenchmarkCpuScope pollScope(BenchmarkMetric::ServerPoll);
    if (!acceptConnections()) {
        throw std::runtime_error("TCP listener failed while accepting a client.");
    }
    if (m_campaign) {
        m_campaign->update();
    }

    for (std::size_t index = 0; index < m_connections.size();) {
        Connection& connection = m_connections[index];
        const char* failure = nullptr;
        if (connection.actor.valid() &&
            !(m_campaign && m_campaign->contains(connection.actor)) &&
            !m_world.worldObject(connection.actor)) {
            failure = "assigned actor no longer exists";
        } else if (connection.actor.valid() && !receiveInput(connection)) {
            failure = "input receive failed";
        } else if (!sendPending(connection)) {
            failure = "pending socket send failed";
        }
        if (failure != nullptr) {
            removeConnection(index, failure);
            continue;
        }
        ++index;
    }

    broadcastLobbyStatus();
    if (m_campaign) {
        m_session.setPlayerInputEnabled(m_campaign->combatActive());
        sendCampaignStatus();
    }
    sendAcknowledgements();
    sendVoxelDamageEvents(m_session.drainVoxelDamageEvents());
    sendShieldHitEvents(m_world.worldLogic().drainShieldHitEvents());
    sendMissionStateEvents(m_world.missionSystem().drainStateEvents());
    sendVoxelRemovalEvents(m_session.drainVoxelRemovalEvents());
    sendWeaponFiredEvents(m_world.worldLogic().drainWeaponFiredEvents());
    sendProjectileImpactEvents(m_world.worldLogic().drainProjectileImpactEvents());
    if (m_session.tickIndex() >= m_nextSnapshotTick) {
        broadcastSnapshot();
        const std::uint64_t completedTicks =
            m_session.tickIndex() / SnapshotIntervalTicks;
        m_nextSnapshotTick = (completedTicks + 1) * SnapshotIntervalTicks;
    }

    for (std::size_t index = 0; index < m_connections.size();) {
        if (!sendPending(m_connections[index])) {
            removeConnection(index, "pending socket send failed after update");
        } else {
            ++index;
        }
    }
}

bool TcpServer::acceptConnections() {
    const std::size_t connectionLimit = m_targetPlayers == 0
        ? MaxClients
        : (m_worldStarted ? std::max(m_targetPlayers, m_lateJoinLimit) : m_targetPlayers);
    while (m_connections.size() < connectionLimit) {
        Connection connection;
        std::unique_ptr<LocalStream> localStream;
        if (m_inProcess) {
            if (!m_localStream) return true;
            localStream = std::move(m_localStream);
            if (!localStream->connected()) return true;
        } else {
#ifndef __EMSCRIPTEN__
            connection.socket = std::make_unique<sf::TcpSocket>();
            const sf::Socket::Status status = m_listener.accept(*connection.socket);
            if (status == sf::Socket::Status::NotReady) {
                return true;
            }
            if (status != sf::Socket::Status::Done) {
                return false;
            }
#else
            return false;
#endif
        }
        connection.localStream = std::move(localStream);

        std::optional<voxellancer::protocol::EntityId> actor;
        if (m_worldStarted && m_campaign && m_lateJoinLimit) {
            if (const auto join = m_campaign->nextJoin()) {
                actor = join->actor;
                connection.spectator = join->spectator;
            }
        } else if (m_worldStarted) {
            actor = availableActor();
        }
        if (m_worldStarted && !actor) {
            connection.disconnect();
            continue;
        }

#ifndef __EMSCRIPTEN__
        if (connection.socket) connection.socket->setBlocking(false);
#endif

        if (actor) {
            Ship* ship = static_cast<Ship*>(m_world.worldObject(*actor));
            if (!connection.spectator) {
                ship->character()->setTask(nullptr);
                m_controlledActors.insert(entityIdKey(*actor));
            }
            connection.actor = *actor;
            voxellancer::protocol::EntityIdPacket actorPacket{};
            if (!voxellancer::protocol::encodeEntityId(*actor, actorPacket) ||
                !queuePacket(connection, actorPacket.data(), actorPacket.size()) ||
                !sendSnapshot(connection, ++m_snapshotSequence)) {
                connection.disconnect();
                if (!connection.spectator) m_controlledActors.erase(entityIdKey(*actor));
                continue;
            }
        }
        m_connections.push_back(std::move(connection));
    }
    return true;
}

bool TcpServer::receiveInput(Connection& connection) {
    std::array<std::uint8_t, 4096> buffer{};
    while (true) {
        std::size_t received = 0;
        const LocalStream::Status status = connection.receive(buffer.data(), buffer.size(), received);
        if (status == LocalStream::Status::NotReady) {
            return true;
        }
        if (status == LocalStream::Status::Disconnected ||
            status == LocalStream::Status::Error) {
            return false;
        }
        if (received == 0) {
            return true;
        }
        if (connection.incoming.size() + received > MaxIncomingBytes) {
            return false;
        }
        connection.incoming.insert(
            connection.incoming.end(), buffer.begin(), buffer.begin() + received);
        if (!processInputFrames(connection)) {
            return false;
        }
    }
}

bool TcpServer::processInputFrames(Connection& connection) {
    while (connection.incoming.size() >= FrameHeaderSize) {
        const std::uint32_t packetSize = readFrameLength(connection.incoming.data());
        if (packetSize < 2 || packetSize > MaxIncomingBytes) {
            return false;
        }
        const std::size_t frameSize = FrameHeaderSize + packetSize;
        if (connection.incoming.size() < frameSize) {
            return true;
        }

        const std::uint8_t* packet = connection.incoming.data() + FrameHeaderSize;
        if (packet[0] != voxellancer::protocol::ProtocolVersion) {
            return false;
        }

        if (packet[1] == 14) {
            std::vector<voxellancer::protocol::EntityId> refresh;
            if (!m_campaign || !m_campaign->contains(connection.actor)) {
                return false;
            }
            const auto previousShape = m_world.shieldShape();
            if (!m_campaign->handleAction(connection.actor, packet, packetSize, refresh)) {
                return false;
            }
            if (previousShape != m_world.shieldShape()) {
                for (auto* ship : m_world.ships()) {
                    const auto id = m_world.entityId(ship);
                    if (!id) continue;
                    for (auto& peer : m_connections)
                        if (std::find(peer.contentRefresh.begin(),peer.contentRefresh.end(),*id) ==
                            peer.contentRefresh.end()) peer.contentRefresh.push_back(*id);
                }
            }
            for (const auto actor : refresh) {
                for (auto& peer : m_connections) {
                    if (std::find(peer.contentRefresh.begin(), peer.contentRefresh.end(), actor) ==
                        peer.contentRefresh.end()) peer.contentRefresh.push_back(actor);
                }
            }
        } else if (packet[1] == 5) {
            if (voxellancer::protocol::decodeSnapshotResyncRequest(
                    packet, packetSize) !=
                voxellancer::protocol::DecodeError::None) {
                return false;
            }
            const std::uint64_t tick = m_session.tickIndex();
            if (connection.hasResynced &&
                tick - connection.lastResyncTick < SnapshotIntervalTicks) {
                return false;
            }
            connection.hasResynced = true;
            connection.lastResyncTick = tick;
            connection.snapshotSequence = 0;
            connection.snapshotBaseline.clear();
            connection.equipmentBaseline.clear();
            if (!sendSnapshot(connection, ++m_snapshotSequence)) {
                return false;
            }
        } else {
            if (packetSize != voxellancer::protocol::InputCommandPacketSize) {
                return false;
            }
            voxellancer::protocol::InputCommand command;
            const voxellancer::protocol::DecodeError decodeResult =
                voxellancer::protocol::decodeInputCommand(
                    packet,
                    packetSize,
                    command
                );
            if (decodeResult != voxellancer::protocol::DecodeError::None) {
                return false;
            }
            if (connection.spectator) {
                connection.incoming.erase(
                    connection.incoming.begin(),
                    connection.incoming.begin() + static_cast<std::ptrdiff_t>(frameSize));
                continue;
            }
            const auto actor = m_campaign
                ? m_campaign->controlledActor(connection.actor) : connection.actor;
            const voxellancer::protocol::InputCommandResult result =
                m_session.submitInputCommand(actor, command);
            if (result != voxellancer::protocol::InputCommandResult::Queued) {
                voxellancer::protocol::InputCommandAcknowledgementPacket acknowledgement{};
                if (!voxellancer::protocol::encodeInputCommandAcknowledgement(
                        {command.sequence, result}, acknowledgement) ||
                    !queuePacket(
                        connection,
                        acknowledgement.data(),
                        acknowledgement.size())) {
                    return false;
                }
            }
        }
        connection.incoming.erase(
            connection.incoming.begin(),
            connection.incoming.begin() + static_cast<std::ptrdiff_t>(frameSize));
    }
    return true;
}

bool TcpServer::sendPending(Connection& connection) {
    while (true) {
        if (connection.outgoing.empty() && !flushDeferred(connection)) {
            return false;
        }
        if (connection.outgoing.empty()) {
            return true;
        }
        std::vector<std::uint8_t>& packet = connection.outgoing.front();
        std::size_t sent = 0;
        const LocalStream::Status status = connection.send(packet.data() + connection.outgoingOffset,
            packet.size() - connection.outgoingOffset, sent);
        if (status == LocalStream::Status::NotReady) {
            return true;
        }
        if (status == LocalStream::Status::Disconnected ||
            status == LocalStream::Status::Error) {
            return false;
        }
        if (sent == 0) {
            return true;
        }
        connection.bytesSent += sent;
        connection.outgoingOffset += sent;
        connection.outgoingBytes -= sent;
        if (connection.outgoingOffset == packet.size()) {
            connection.outgoing.pop_front();
            connection.outgoingOffset = 0;
        }
    }
}

bool TcpServer::flushDeferred(Connection& connection) {
    while (!connection.deferredOutgoing.empty()) {
        const std::vector<std::uint8_t>& data =
            connection.deferredOutgoing.front();
        if (connection.outgoingBytes + data.size() + FrameHeaderSize >
            MaxOutboundBytes) {
            return true;
        }

        std::vector<std::uint8_t> frame(data.size() + FrameHeaderSize);
        writeFrameLength(frame.data(), static_cast<std::uint32_t>(data.size()));
        std::copy(data.begin(), data.end(), frame.begin() + FrameHeaderSize);
        connection.outgoingBytes += frame.size();
        connection.outgoing.push_back(std::move(frame));
        connection.deferredOutgoingBytes -= data.size() + FrameHeaderSize;
        connection.deferredOutgoing.pop_front();
    }
    return true;
}

bool TcpServer::queuePacket(
    Connection& connection,
    const std::uint8_t* data,
    std::size_t size
) {
    BenchmarkCpuScope queueScope(BenchmarkMetric::ServerPacketQueue);
    if (size == 0 || size > MaxOutboundBytes - FrameHeaderSize) {
        return false;
    }
    if (!connection.deferredOutgoing.empty() ||
        connection.outgoingBytes + size + FrameHeaderSize > MaxOutboundBytes) {
        const std::size_t framedSize = size + FrameHeaderSize;
        if (framedSize > MaxDeferredOutboundBytes -
                connection.deferredOutgoingBytes) {
            return false;
        }
        connection.deferredOutgoing.emplace_back(data, data + size);
        connection.deferredOutgoingBytes += framedSize;
        BenchmarkProfiler::instance().addCounter(BenchmarkCounter::PacketsQueued);
        BenchmarkProfiler::instance().addCounter(
            BenchmarkCounter::PacketBytesQueued, framedSize);
        return true;
    }
    std::vector<std::uint8_t> frame(size + FrameHeaderSize);
    writeFrameLength(frame.data(), static_cast<std::uint32_t>(size));
    std::copy(data, data + size, frame.begin() + FrameHeaderSize);
    connection.outgoingBytes += frame.size();
    connection.outgoing.push_back(std::move(frame));
    BenchmarkProfiler::instance().addCounter(BenchmarkCounter::PacketsQueued);
    BenchmarkProfiler::instance().addCounter(
        BenchmarkCounter::PacketBytesQueued, size + FrameHeaderSize);
    return true;
}

bool TcpServer::sendSnapshot(Connection& connection, std::uint64_t sequence) {
    std::vector<voxellancer::protocol::EntitySnapshot> worldState;
    {
        BenchmarkCpuScope scope(BenchmarkMetric::ServerSnapshotBuild);
        if (!m_session.createSnapshotState(worldState)) {
            return false;
        }
    }
    return sendSnapshot(connection, sequence, worldState);
}

bool TcpServer::sendSnapshot(
    Connection& connection,
    std::uint64_t sequence,
    const std::vector<voxellancer::protocol::EntitySnapshot>& worldState
) {
    const auto view = m_campaign
        ? m_campaign->viewActor(connection.actor) : connection.actor;
    WorldObject* actor = m_world.worldObject(view);
    if (actor == nullptr && !m_campaign) {
        return false;
    }

    std::vector<voxellancer::protocol::EntitySnapshot> current;
    voxellancer::protocol::SnapshotFrame frame;

    BenchmarkProfiler::instance().addCounter(
        BenchmarkCounter::SnapshotEntitiesConsidered, worldState.size());
    current.reserve(worldState.size());
    const glm::vec3 center = actor ? actor->position() : glm::vec3(0);
    bool deltaBuilt = false;
    {
        BenchmarkCpuScope scope(BenchmarkMetric::ServerInterestFilter);
        for (const auto& snapshot : worldState) {
            const glm::vec3 offset = snapshot.position - center;
            if (snapshot.id == view ||
                glm::dot(offset, offset) <= m_interestRadiusSquared) {
                current.push_back(snapshot);
                if (m_campaign) {
                    current.back().hostile = m_campaign->isHostile(snapshot.id);
                }
            }
        }
    }
    {
        BenchmarkCpuScope scope(BenchmarkMetric::ServerSnapshotDelta);
        deltaBuilt = voxellancer::protocol::buildSnapshotDelta(
            sequence,
            m_session.tickIndex(),
            connection.snapshotSequence,
            current,
            connection.snapshotBaseline,
            frame);
    }
    BenchmarkProfiler::instance().addCounter(
        BenchmarkCounter::SnapshotEntitiesVisible, current.size());
    if (!deltaBuilt) {
        std::cerr << "Could not build snapshot delta at simulation interval "
            << m_session.tickIndex() << " ("
            << current.size() << " visible entities, "
            << connection.snapshotBaseline.size() << " baseline entities).\n";
        return false;
    }

    std::vector<voxellancer::protocol::EntityId> newEntities;
    for (const auto& update : frame.updates) {
        const bool alreadyVisible = std::any_of(
            connection.snapshotBaseline.begin(),
            connection.snapshotBaseline.end(),
            [&update](const auto& existing) {
                return existing.id == update.id;
            });
        if (!alreadyVisible) {
            newEntities.push_back(update.id);
        }
    }

    std::vector<std::uint8_t> packet;
    bool packetEncoded = false;
    {
        BenchmarkCpuScope scope(BenchmarkMetric::ServerSnapshotEncoding);
        packetEncoded = voxellancer::protocol::encodeSnapshotFrame(frame, packet);
    }
    if (!packetEncoded || !queuePacket(connection, packet.data(), packet.size())) {
        return false;
    }
    for (const auto entity : newEntities) {
        if (!sendEntityContent(connection, entity)) {
            return false;
        }
        for (const auto entity : connection.contentRefresh) {
            if (std::find(newEntities.begin(), newEntities.end(), entity) == newEntities.end() &&
                std::any_of(current.begin(), current.end(),
                    [entity](const auto& snapshot) { return snapshot.id == entity; }) &&
                !sendEntityContent(connection, entity)) return false;
        }
        connection.contentRefresh.clear();
    }
    if (!voxellancer::protocol::applySnapshotFrame(
            frame, connection.snapshotSequence, connection.snapshotBaseline)) {
        return false;
    }
    connection.snapshotSequence = sequence;
    for (const auto removed : frame.removals) {
        connection.equipmentBaseline.erase(entityIdKey(removed));
    }
    if (!sendEquipmentUpdates(connection, current)) {
        return false;
    }
    return true;
}

void TcpServer::sendVoxelRemovalEvents(
    const std::vector<voxellancer::protocol::VoxelRemovalEvent>& events
) {
    for (std::size_t index = 0; index < m_connections.size();) {
        Connection& connection = m_connections[index];
        bool connectionFailed = false;
        for (const auto& event : events) {
            const bool interested = std::any_of(
                connection.snapshotBaseline.begin(),
                connection.snapshotBaseline.end(),
                [&event](const auto& snapshot) {
                    return snapshot.id == event.entity;
                });
            if (!interested) {
                continue;
            }

            voxellancer::protocol::VoxelRemovalPacket packet{};
            if (!voxellancer::protocol::encodeVoxelRemovalEvent(event, packet)) {
                throw std::runtime_error("Simulation produced an invalid voxel removal event.");
            }
            if (!queuePacket(connection, packet.data(), packet.size())) {
                connectionFailed = true;
                break;
            }
        }
        if (connectionFailed) {
            removeConnection(index, "voxel removal event send failed");
        } else {
            ++index;
        }
    }
}

void TcpServer::sendVoxelDamageEvents(
    const std::vector<voxellancer::protocol::VoxelDamageEvent>& events
) {
    for (std::size_t index = 0; index < m_connections.size();) {
        Connection& connection = m_connections[index];
        bool connectionFailed = false;
        for (const auto& event : events) {
            const bool interested = std::any_of(
                connection.snapshotBaseline.begin(),
                connection.snapshotBaseline.end(),
                [&event](const auto& snapshot) {
                    return snapshot.id == event.entity;
                });
            if (!interested) {
                continue;
            }

            voxellancer::protocol::VoxelDamagePacket packet{};
            if (!voxellancer::protocol::encodeVoxelDamageEvent(event, packet)) {
                throw std::runtime_error("Simulation produced an invalid voxel damage event.");
            }
            if (!queuePacket(connection, packet.data(), packet.size())) {
                connectionFailed = true;
                break;
            }
        }
        if (connectionFailed) {
            removeConnection(index, "voxel damage event send failed");
        } else {
            ++index;
        }
    }
}

void TcpServer::sendShieldHitEvents(
    const std::vector<voxellancer::protocol::ShieldHitEvent>& events
) {
    for (std::size_t index = 0; index < m_connections.size();) {
        Connection& connection = m_connections[index];
        bool connectionFailed = false;
        for (const auto& event : events) {
            const bool interested = std::any_of(
                connection.snapshotBaseline.begin(),
                connection.snapshotBaseline.end(),
                [&event](const auto& snapshot) {
                    return snapshot.id == event.entity;
                });
            if (!interested) {
                continue;
            }

            voxellancer::protocol::ShieldHitEventPacket packet{};
            if (!voxellancer::protocol::encodeShieldHitEvent(event, packet)) {
                throw std::runtime_error(
                    "Simulation produced an invalid shield-hit event.");
            }
            if (!queuePacket(connection, packet.data(), packet.size())) {
                connectionFailed = true;
                break;
            }
        }
        if (connectionFailed) {
            removeConnection(index, "shield-hit event send failed");
        } else {
            ++index;
        }
    }
}

void TcpServer::sendProjectileImpactEvents(
    const std::vector<voxellancer::protocol::ProjectileImpactEvent>& events) {
    for (std::size_t index = 0; index < m_connections.size();) {
        auto& connection = m_connections[index];
        bool failed = false;
        for (const auto& event : events) {
            const bool interested = std::any_of(connection.snapshotBaseline.begin(),
                connection.snapshotBaseline.end(),[&](const auto& body) {
                    const auto delta = body.position-event.position;
                    return body.kind == voxellancer::protocol::EntitySnapshot::Kind::Ship &&
                        glm::dot(delta,delta) <= m_interestRadiusSquared;
                });
            if (!interested) continue;
            voxellancer::protocol::ProjectileImpactEventPacket packet{};
            if (!voxellancer::protocol::encodeProjectileImpactEvent(event,packet))
                throw std::runtime_error("Simulation produced an invalid projectile-impact event.");
            if (!queuePacket(connection,packet.data(),packet.size())) { failed = true; break; }
        }
        if (failed) removeConnection(index,"projectile-impact event send failed");
        else ++index;
    }
}

void TcpServer::sendMissionStateEvents(
    const std::vector<voxellancer::protocol::MissionStateEvent>& events
) {
    for (std::size_t index = 0; index < m_connections.size();) {
        Connection& connection = m_connections[index];
        bool connectionFailed = false;
        for (const auto& event : events) {
            voxellancer::protocol::MissionStateEventPacket packet{};
            if (!voxellancer::protocol::encodeMissionStateEvent(event, packet)) {
                throw std::runtime_error(
                    "Simulation produced an invalid mission-state event.");
            }
            if (!queuePacket(connection, packet.data(), packet.size())) {
                connectionFailed = true;
                break;
            }
        }
        if (connectionFailed) {
            removeConnection(index, "mission-state event send failed");
        } else {
            ++index;
        }
    }
}

void TcpServer::sendWeaponFiredEvents(
    const std::vector<voxellancer::protocol::WeaponFiredEvent>& events
) {
    for (std::size_t index = 0; index < m_connections.size();) {
        Connection& connection = m_connections[index];
        bool connectionFailed = false;
        for (const auto& event : events) {
            const bool interested = std::any_of(
                connection.snapshotBaseline.begin(),
                connection.snapshotBaseline.end(),
                [&event](const auto& snapshot) {
                    return snapshot.id == event.entity;
                });
            if (!interested) {
                continue;
            }

            voxellancer::protocol::WeaponFiredEventPacket packet{};
            if (!voxellancer::protocol::encodeWeaponFiredEvent(event, packet)) {
                throw std::runtime_error(
                    "Simulation produced an invalid weapon-fired event.");
            }
            if (!queuePacket(connection, packet.data(), packet.size())) {
                connectionFailed = true;
                break;
            }
        }
        if (connectionFailed) {
            removeConnection(index, "weapon-fired event send failed");
        } else {
            ++index;
        }
    }
}

bool TcpServer::sendEntityContent(
    Connection& connection,
    voxellancer::protocol::EntityId entity
) {
    WorldObject* worldObject = m_world.worldObject(entity);
    if (worldObject == nullptr) {
        return false;
    }

    voxellancer::protocol::EntityContentSnapshot content;
    content.id = entity;
    content.definitionKey = worldObject->info().definitionKey();
    if (worldObject->objectType() == WorldObjectType::Ship)
        content.shieldType = static_cast<Ship*>(worldObject)->shieldType();
    content.voxels.reserve(worldObject->voxelMap().size());
    for (const auto& entry : worldObject->voxelMap()) {
        const Voxel* voxel = entry.second;
        if (voxel == nullptr) {
            throw std::runtime_error("World object contains a null voxel.");
        }
        content.voxels.push_back(voxellancer::protocol::EntityVoxelState{
            entry.first,
            voxel->visuals().color(),
            voxel->density(),
            voxel->hp(),
            voxel->maxHP()
        });
    }
    content.equipment = collectEquipmentState(worldObject->components());
    std::sort(
        content.voxels.begin(),
        content.voxels.end(),
        [](const auto& left, const auto& right) {
            if (left.cell.x != right.cell.x) {
                return left.cell.x < right.cell.x;
            }
            if (left.cell.y != right.cell.y) {
                return left.cell.y < right.cell.y;
            }
            return left.cell.z < right.cell.z;
        });
    std::vector<std::uint8_t> packet;
    if (!voxellancer::protocol::encodeEntityContent(content, packet)) {
        throw std::runtime_error(
            "World object exceeds the supported replicated content limits.");
    }
    if (!queuePacket(connection, packet.data(), packet.size())) {
        return false;
    }
    connection.equipmentBaseline[entityIdKey(entity)] =
        std::move(content.equipment);
    return true;
}

bool TcpServer::sendEquipmentUpdates(
    Connection& connection,
    const std::vector<voxellancer::protocol::EntitySnapshot>& entities
) {
    for (const auto& entity : entities) {
        const auto baseline = connection.equipmentBaseline.find(
            entityIdKey(entity.id));
        if (baseline == connection.equipmentBaseline.end()) {
            return false;
        }
        WorldObject* worldObject = m_world.worldObject(entity.id);
        if (worldObject == nullptr) {
            return false;
        }
        auto equipment = collectEquipmentState(worldObject->components());
        if (equipment == baseline->second) {
            continue;
        }

        voxellancer::protocol::EntityEquipmentSnapshot snapshot{
            entity.id,
            std::move(equipment)
        };
        std::vector<std::uint8_t> packet;
        if (!voxellancer::protocol::encodeEntityEquipmentSnapshot(
                snapshot, packet)) {
            throw std::runtime_error(
                "World object exceeds the supported equipment-state limits.");
        }
        if (!queuePacket(connection, packet.data(), packet.size())) {
            return false;
        }
        baseline->second = std::move(snapshot.equipment);
    }
    return true;
}

void TcpServer::broadcastSnapshot() {
    const std::uint64_t sequence = ++m_snapshotSequence;
    const bool hasActorConnection = std::any_of(
        m_connections.begin(),
        m_connections.end(),
        [](const Connection& connection) {
            return connection.actor.valid();
        });
    if (!hasActorConnection) {
        return;
    }

    std::vector<voxellancer::protocol::EntitySnapshot> worldState;
    bool snapshotCreated = false;
    {
        BenchmarkCpuScope scope(BenchmarkMetric::ServerSnapshotBuild);
        snapshotCreated = m_session.createSnapshotState(worldState);
    }
    if (!snapshotCreated) {
        std::cerr << "Could not build shared snapshot at simulation interval "
            << m_session.tickIndex() << ".\n";
        for (std::size_t index = 0; index < m_connections.size();) {
            if (m_connections[index].actor.valid()) {
                removeConnection(index, "shared snapshot build failed");
            } else {
                ++index;
            }
        }
        return;
    }

    for (std::size_t index = 0; index < m_connections.size();) {
        if (!m_connections[index].actor.valid()) {
            ++index;
            continue;
        }
        if (!sendSnapshot(m_connections[index], sequence, worldState)) {
            removeConnection(index, "snapshot send failed");
        } else {
            ++index;
        }
    }
}

void TcpServer::broadcastLobbyStatus() {
    if (m_targetPlayers == 0 ||
        (m_lastLobbyConnected == m_connections.size() &&
            m_lastLobbyStarted == m_worldStarted)) {
        return;
    }
    const voxellancer::protocol::LobbyStatus status{
        static_cast<std::uint16_t>(m_connections.size()),
        static_cast<std::uint16_t>(std::max(m_targetPlayers, m_connections.size())),
        m_worldStarted
    };
    voxellancer::protocol::LobbyStatusPacket packet{};
    if (!voxellancer::protocol::encodeLobbyStatus(status, packet)) {
        throw std::runtime_error("Could not encode multiplayer lobby status.");
    }
    for (Connection& connection : m_connections) {
        if (!queuePacket(connection, packet.data(), packet.size())) {
            throw std::runtime_error("Could not queue multiplayer lobby status.");
        }
    }
    m_lastLobbyConnected = m_connections.size();
    m_lastLobbyStarted = m_worldStarted;
}

void TcpServer::sendAcknowledgements() {
    const auto acknowledgements = m_session.drainInputCommandAcknowledgements();
    for (const SimulationSession::InputCommandAcknowledgement& acknowledgement :
        acknowledgements) {
        const auto connection = std::find_if(
            m_connections.begin(),
            m_connections.end(),
            [this, &acknowledgement](const Connection& candidate) {
                return (m_campaign ? m_campaign->controlledActor(candidate.actor)
                    : candidate.actor) == acknowledgement.actor;
            });
        if (connection == m_connections.end()) {
            continue;
        }
        voxellancer::protocol::InputCommandAcknowledgementPacket packet{};
        if (!voxellancer::protocol::encodeInputCommandAcknowledgement(
                {acknowledgement.sequence, acknowledgement.result}, packet) ||
            !queuePacket(*connection, packet.data(), packet.size())) {
            const std::size_t index =
                static_cast<std::size_t>(connection - m_connections.begin());
            removeConnection(index, "input acknowledgement send failed");
        }
    }
}

void TcpServer::removeConnection(std::size_t index, const char* reason) {
    Connection& connection = m_connections[index];
    const bool contractPlayer = m_campaign && m_campaign->contains(connection.actor);
    if (contractPlayer) {
        m_campaign->removePlayer(connection.actor);
    }
    std::cerr << "Client disconnected from local simulation at simulation "
        "interval " << m_session.tickIndex() << ": " << reason << ".\n";
    connection.disconnect();
    const bool adopted = connection.spectator ||
        (m_campaign && connection.actor.valid() && m_campaign->releasePlayer(connection.actor));
    if (connection.actor.valid() && !connection.spectator) {
        m_controlledActors.erase(entityIdKey(connection.actor));
    }
    if (!contractPlayer && !adopted && connection.actor.valid() &&
        !m_session.requestActorRemoval(connection.actor)) {
        std::cerr << "Could not queue disconnected actor removal.\n";
    }
    m_connections.erase(m_connections.begin() + static_cast<std::ptrdiff_t>(index));
}

void TcpServer::allowLateJoiners(std::size_t maxClients) {
    m_lateJoinLimit = maxClients;
}

void TcpServer::enableCampaign(std::unique_ptr<Campaign> meta) {
    if (m_campaign) {
        throw std::logic_error("A meta game is already enabled.");
    }
    m_campaign = std::move(meta);
    m_session.setPlayerInputEnabled(false);
}

void TcpServer::sendCampaignStatus() {
    for (std::size_t index = 0; index < m_connections.size();) {
        auto& connection = m_connections[index];
        if (!m_campaign->contains(connection.actor)) {
            ++index;
            continue;
        }
        const auto packet = m_campaign->statusPacket(connection.actor);
        if (!connection.campaignStatus || *connection.campaignStatus != packet) {
            if (!queuePacket(connection, packet.data(), packet.size())) {
                removeConnection(index, "meta status send failed");
                continue;
            }
            connection.campaignStatus = packet;
        }
        ++index;
    }
}

std::optional<voxellancer::protocol::EntityId> TcpServer::availableActor() const {
    // Ships of disconnected clients stay in the world until the next tick
    // applies their removal; never hand them to a new connection.
    if (m_preferredActor &&
        m_world.worldObject(*m_preferredActor) != nullptr &&
        !m_session.actorRemovalPending(*m_preferredActor) &&
        m_controlledActors.find(entityIdKey(*m_preferredActor)) ==
            m_controlledActors.end()) {
        return m_preferredActor;
    }
    for (Ship* ship : m_world.ships()) {
        const auto id = m_world.entityId(ship);
        if (id && (!m_campaign || m_campaign->contains(*id)) &&
            !m_session.actorRemovalPending(*id) &&
            m_controlledActors.find(entityIdKey(*id)) == m_controlledActors.end()) {
            return id;
        }
    }
    return std::nullopt;
}
