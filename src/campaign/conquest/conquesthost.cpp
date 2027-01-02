#ifndef __EMSCRIPTEN__

#include "conquesthost.h"
#include "conquestarena.h"
#include "remotecombat.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace conquest {

namespace {
    constexpr float StepSeconds = 1.0f / 30.0f;
    constexpr float StateIntervalSeconds = 0.05f;
    constexpr float MaxCatchUpSeconds = 0.25f;
    constexpr float AutosaveSeconds = 30.0f;
    constexpr std::uint32_t SaveMagic = 0x51434c56;   // "VLCQ"
    constexpr std::uint8_t SaveVersion = 11, SaveWithoutRenown = 10;

    std::int64_t unixNow() {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }
}

ConquestHost::ConquestHost(std::uint32_t seed, std::uint16_t port, std::string savePath, bool multiplayer):
    m_session(seed), m_multiplayer(multiplayer), m_started(!multiplayer), m_savePath(std::move(savePath)) {
    loadGame();
    m_debug = std::getenv("VL_CONQUEST_DEBUG") != nullptr;
    m_session.setDebugCommands(m_debug);
    m_session.setShared(m_multiplayer);
    if (m_listener.listen(port, m_multiplayer ? sf::IpAddress::Any : sf::IpAddress::LocalHost) != sf::Socket::Status::Done)
        throw std::runtime_error("Could not listen on the requested conquest port.");
    m_listener.setBlocking(false);
    m_port = m_listener.getLocalPort();
}

ConquestHost::~ConquestHost() {
    // Only a campaign that somebody played is written back.
    if (m_hadPlayer && m_started) saveGame();
}

void ConquestHost::loadGame() {
    if (m_savePath.empty()) return;
    std::ifstream file(m_savePath, std::ios::binary);
    if (!file) return;
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    try {
        wire::Reader in(bytes);
        if (in.get<std::uint32_t>() != SaveMagic) return;
        const auto version = in.get<std::uint8_t>();
        if (version != SaveVersion && version != SaveWithoutRenown) return;
        const auto away = static_cast<float>(std::max<std::int64_t>(0, unixNow() - in.get<std::int64_t>()));
        const auto primary = in.get<std::uint64_t>();
        if (!m_session.load(in, away, version != SaveWithoutRenown)) return;
        m_primaryId = primary;
        for (auto count = in.get<std::uint32_t>(); count > 0; --count) {
            const auto id = in.get<std::uint64_t>();
            m_stored[id] = in.getBytes();
        }
    } catch (const std::exception&) {
        // An unreadable save leaves the campaign that was just built.
    }
}

void ConquestHost::saveGame() {
    if (m_savePath.empty()) return;
    wire::Writer out;
    out.put(SaveMagic);
    out.put(SaveVersion);
    out.put(unixNow());
    out.put(m_primaryId);
    std::error_code ignored;
    // A lost fleet ends the campaign for good: the next start is a new one.
    if (!m_session.save(out)) {
        std::filesystem::remove(m_savePath, ignored);
        return;
    }
    // Everybody else: the players here now and the ones that are away.
    auto others = m_stored;
    for (const auto& peer : m_peers)
        if (peer.guest && peer.guest->playerFleet()) {
            wire::Writer player;
            peer.guest->savePlayer(player);
            others[peer.id] = player.data();
        }
    out.put(static_cast<std::uint32_t>(others.size()));
    for (const auto& entry : others) {
        out.put(entry.first);
        out.putBytes(entry.second);
    }
    const auto temporary = m_savePath + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(out.data().data()), static_cast<std::streamsize>(out.data().size()));
        if (!file) return;
    }
    std::filesystem::rename(temporary, m_savePath, ignored);
}

ConquestHost::Peer* ConquestHost::host() {
    for (auto& peer : m_peers)
        if (peer.host) return &peer;
    return nullptr;
}

const ConquestHost::Peer* ConquestHost::host() const {
    for (const auto& peer : m_peers)
        if (peer.host) return &peer;
    return nullptr;
}

bool ConquestHost::playerConnected() const {
    const auto* h = host();
    return h && h->link->connected() && h->greeted;
}

std::size_t ConquestHost::playerCount() const {
    std::size_t count = 0;
    for (const auto& peer : m_peers) count += peer.greeted && peer.link->connected();
    return count;
}

bool ConquestHost::allReady() const {
    std::size_t count = 0;
    for (const auto& peer : m_peers) {
        if (!peer.greeted || !peer.link->connected()) continue;
        if (!peer.ready) return false;
        ++count;
    }
    return count > 0;
}

