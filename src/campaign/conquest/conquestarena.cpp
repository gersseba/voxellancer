#ifndef __EMSCRIPTEN__

#include "conquestarena.h"

#include <algorithm>
#include <functional>
#include <stdexcept>

#include "campaign/campaign.h"
#include "conquestenvironment.h"
#include "property/property.h"
#include "server/tcpserver.h"
#include "simulation/simulationsession.h"
#include "world/world.h"

namespace conquest {

namespace {
    constexpr float LingerSeconds = 5.0f;
    // How long a player watches the wreck of their ship before they take over a wingman.
    constexpr float TakeOverSeconds = 2.0f;
    constexpr float InterestRadius = 1500.0f;

    // Tells the server which ships are enemies, so the client can mark and lead them, and what the place looks like.
    class FightCampaign : public Campaign {
    public:
        using Claim = std::function<std::optional<Join>()>;
        using Release = std::function<bool(EntityId)>;
        using Watches = std::function<bool(EntityId)>;
        using View = std::function<EntityId(EntityId)>;
        FightCampaign(const ConquestCombatScenario& scenario, Claim claim, Release release, Watches watches, View view):
            m_scenario(scenario), m_claim(std::move(claim)), m_release(std::move(release)), m_watches(std::move(watches)),
            m_view(std::move(view)) {}
        bool staysWithoutShip(EntityId actor) const override { return m_watches(actor); }
        std::optional<Join> nextJoin() override { return m_claim(); }
        bool releasePlayer(EntityId actor) override { return m_release(actor); }
        void update() override {}
        bool contains(EntityId) const override { return false; }
        void removePlayer(EntityId) override {}
        bool combatActive() const override { return true; }
        EntityId controlledActor(EntityId player) const override { return player; }
        EntityId viewActor(EntityId player) const override { return m_view(player); }
        bool isHostile(EntityId actor) const override { return m_scenario.isHostile(actor); }
        bool handleAction(EntityId, const std::uint8_t*, std::size_t, std::vector<EntityId>&) override { return false; }
        std::vector<std::uint8_t> statusPacket(EntityId) const override { return {}; }
        std::vector<std::uint8_t> environment() const override { return encodeEnvironment(m_scenario.setup().environment); }
    private:
        const ConquestCombatScenario& m_scenario;
        Claim m_claim;
        Release m_release;
        Watches m_watches;
        View m_view;
    };

