#ifndef __EMSCRIPTEN__

#include "conquestarena.h"

#include <stdexcept>

#include "campaign/campaign.h"
#include "property/property.h"
#include "server/tcpserver.h"
#include "simulation/simulationsession.h"
#include "world/world.h"

namespace conquest {

namespace {
    constexpr float LingerSeconds = 2.0f;
    constexpr float InterestRadius = 1500.0f;

    // Only tells the server which ships are enemies, so the client can mark and lead them.
    class FightCampaign : public Campaign {
    public:
        explicit FightCampaign(const ConquestCombatScenario& scenario): m_scenario(scenario) {}
        void update() override {}
        bool contains(EntityId) const override { return false; }
        void removePlayer(EntityId) override {}
        bool combatActive() const override { return true; }
        EntityId controlledActor(EntityId player) const override { return player; }
        EntityId viewActor(EntityId player) const override { return player; }
        bool isHostile(EntityId actor) const override { return m_scenario.isHostile(actor); }
        bool handleAction(EntityId, const std::uint8_t*, std::size_t, std::vector<EntityId>&) override { return false; }
        std::vector<std::uint8_t> statusPacket(EntityId) const override { return {}; }
    private:
        const ConquestCombatScenario& m_scenario;
    };
}

ConquestArena::ConquestArena(ConquestCombatScenario::Plan plan, float joinTimeoutSeconds):
    m_plan(std::move(plan)), m_joinTimeout(joinTimeoutSeconds) {
    World::reset(false);
    m_world = World::instance(World::Mode::Server);
    m_world->setShieldShape(Property<std::string>("gameplay.shieldShape", "SPHERE").get());
    m_simulation = std::make_unique<SimulationSession>(*m_world);
    m_scenario = std::make_unique<ConquestCombatScenario>(*m_world, m_plan);
    m_scenario->load();
    const auto player = m_world->entityId(m_scenario->playerShip());
    if (!player) throw std::runtime_error("The conquest flagship has no entity.");
    m_player = *player;
    // A one-player lobby: the client shows its world only after the server announces that it started.
    m_server = std::make_unique<TcpServer>(*m_world, *m_simulation, 0, InterestRadius, player, 1);
    m_server->enableCampaign(std::make_unique<FightCampaign>(*m_scenario));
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
    m_simulation->advance(elapsedSeconds);
    m_scenario->update();
    if (m_scenario->finished()) {
        m_finished = true;
        m_linger = LingerSeconds;
    }
}

void ConquestArena::forceResult(bool victory) {
    if (m_finished) return;
    m_forced = victory;
    m_finished = true;
    m_linger = 0;
}

bool ConquestArena::flagshipAlive() const {
    if (m_forced) return *m_forced;
    return !m_dropped && (neverJoined() || m_scenario->playerAlive());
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

unsigned ConquestArena::alliesSurvived() const {
    return neverJoined() ? m_scenario->alliesTotal() : m_scenario->alliesSurvived();
}

unsigned ConquestArena::hostilesRemaining() const {
    if (m_forced && *m_forced) return 0;
    return neverJoined() ? m_scenario->hostilesTotal() : m_scenario->hostilesRemaining();
}

}

#endif