ConquestSession* ConquestHost::sessionOf(Peer& peer) {
    if (!peer.greeted) return nullptr;
    return peer.host ? &m_session : peer.guest.get();
}

ConquestSession* ConquestHost::sessionOf(std::uint64_t identity) {
    for (auto& peer : m_peers)
        if (peer.greeted && peer.id == identity && peer.link->connected()) return sessionOf(peer);
    return nullptr;
}

ConquestHost::Peer* ConquestHost::peerOf(const ConquestSession* session) {
    for (auto& peer : m_peers)
        if (sessionOf(peer) == session) return &peer;
    return nullptr;
}

std::vector<ConquestSession*> ConquestHost::sessions() {
    std::vector<ConquestSession*> all;
    for (auto& peer : m_peers)
        if (auto* session = sessionOf(peer); session && peer.link->connected()) all.push_back(session);
    return all;
}

void ConquestHost::accept() {
    for (;;) {
        auto socket = std::make_unique<sf::TcpSocket>();
        if (m_listener.accept(*socket) != sf::Socket::Status::Done) return;
        // A single-player game has one player; a lobby is bounded.
        if (m_peers.size() >= (m_multiplayer ? MaxPlayers : 1) || (!m_multiplayer && playerCount() > 0)) {
            socket->disconnect();
            continue;
        }
        Peer peer;
        peer.link = std::make_unique<Connection>(std::move(socket));
        m_peers.push_back(std::move(peer));
    }
}

void ConquestHost::attach(Peer& peer) {
    if (peer.host || peer.guest || !peer.greeted) return;
    peer.guest = std::make_unique<ConquestSession>(m_session, m_nextKey++);
    peer.guest->setDebugCommands(m_debug);
    if (const auto found = m_stored.find(peer.id); found != m_stored.end()) {
        wire::Reader in(found->second);
        peer.guest->loadPlayer(in);
        m_stored.erase(found);
    }
    peer.sentLayout = 0;
    peer.dirty = true;
}

void ConquestHost::detach(Peer& peer) {
    if (!peer.guest) return;
    if (m_fighting == peer.guest.get()) {
        for (auto& other : m_peers)
            if (&other != &peer && other.arenaGuest) finishGuest(other, false);
        m_arena.reset();
        m_fighting = nullptr;
    }
    if (peer.guest->playerFleet()) {
        wire::Writer player;
        peer.guest->savePlayer(player);
        m_stored[peer.id] = player.data();
    }
    peer.guest->leave();
    peer.guest.reset();
}

void ConquestHost::startGame() {
    m_started = true;
    m_lobbyDirty = true;
    for (auto& peer : m_peers) {
        attach(peer);
        peer.sentLayout = 0;
        peer.dirty = true;
    }
}

void ConquestHost::receive(Peer& peer) {
    peer.link->pump();
    for (const auto& message : peer.link->take()) {
        try {
            wire::Reader in(message);
            const auto type = static_cast<Message>(in.get<std::uint8_t>());
            if (type == Message::Hello && !peer.greeted) {
                if (in.get<std::uint8_t>() != ProtocolVersion) { peer.link->close(); continue; }
                peer.id = in.get<std::uint64_t>();
                const bool twice = std::any_of(m_peers.begin(), m_peers.end(), [&](const Peer& other) {
                    return &other != &peer && other.greeted && other.id == peer.id && other.link->connected();
                });
                if (twice) { peer.link->close(); continue; }
                peer.greeted = true;
                // The host is the first player on the machine that runs the server.
                if (!host() && peer.link->loopback() && !m_hadPlayer) {
                    peer.host = true;
                    m_hadPlayer = true;
                    if (m_multiplayer) {
                        // The campaign in the save belongs to whoever played it; the host may be someone else.
                        if (m_primaryId && m_primaryId != peer.id) {
                            wire::Writer old;
                            if (m_session.playerFleet()) m_session.savePlayer(old);
                            if (m_session.playerFleet()) m_stored[m_primaryId] = old.data();
                            m_session.respawn();
                            if (const auto found = m_stored.find(peer.id); found != m_stored.end()) {
                                wire::Reader stored(found->second);
                                m_session.loadPlayer(stored);
                                m_stored.erase(found);
                            }
                        }
                        m_primaryId = peer.id;
                    }
                }
                if (m_started) attach(peer);
                peer.sentLayout = 0;
                peer.dirty = true;
                m_lobbyDirty = true;
            } else if (type == Message::Ready && peer.greeted && !m_started) {
                peer.ready = in.get<std::uint8_t>() != 0;
                m_lobbyDirty = true;
                if (allReady()) startGame();
            } else if (type == Message::Command && peer.greeted && m_started) {
                const auto seq = in.get<std::uint32_t>();
                Command command;
                command.kind = static_cast<CommandKind>(in.get<std::uint8_t>());
                command.a = in.get<std::int32_t>();
                command.b = in.get<std::int32_t>();
                command.c = in.get<std::int32_t>();
                command.x = in.get<float>();
                command.y = in.get<float>();
                if (command.kind == CommandKind::JoinFight) {
                    if (command.a >= 1 && command.a <= 3) peer.wanted = static_cast<ConquestSession::Assist>(command.a);
                } else if (auto* session = sessionOf(peer)) {
                    session->execute(command);
                }
                peer.ack = seq;
                for (auto& other : m_peers) other.dirty = true;
            }
        } catch (const std::exception&) {
            peer.link->close();   // a malformed message ends the connection
        }
    }
}