    constexpr float GuestWaitSeconds = 10.0f;
}

ConquestArena::ConquestArena(ConquestCombatScenario::Plan plan, float joinTimeoutSeconds, bool remote):
    m_plan(std::move(plan)), m_joinTimeout(joinTimeoutSeconds) {
    World::reset(false);
    m_world = World::instance(World::Mode::Server);
    m_world->setShieldShape(Property<std::string>("gameplay.shieldShape", "SPHERE").get());
    m_simulation = std::make_unique<SimulationSession>(*m_world);
    m_scenario = std::make_unique<ConquestCombatScenario>(*m_world, m_plan);
    m_scenario->addListener(this);
    m_scenario->load();
    const auto player = m_world->entityId(m_scenario->playerShip());
    if (!player) throw std::runtime_error("The conquest flagship has no entity.");
    m_player = m_flying = *player;
    // A one-player lobby: the client shows its world only after the server announces that it started.
    m_server = std::make_unique<TcpServer>(*m_world, *m_simulation, 0, InterestRadius, player, 1, std::unique_ptr<LocalStream>(), remote);
    m_server->enableCampaign(std::make_unique<FightCampaign>(*m_scenario,
        [this]() -> std::optional<Campaign::Join> {
            for (auto& guest : m_guests) {
                if (guest.claimed || guest.left) continue;
                guest.claimed = true;
                return Campaign::Join{guest.actor, guest.role == Role::Spectator};
            }
            return std::nullopt;
        },
        [this](voxellancer::protocol::EntityId actor) {
            if (actor == m_flying && !(m_flying == m_player)) {
                m_scenario->resumeAi(actor);
                return true;
            }
            for (auto& guest : m_guests) {
                if (guest.role == Role::Spectator || !guest.claimed || guest.left || !(guest.actor == actor)) continue;
                guest.left = true;
                m_scenario->resumeAi(actor);
                return true;
            }
            return false;
        },
        // Who came with a fleet watches the rest of it fight.
        [this](voxellancer::protocol::EntityId actor) {
            return actor == m_flying || std::any_of(m_guests.begin(), m_guests.end(), [&](const Guest& guest) {
                return guest.role == Role::Fleet && !guest.left && guest.actor == actor; });
        },
        [this](voxellancer::protocol::EntityId actor) {
            if (m_world->worldObject(actor)) return actor;
            for (std::size_t i = 1; i < m_plan.fleet.size(); ++i)
                if (const auto wingman = m_scenario->wingman(i)) return *wingman;
            for (const auto id : m_scenario->groupActors(0))
                if (m_world->worldObject(id)) return id;
            for (const auto& guest : m_guests)
                if (guest.role == Role::Fleet)
                    for (const auto id : m_scenario->groupActors(guest.fleet))
                        if (m_world->worldObject(id)) return id;
            return actor;
        }));
    if (remote) m_server->allowLateJoiners(8);
}

ConquestArena::~ConquestArena() {
    m_server.reset();
    m_scenario.reset();
    m_simulation.reset();
    World::reset(false);
}

std::uint16_t ConquestArena::port() const {
    return m_server->port();
}

void ConquestArena::update(float elapsedSeconds) {
    m_server->poll();
    if (m_finished) {
        m_linger -= elapsedSeconds;
        return;
    }
    if (m_server->clientCount() > 0 && !m_server->worldStarted()) m_server->startWorldForPlayers({m_player});
    if (m_server->clientCount() > 0) m_joined = true;
    if (!m_joined) {
        // Nobody to fight yet: the enemy waits, but not forever.
        m_waiting += elapsedSeconds;
        if (m_waiting >= m_joinTimeout) m_finished = true;
        return;
    }
    if (m_server->clientCount() == 0) {
        m_dropped = true;
        m_finished = true;
        return;
    }
    for (auto& guest : m_guests) {
        if (guest.claimed || guest.left) continue;
        guest.waited += elapsedSeconds;
        if (guest.waited >= GuestWaitSeconds) {
            guest.left = true;
            if (guest.role != Role::Spectator) m_scenario->resumeAi(guest.actor);
        }
    }
    takeOverWingman(elapsedSeconds);
    // The runner follows the world's updates and tells onCombatFinished when the fight is over.
    m_simulation->advance(elapsedSeconds);
}

void ConquestArena::onCombatFinished(const CombatResult&) {
    m_finished = true;
    m_linger = LingerSeconds;
}

void ConquestArena::forceResult(bool victory) {
    if (m_finished) return;
    m_forced = victory;
    m_finished = true;
    m_linger = 0;
}

void ConquestArena::abort() {
    if (m_finished) return;
    m_aborted = true;
    if (!neverJoined()) m_scenario->abort();
    m_finished = true;
    m_linger = 0;
}

bool ConquestArena::flagshipAlive() const {
    if (m_forced) return *m_forced;
    return !m_dropped && (neverJoined() || m_scenario->playerAlive());
}

bool ConquestArena::playerFlying() const {
    return neverJoined() || m_world->worldObject(m_flying) != nullptr;
}

std::optional<voxellancer::protocol::EntityId> ConquestArena::freeWingman() const {
    for (std::size_t i = 1; i < m_plan.fleet.size(); ++i) {
        const auto actor = m_scenario->wingman(i);
        if (!actor || *actor == m_flying) continue;
        const bool taken = std::any_of(m_guests.begin(), m_guests.end(), [&](const Guest& guest) {
            return guest.role == Role::Wingman && !guest.left && guest.actor == *actor;
        });
        if (!taken) return actor;
    }
    return std::nullopt;
}

void ConquestArena::takeOverWingman(float elapsedSeconds) {
    if (m_world->worldObject(m_flying)) {
        m_shipless = 0;
        return;
    }
    m_shipless += elapsedSeconds;
    if (m_shipless < TakeOverSeconds) return;
    if (const auto next = freeWingman(); next && m_server->reassignPlayer(m_flying, *next)) m_flying = *next;
}

float ConquestArena::nearestHostileDistance() const {
    float nearest = -1.0f;
    const auto* player = m_world->worldObject(m_player);
    if (!player) return nearest;
    for (Ship* ship : m_world->ships()) {
        const auto id = m_world->entityId(ship);
        if (!id || !m_scenario->isHostile(*id)) continue;
        const float distance = glm::distance(ship->position(), player->position());
        if (nearest < 0.0f || distance < nearest) nearest = distance;
    }
    return nearest;
}

bool ConquestArena::running() const {
    return m_joined && !m_finished && m_server->worldStarted();
}

std::optional<glm::vec3> ConquestArena::flagshipPosition() const {
    const auto* player = m_world->worldObject(m_flying);
    if (!player) return std::nullopt;
    return player->position();
}

bool ConquestArena::wingmanFree() const { return freeWingman().has_value(); }

std::optional<std::size_t> ConquestArena::addGuest(Role role, const Force& fleet) {
    if (!running()) return std::nullopt;
    Guest guest{role, m_player};
    if (role == Role::Wingman) {
        const auto chosen = freeWingman();
        if (!chosen) return std::nullopt;
        guest.actor = *chosen;
    } else if (role == Role::Fleet) {
        if (fleet.ships.empty()) return std::nullopt;
        guest.fleet = m_scenario->addFleet(fleet.ships, fleet.ai);
        guest.actor = m_scenario->groupActors(guest.fleet).front();
    }
    m_guests.push_back(guest);
    return m_guests.size() - 1;
}

std::size_t ConquestArena::pendingGuests() const {
    return static_cast<std::size_t>(std::count_if(m_guests.begin(), m_guests.end(),
        [](const Guest& guest) { return !guest.claimed && !guest.left; }));
}

bool ConquestArena::guestFlying(std::size_t guest) const {
    return guest < m_guests.size() && m_guests[guest].claimed && !guestGone(guest) &&
        m_world->worldObject(m_guests[guest].actor) != nullptr;
}

bool ConquestArena::guestGone(std::size_t guest) const {
    if (guest >= m_guests.size()) return true;
    const auto& entry = m_guests[guest];
    if (entry.role == Role::Spectator) return false;
    // Without their flagship the owner of a fleet watches the rest of it fight.
    return entry.left || (entry.role == Role::Wingman && entry.claimed && !m_world->worldObject(entry.actor));
}

FleetReport ConquestArena::guestReport(std::size_t guest) const {
    return guest < m_guests.size() ? m_scenario->report(m_guests[guest].fleet) : FleetReport();
}

unsigned ConquestArena::alliesSurvived() const {
    return neverJoined() ? m_scenario->alliesTotal() : m_scenario->alliesSurvived();
}

unsigned ConquestArena::hostilesRemaining() const {
    if (m_aborted || (m_forced && *m_forced)) return 0;
    return neverJoined() ? m_scenario->hostilesTotal() : m_scenario->hostilesRemaining();
}

}

#endif
