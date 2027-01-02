#include "conquestcombatscenario.h"

#include "combat/shipbuilder.h"
#include "conquestloadout.h"

#include <stdexcept>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <string>

#include "ai/character.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldcatalog.h"
#include "equipment/shieldslot.h"
#include "equipment/weapon.h"
#include "equipment/weaponcatalog.h"
#include "property/property.h"
#include "resource/shieldbuilder.h"
#include "resource/weaponbuilder.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/voxel.h"
#include "worldobject/worldobjectcomponents.h"
#include "ai/character.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "resource/worldobjectbuilder.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectinfo.h"

#ifndef VOXELLANCER_HEADLESS_SERVER
#include "player.h"
#include "voxeleffect/voxelparticleengine.h"
#endif

namespace {
    constexpr float EnemyDepth = 520.0f;
    // Cover stays this far from the lines the fleets start at.
    constexpr float CoverClearance = 100.0f;
    // No two starts are alike: how far the ships stand from their place in the formation.
    constexpr float StartJitter = 40.0f;
    const float StartYawJitter = glm::radians(10.0f);

    CombatAi aiAt(const std::vector<CombatAi>& list, std::size_t index, const conquest::OwnedShip& ship) {
        return index < list.size() ? list[index] : conquest::toAi(ship);
    }

    std::vector<float> spacings(const std::vector<conquest::OwnedShip>& fleet) {
        std::vector<float> out;
        for (const auto& ship : fleet) out.push_back(conquest::toLoadout(ship).spacing);
        return out;
    }

    // The campaign's fight as a generic combat: the player's fleet in a V beside the flagship, the
    // opposing fleet in a V at the far end of the arena facing it.
    CombatSetup makeSetup(const ConquestCombatScenario::Plan& plan) {
        if (plan.fleet.empty()) throw std::invalid_argument("A conquest combat needs a fleet.");
        CombatSetup setup;
        setup.seed = plan.seed;
        setup.positionJitter = StartJitter;
        setup.yawJitter = StartYawJitter;
        setup.friendlyStyle = plan.friendlyStyle;
        setup.hostileStyle = plan.hostileStyle;
        // The fleets are in sight of each other from the start; without a range the enemy would only
        // react once it was hit.
        setup.engagementRange = plan.engagementRange > 0 ? plan.engagementRange : EnemyDepth + 400.0f;

        const auto allyPlaces = combat::formation(spacings(plan.fleet), 40.0f, 40.0f);
        for (std::size_t i = 0; i < plan.fleet.size(); ++i) {
            CombatShipSetup ship;
            ship.loadout = conquest::toLoadout(plan.fleet[i]);
            ship.name = i == 0 ? "Flagship" : "WINGMAN";
            ship.side = i == 0 ? CombatSide::Player : CombatSide::Ally;
            // The flagship sits at the origin; wingmen form up beside and behind it.
            ship.position = i == 0 ? glm::vec3(0.0f) : allyPlaces[i];
            ship.invulnerable = i == 0 && plan.invulnerable;
            ship.ai = aiAt(plan.fleetAi, i, plan.fleet[i]);
            setup.ships.push_back(std::move(ship));
        }

        const std::size_t hostiles = plan.hostileShips.empty() ? plan.hostiles : plan.hostileShips.size();
        std::vector<conquest::OwnedShip> hostileFits;
        for (std::size_t i = 0; i < hostiles; ++i)
            hostileFits.push_back(plan.hostileShips.empty() ? conquest::newShip(conquest::hullByKey("scrapper"))
                : plan.hostileShips[i]);
        const auto hostilePlaces = combat::formation(spacings(hostileFits), -EnemyDepth, -60.0f);
        for (std::size_t i = 0; i < hostiles; ++i) {
            CombatShipSetup ship;
            ship.loadout = conquest::toLoadout(hostileFits[i]);
            ship.name = "RAIDER";
            ship.side = CombatSide::Hostile;
            ship.position = hostilePlaces[i];
            ship.yaw = glm::pi<float>();
            ship.ai = aiAt(plan.hostileAi, i, hostileFits[i]);
            setup.ships.push_back(std::move(ship));
        }
        setup.coverLayout = plan.cover;
        setup.coverSeed = plan.coverSeed;
        setup.coverArena.nearZ = -CoverClearance;
        setup.coverArena.farZ = -EnemyDepth + CoverClearance;
        setup.coverArena.halfWidth = 420.0f;
        setup.coverArena.halfHeight = 70.0f;
        for (const auto& ship : setup.ships)
            setup.coverArena.keepOut.push_back({ship.position, ship.loadout.spacing * 0.5f + StartJitter});
        return setup;
    }
}

ConquestCombatScenario::ConquestCombatScenario(World& world, Plan plan):
    CombatScenario(world, makeSetup(plan)), m_plan(withoutCrews(std::move(plan))) {}

ConquestCombatScenario::Plan ConquestCombatScenario::withoutCrews(Plan plan) {
    conquest::reduceToAi(plan.fleet, plan.fleetAi);
    conquest::reduceToAi(plan.hostileShips, plan.hostileAi);
    return plan;
}