void ConquestHost::publishLobby() {
    if (!m_lobbyDirty) return;
    m_lobbyDirty = false;
    std::vector<const Peer*> players;
    unsigned ready = 0;
    for (const auto& peer : m_peers)
        if (peer.greeted && peer.link->connected()) {
            players.push_back(&peer);
            ready += peer.ready;
        }
    for (const auto* peer : players) {
        wire::Writer out;
        out.put(static_cast<std::uint8_t>(Message::Lobby));
        out.put(static_cast<std::uint8_t>(m_started ? 1 : 0));
        out.put(static_cast<std::uint8_t>(peer->host ? 1 : 0));
        out.put(static_cast<std::uint8_t>(players.size()));
        out.put(static_cast<std::uint8_t>(ready));
        out.put(static_cast<std::uint8_t>(peer->ready ? 1 : 0));
        peer->link->send(out.data());
    }
}

void ConquestHost::publish() {
    publishLobby();
    if (!m_started) return;
    const bool due = m_sinceState >= StateIntervalSeconds;
    bool sent = false;
    for (auto& peer : m_peers) {
        auto* session = sessionOf(peer);
        if (!session || !peer.link->connected()) continue;
        if (peer.sentLayout != session->layoutRevision()) {
            wire::Writer out;
            out.put(static_cast<std::uint8_t>(Message::Layout));
            session->writeLayout(out);
            peer.link->send(out.data());
            peer.sentLayout = session->layoutRevision();
            peer.dirty = true;
        }
        // The combat port goes to the player who flies the fight; everybody else is told the world waits.
        const bool assisting = session->assisting() != ConquestSession::Assist::None;
        const std::uint16_t port = m_arena && (m_fighting == session || assisting) ? m_arena->port() : 0;
        const std::uint8_t halted = m_paused ? (m_allDocked ? 2 : 1) : 0;
        // Bit 7 tells a spectator's client not to predict or send input for a ship it does not fly.
        // A flagship that was lost turns its pilot into a spectator until they take over a wingman.
        bool flagshipLost = m_arena && m_fighting == session && !m_arena->finished() && !m_arena->playerFlying();
        if (m_arena && peer.arenaGuest && session->assisting() == ConquestSession::Assist::Fleet) {
            const auto alive = m_arena->guestReport(*peer.arenaGuest).alive;
            flagshipLost = !alive.empty() && !alive.front();
        }
        const std::uint8_t offers = joinOffers(peer)
            | (session->assisting() == ConquestSession::Assist::Spectator || flagshipLost ? 0x80 : 0);
        if (port != peer.sentCombat || halted != peer.sentHalted || offers != peer.sentOffers) {
            wire::Writer combat;
            combat.put(static_cast<std::uint8_t>(Message::Combat));
            combat.put(port);
            combat.put(halted);
            combat.put(offers);
            peer.sentOffers = offers;
            peer.link->send(combat.data());
            peer.sentCombat = port;
            peer.sentHalted = halted;
        }
        if (!peer.dirty && !due) continue;
        wire::Writer out;
        out.put(static_cast<std::uint8_t>(Message::State));
        out.put(peer.ack);
        session->writeState(out);
        peer.link->send(out.data());
        peer.dirty = false;
        sent = true;
    }
    if (sent) m_sinceState = 0;
}

