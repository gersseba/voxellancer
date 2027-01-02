#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <deque>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifndef __EMSCRIPTEN__
#include <SFML/Network/TcpListener.hpp>
#include <SFML/Network/TcpSocket.hpp>
#endif

#include "protocol/serverprotocol.h"
#include "protocol/localstream.h"

class SimulationSession;
class World;
class Campaign;

class TcpServer {
public:
    static constexpr std::size_t MaxClients = 16;

    struct ClientStatistics {
        voxellancer::protocol::EntityId actor;
        std::uint64_t bytesSent = 0;
        std::size_t visibleEntityCount = 0;
    };

    TcpServer(
        World& world,
        SimulationSession& session,
        std::uint16_t port,
        float interestRadius = 650.0f,
        std::optional<voxellancer::protocol::EntityId> preferredActor =
            std::nullopt,
        std::size_t targetPlayers = 0,
        std::unique_ptr<LocalStream> localStream = {},
        bool anyInterface = false
    );
    ~TcpServer();

    TcpServer(const TcpServer&) = delete;
    TcpServer& operator=(const TcpServer&) = delete;

    std::uint16_t port() const;
    std::size_t clientCount() const;
    bool worldStarted() const;
    void startWorldForPlayers(
        const std::vector<voxellancer::protocol::EntityId>& actors
    );
    std::vector<ClientStatistics> clientStatistics() const;
    void poll();
    // Hosts the system that wraps combat scenes (see Campaign).
    // The player who flies (or has lost) `from` flies `to` from now on, a ship of the running world that no other
    // player controls. False if there is no such player or ship.
    bool reassignPlayer(voxellancer::protocol::EntityId from, voxellancer::protocol::EntityId to);
    void enableCampaign(std::unique_ptr<Campaign> meta);
    // Lets the campaign hand players that connect after the world started (see Campaign::nextJoin).
    void allowLateJoiners(std::size_t maxClients);

private:
    struct Connection {
#ifndef __EMSCRIPTEN__
        std::unique_ptr<sf::TcpSocket> socket;
#endif
        std::unique_ptr<LocalStream> localStream;
        void disconnect();
        LocalStream::Status receive(void* data, std::size_t size, std::size_t& received);
        LocalStream::Status send(const void* data, std::size_t size, std::size_t& sent);
        voxellancer::protocol::EntityId actor;
        bool spectator = false;
        std::vector<std::uint8_t> incoming;
        // Framed packets waiting for the socket, back to back so that one call sends many of them.
        std::vector<std::uint8_t> outgoing;
        // How much of `outgoing` the socket has taken already.
        std::size_t outgoingOffset = 0;
        std::size_t outgoingBytes() const { return outgoing.size() - outgoingOffset; }
        void appendFrame(const std::uint8_t* data, std::size_t size);
        std::deque<std::vector<std::uint8_t>> deferredOutgoing;
        std::size_t deferredOutgoingBytes = 0;
        std::uint64_t snapshotSequence = 0;
        std::uint64_t lastResyncTick = 0;
        std::uint64_t bytesSent = 0;
        bool hasResynced = false;
        bool environmentSent = false;
        std::optional<std::vector<std::uint8_t>> campaignStatus;
        std::vector<voxellancer::protocol::EntitySnapshot> snapshotBaseline;
        std::vector<voxellancer::protocol::EntityId> contentRefresh;
        std::unordered_map<
            std::uint64_t,
            std::vector<voxellancer::protocol::EntityEquipmentState>
        > equipmentBaseline;
    };

    static constexpr std::size_t MaxIncomingBytes = 4096;
    static constexpr std::size_t MaxOutboundBytes = 1024 * 1024;
    static constexpr std::size_t MaxDeferredOutboundBytes = 16 * 1024 * 1024;
    static constexpr std::uint64_t SnapshotIntervalTicks = 2;

    World& m_world;
    SimulationSession& m_session;
#ifndef __EMSCRIPTEN__
    sf::TcpListener m_listener;
#endif
    std::unique_ptr<LocalStream> m_localStream;
    bool m_inProcess;
    std::uint16_t m_port;
    float m_interestRadiusSquared;
    std::optional<voxellancer::protocol::EntityId> m_preferredActor;
    std::size_t m_targetPlayers;
    std::size_t m_lateJoinLimit = 0;
    bool m_worldStarted = true;
    std::size_t m_lastLobbyConnected = static_cast<std::size_t>(-1);
    bool m_lastLobbyStarted = false;
    std::uint64_t m_snapshotSequence = 0;
    std::uint64_t m_nextSnapshotTick = SnapshotIntervalTicks;
    std::unordered_set<std::uint64_t> m_controlledActors;
    std::vector<Connection> m_connections;
    std::unique_ptr<Campaign> m_campaign;

    bool acceptConnections();
    bool receiveInput(Connection& connection);
    bool processInputFrames(Connection& connection);
    bool sendPending(Connection& connection);
    void flushDeferred(Connection& connection);
    bool queuePacket(Connection& connection, const std::uint8_t* data, std::size_t size);
    bool sendSnapshot(Connection& connection, std::uint64_t sequence);
    bool sendSnapshot(
        Connection& connection,
        std::uint64_t sequence,
        const std::vector<voxellancer::protocol::EntitySnapshot>& worldState
    );
    bool sendEntityContent(
        Connection& connection,
        voxellancer::protocol::EntityId entity
    );
    bool sendEquipmentUpdates(
        Connection& connection,
        const std::vector<voxellancer::protocol::EntitySnapshot>& entities
    );
    template<typename Packet, typename Event, typename Interested>
    void sendEvents(const std::vector<Event>& events,
        bool (*encode)(const Event&, Packet&), const std::string& name, Interested interested);
    // Whether the connection has been told about the entity.
    static bool knows(const Connection& connection, voxellancer::protocol::EntityId entity);
    void sendVoxelRemovalEvents(
        const std::vector<voxellancer::protocol::VoxelRemovalEvent>& events
    );
    void sendVoxelDamageEvents(
        const std::vector<voxellancer::protocol::VoxelDamageEvent>& events
    );
    void sendShieldHitEvents(
        const std::vector<voxellancer::protocol::ShieldHitEvent>& events
    );
    void sendProjectileImpactEvents(const std::vector<voxellancer::protocol::ProjectileImpactEvent>& events);
    void sendMissionStateEvents(
        const std::vector<voxellancer::protocol::MissionStateEvent>& events
    );
    void sendWeaponFiredEvents(
        const std::vector<voxellancer::protocol::WeaponFiredEvent>& events
    );
    void broadcastSnapshot();
    void broadcastLobbyStatus();
    void sendCampaignStatus();
    void sendAcknowledgements();
    void removeConnection(std::size_t index, const char* reason);
    std::optional<voxellancer::protocol::EntityId> availableActor() const;
};