ConquestCombatScenario::Plan ConquestCombatScenario::skirmish() {
    Plan plan;
    plan.fleet = {conquest::newShip(conquest::hullByKey("swift")), conquest::newShip(conquest::hullByKey("swift")),
        conquest::newShip(conquest::hullByKey("swift")), conquest::newShip(conquest::hullByKey("swift"))};
    plan.hostiles = 6;
    return plan;
}

ConquestCombatScenario::Plan ConquestCombatScenario::practice() {
    Plan plan;
    plan.fleet = {conquest::newShip(conquest::hullByKey("swift"))};
    plan.hostileShips = {conquest::newShip(conquest::hullByKey("capital")),
        conquest::newShip(conquest::hullByKey("dreadnought"))};
    plan.engagementRange = 1.0f;
    return plan;
}

bool ConquestCombatScenario::playerAlive() const {
    return m_runner && !m_runner->result().players.empty() && m_runner->result().players.front().alive;
}

unsigned ConquestCombatScenario::alliesSurvived() const {
    return m_runner ? static_cast<unsigned>(m_runner->result().alliesSurvived) : 0;
}

void ConquestCombatScenario::abort() {
    if (m_runner) m_runner->abort();
}

unsigned ConquestCombatScenario::hostilesRemaining() const {
    // An ended fight hands the rest of the enemy party to the campaign as defeated.
    if (m_runner && m_runner->result().outcome == CombatOutcome::Aborted) return 0;
    return m_runner ? static_cast<unsigned>(m_runner->result().hostilesRemaining()) : 0;
}

std::optional<voxellancer::protocol::EntityId> ConquestCombatScenario::wingman(std::size_t fleetIndex) const {
    return fleetIndex == 0 ? std::nullopt : groupMember(0, fleetIndex);
}

bool ConquestCombatScenario::keepPlayerFlying(float elapsedSeconds) {
#ifndef VOXELLANCER_HEADLESS_SERVER
    constexpr float TakeOverSeconds = 2.0f;
    auto& player = m_world->player();
    if (player.ship()) {
        m_shipless = 0;
        return true;
    }
    m_shipless += elapsedSeconds;
    if (m_shipless < TakeOverSeconds) return false;
    for (std::size_t i = 1; i < m_plan.fleet.size(); ++i) {
        const auto id = wingman(i);
        auto* ship = id ? dynamic_cast<Ship*>(m_world->worldObject(*id)) : nullptr;
        if (!ship) continue;
        ship->character()->setTask(nullptr);
        player.setShip(ship);
        return true;
    }
#else
    (void)elapsedSeconds;
#endif
    return false;
}

std::size_t ConquestCombatScenario::addFleet(const std::vector<conquest::OwnedShip>& fleet,
        const std::vector<CombatAi>& ai) {
    if (fleet.empty() || !m_runner) throw std::invalid_argument("A joining fleet needs ships and a running fight.");
    // Beside and slightly behind the first fleet, further fleets farther out.
    const std::size_t joined = groupCount() - 2;
    const float side = (joined % 2 ? -1.0f : 1.0f) * (300.0f + 200.0f * float(joined / 2));
    const glm::vec3 anchor = (m_player ? m_player->position() : glm::vec3(0)) + glm::vec3(side, 0.0f, 120.0f);
    const auto places = combat::formation(spacings(fleet), 0.0f, 40.0f);
    std::vector<CombatShipSetup> ships;
    for (std::size_t i = 0; i < fleet.size(); ++i) {
        CombatShipSetup entry;
        entry.loadout = conquest::toLoadout(fleet[i]);
        entry.name = i == 0 ? "ALLY" : "WINGMAN";
        entry.side = CombatSide::Ally;
        entry.position = anchor + places[i];
        entry.ai = aiAt(ai, i, fleet[i]);
        ships.push_back(std::move(entry));
    }
    return addGroup(CombatSide::Ally, std::move(ships));
}

void ConquestCombatScenario::addHostiles(const std::vector<conquest::OwnedShip>& ships, const std::vector<CombatAi>& ai) {
    if (ships.empty() || !m_runner) return;
    const float lateral = (m_arrivals++ % 2 ? -1.0f : 1.0f) * 250.0f;
    const auto places = combat::formation(spacings(ships), -(EnemyDepth + 500.0f), -60.0f);
    std::vector<CombatShipSetup> entries;
    for (std::size_t i = 0; i < ships.size(); ++i) {
        CombatShipSetup entry;
        entry.loadout = conquest::toLoadout(ships[i]);
        entry.name = "RAIDER";
        entry.side = CombatSide::Hostile;
        entry.position = places[i] + glm::vec3(lateral, 0.0f, 0.0f);
        entry.yaw = glm::pi<float>();
        entry.ai = aiAt(ai, i, ships[i]);
        entries.push_back(std::move(entry));
    }
    addGroup(CombatSide::Hostile, std::move(entries));
}

void ConquestCombatScenario::resumeAi(voxellancer::protocol::EntityId actor) {
    if (m_runner) m_runner->resumeAi(actor);
}