std::uint8_t ConquestHost::joinOffers(Peer& peer) {
    auto* session = sessionOf(peer);
    if (!session || !m_arena || !m_fighting || session == m_fighting || !m_arena->running() ||
        session->mode() != ConquestSession::Mode::Map || session->assisting() != ConquestSession::Assist::None)
        return 0;
    std::uint8_t offers = 2;
    if (m_arena->wingmanFree()) offers |= 1;
    if (!session->fieldedShips().empty() && session->closeToFight(*m_fighting)) offers |= 4;
    return offers;
}

void ConquestHost::serviceGuests() {
    using Assist = ConquestSession::Assist;
    for (auto& peer : m_peers) {
        auto* session = sessionOf(peer);
        if (!session || session == m_fighting) continue;
        if (peer.arenaGuest) {
            if (m_arena->guestGone(*peer.arenaGuest)) finishGuest(peer, false);
            continue;
        }
        if (peer.wanted == Assist::None) continue;
        const auto kind = peer.wanted;
        if (!(joinOffers(peer) & (1 << (static_cast<int>(kind) - 1)))) {
            peer.wanted = Assist::None;
            continue;
        }
        if (m_arena->pendingGuests()) continue;   // one at a time, so every connection gets the right ship
        const auto role = kind == Assist::Wingman ? CombatInstance::Role::Wingman
            : kind == Assist::Spectator ? CombatInstance::Role::Spectator : CombatInstance::Role::Fleet;
        peer.arenaGuest = m_arena->addGuest(role, kind == Assist::Fleet ? session->fieldedShips() : std::vector<OwnedShip>());
        if (peer.arenaGuest) session->beginAssist(kind);
        peer.wanted = Assist::None;
        for (auto& other : m_peers) other.dirty = true;
    }
}

void ConquestHost::finishGuest(Peer& peer, bool won) {
    auto* session = sessionOf(peer);
    if (session && peer.arenaGuest && m_arena)
        session->endAssist(m_arena->guestReport(*peer.arenaGuest), won);
    else if (session)
        session->endAssist(FleetReport(), won);
    peer.arenaGuest.reset();
    peer.dirty = true;
}

ConquestSession* ConquestHost::fighter() {
    for (auto* session : sessions())
        if (session->mode() == ConquestSession::Mode::Combat && session->briefing() && session->assisting() == ConquestSession::Assist::None)
            return session;
    return nullptr;
}

// Fleets that pass by a played fight join it: friendly ones fight beside the player, hostile ones come in
// from beyond the arena. The world is told the fight goes on, so it does not settle it by itself.
void ConquestHost::feedArena() {
    if (!m_fighting || !m_fighting->briefing()) return;
    auto& world = m_session.hostWorld();
    const auto id = m_fighting->briefing()->combatId;
    world.keepCombat(id);
    for (const auto fleetId : world.takeFriendlyArrivals(id)) {
        const auto* fleet = world.fleet(fleetId);
        if (!fleet) continue;
        std::vector<OwnedShip> ships;
        for (const auto& ship : fleet->ships) ships.push_back(crewedShip(ship, static_cast<std::uint32_t>(fleetId * 64 + ships.size())));
        m_allies.push_back({fleetId, m_arena->addAllies(ships), fleet->ships});
        m_fighting->notify("A FRIENDLY FLEET JOINS THE FIGHT", 1);
    }
    for (const auto& arrivals : world.takeHostileArrivals(id)) {
        std::vector<OwnedShip> ships;
        for (const auto& ship : arrivals) ships.push_back(crewedShip(ship, m_arrived++));
        m_arena->addHostiles(ships);
        m_fighting->reinforce(static_cast<unsigned>(ships.size()));
        m_fighting->notify("ENEMY REINFORCEMENTS ARE ARRIVING", 2);
    }
}

void ConquestHost::updateCombat(float elapsedSeconds) {
    if (!m_arena) {
        if (auto* session = fighter()) {
            try {
                ConquestCombatScenario::Plan plan{session->briefing()->hostiles, session->fieldedShips(), session->hostileWave(), session->invulnerable()};
                plan.hostileStyle = fleetStyle(session->briefing()->faction, static_cast<std::uint32_t>(session->briefing()->combatId));
                plan.cover = session->combatCover();
                plan.coverSeed = session->briefing()->combatId;
                if (!m_combatProcess.empty()) {
                    try {
                        m_arena = std::make_unique<RemoteCombatInstance>(m_combatProcess, plan, 30.0f, m_multiplayer);
                    } catch (const std::exception&) {
                        m_arena.reset();
                    }
                }
                if (!m_arena) m_arena = std::make_unique<ConquestArena>(plan, 30.0f, m_multiplayer);
                m_fighting = session;
            } catch (const std::exception&) {
                // Without an arena the fleet cannot fight; the encounter is left as it was.
                session->endCombat(true, session->briefing()->allies, session->briefing()->hostiles);
            }
            for (auto& peer : m_peers) peer.dirty = true;
        }
    }
    if (!m_arena) {
        for (auto& peer : m_peers) peer.wanted = ConquestSession::Assist::None;
        return;
    }
    if (const auto forced = m_fighting->takeForcedResult()) m_arena->forceResult(*forced);
    if (m_fighting->takeEndRequest()) m_arena->abort();
    feedArena();
    m_arena->update(elapsedSeconds);
    serviceGuests();
    if (!m_arena->finished()) return;
    for (auto& peer : m_peers)
        if (peer.arenaGuest) finishGuest(peer, m_arena->hostilesRemaining() == 0);
    std::vector<FleetOutcome> allyOutcomes;
    for (const auto& ally : m_allies) {
        FleetOutcome outcome{ally.fleet, {}};
        const auto alive = m_arena->alliesAlive(ally.index);
        for (std::size_t i = 0; i < ally.ships.size() && i < alive.size(); ++i)
            if (alive[i]) outcome.ships.push_back(ally.ships[i]);
        allyOutcomes.push_back(std::move(outcome));
    }
    m_allies.clear();
    m_fighting->setAllyOutcomes(std::move(allyOutcomes));
    m_fighting->endCombat(m_arena->flagshipAlive(), m_arena->alliesSurvived(), m_arena->hostilesRemaining(),
        m_arena->neverJoined() ? FleetReport() : m_arena->fleetReport());
    m_arena.reset();
    m_fighting = nullptr;
    for (auto& peer : m_peers) peer.dirty = true;
}

void ConquestHost::step(float seconds) {
    if (!m_multiplayer) {
        m_session.update(seconds);
        return;
    }
    // The world waits only while every pilot is docked or in a fight; the first one back in space resumes it.
    const auto all = sessions();
    bool allDocked = true, paused = true;
    for (const auto* session : all) {
        const bool docked = session->mode() == ConquestSession::Mode::Docked;
        allDocked = allDocked && docked;
        paused = paused && (docked || session->fighting());
    }
    m_allDocked = allDocked;
    if (paused != m_paused) {
        m_paused = paused;
        for (auto& peer : m_peers) peer.dirty = true;
    }
    if (paused) return;
    // Nobody decides for the others how fast their time runs.
    const unsigned pace = all.size() == 1 ? all.front()->pace() : 1;
    for (auto* session : all)
        if (all.size() > 1) session->setPace(1);
    for (unsigned i = 0; i < pace; ++i) {
        const auto events = m_session.tickWorld(seconds);
        for (auto* session : all) session->advance(events);
        if (all.size() == 1 && all.front()->mode() != ConquestSession::Mode::Map) break;
    }
}

void ConquestHost::update(float elapsedSeconds) {
    accept();
    for (auto& peer : m_peers) receive(peer);
    const auto before = m_peers.size();
    for (auto& peer : m_peers)
        if (!peer.link->connected() && !peer.host) detach(peer);
    m_peers.erase(std::remove_if(m_peers.begin(), m_peers.end(), [this](const Peer& peer) {
        // The host stays in the list after leaving, so the game knows it is over.
        return !peer.link->connected() && !peer.host;
    }), m_peers.end());
    if (m_peers.size() != before) {
        m_lobbyDirty = true;
        if (!m_started && allReady()) startGame();
    }
    m_sinceState += elapsedSeconds;
    if (playerConnected() && m_started) {
        for (auto* session : sessions()) session->heal(elapsedSeconds);
        // The world runs in fixed steps, and only while its host is here.
        m_pending = std::min(m_pending + elapsedSeconds, MaxCatchUpSeconds);
        for (; m_pending >= StepSeconds; m_pending -= StepSeconds) step(StepSeconds);
        bool docked = false;
        for (const auto* session : sessions()) docked = docked || session->mode() == ConquestSession::Mode::Docked;
        if (docked && !m_wasDocked) {
            m_sinceSave = 0;
            saveGame();
        }
        m_wasDocked = docked;
        if ((m_sinceSave += elapsedSeconds) >= AutosaveSeconds) {
            m_sinceSave = 0;
            saveGame();
        }
    } else {
        m_pending = 0;
    }
    if (m_started) updateCombat(elapsedSeconds);
    publish();
    for (auto& peer : m_peers) peer.link->pump();
}

}

#endif
