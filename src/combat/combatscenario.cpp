#include "combatscenario.h"

#include <map>
#include <stdexcept>
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ai/character.h"
#include "ai/squad.h"
#include "ai/squadlogic.h"
#include "combat/shipbuilder.h"
#include "equipment/hardpoint.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobjectinfo.h"

#ifndef VOXELLANCER_HEADLESS_SERVER
#include "player.h"
#include "voxeleffect/voxelparticleengine.h"
#endif

// The interceptor AI caps its speed by the weakest engine axis, which leaves single-engine hulls
// crawling; fighters simply fly at the target.
AiArchetype CombatScenario::defaultArchetype(const Ship& ship) {
    return ship.shipType() == ShipType::Cruiser ? AiArchetype::Cruiser : AiArchetype::Fighter;
}

CombatScenario::CombatScenario(World& world, CombatSetup setup):
    BaseScenario(world), m_setup(std::move(setup)) {}

CombatScenario::~CombatScenario() = default;

Ship* CombatScenario::ship(std::size_t index) {
    return index < m_ships.size() ? m_ships[index].get() : nullptr;
}

std::unique_ptr<Ship> CombatScenario::buildEntry(const CombatShipSetup& entry) {
    auto built = combat::buildShip(*m_world, entry.loadout, entry.name, entry.position);
    if (entry.yaw != 0.0f) built->transform().setOrientation(glm::angleAxis(entry.yaw, glm::vec3(0, 1, 0)));
    built->info().setInvulnerable(entry.invulnerable);
    if (entry.tracked) {
        built->info().setShowOnHud(*entry.tracked);
        built->info().setCanLockOn(*entry.tracked);
    }
    if (entry.unarmed)
        for (const auto& mount : built->components().hardpoints()) mount->setWeapon(nullptr);
    if (entry.unlimitedEnergy) built->components().configureWeaponEnergy(0, 0, 0);
    if (entry.squad >= 0) {
        auto& squad = m_squads[{static_cast<int>(entry.side), entry.squad}];
        if (!squad) squad = std::make_shared<Squad>();
        built->squadLogic()->joinSquad(squad);
    }
    auto& factions = m_world->factionMatrix();
    built->character()->setFaction(entry.side != CombatSide::Hostile ? factions.playerFaction() : factions.pirateFaction());
    return built;
}

CombatShip CombatScenario::aiEntry(const CombatShipSetup& entry, std::unique_ptr<Ship> ship) {
    CombatShip combatShip;
    combatShip.archetype = entry.ai.archetype.value_or(defaultArchetype(*ship));
    combatShip.skill = entry.ai.skill;
    combatShip.engagementRange = entry.ai.engagementRange;
    combatShip.passive = entry.ai.passive;
    combatShip.ship = std::move(ship);
    return combatShip;
}

namespace {
    std::vector<rockets::Stack> stockOf(const CombatShipSetup& entry) {
        return entry.loadout.rocketBay ? entry.loadout.rocketBay->stacks() : std::vector<rockets::Stack>();
    }
}

void CombatScenario::populateWorld() {
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_world->hasPresentation()) m_world->particleEngine().clear();
#endif
    auto& factions = m_world->factionMatrix();
    factions.getRelationToPlayer(factions.pirateFaction()).setFriendliness(-100);

    m_ships.assign(m_setup.ships.size(), Handle<Ship>());
    m_groups.assign(2, Group());
    m_squads.clear();
    m_player = nullptr;
    std::vector<voxellancer::protocol::EntityId> players;
    CombatSpec spec;
    spec.engagementRange = m_setup.engagementRange;
    spec.failIfAllyLost = m_setup.failIfAllyLost;
    spec.timeLimitTicks = m_setup.timeLimitTicks;
    spec.coverLayout = m_setup.coverLayout;
    spec.coverSeed = m_setup.coverSeed;
    spec.coverArena = m_setup.coverArena;

    for (std::size_t i = 0; i < m_setup.ships.size(); ++i) {
        const auto& entry = m_setup.ships[i];
        auto built = buildEntry(entry);
        m_ships[i] = built->handle<Ship>();
        auto& group = m_groups[entry.side == CombatSide::Hostile ? 1 : 0];
        group.handles.push_back(makeHandle<WorldObject>(built.get()));
        group.startRockets.push_back(stockOf(entry));

        if (entry.side == CombatSide::Player && !m_player) {
            // The player's ship is in the world before the runner starts.
            m_player = built.release();
            m_world->god().scheduleSpawn(m_player);
            m_world->god().spawn();
            const auto id = m_world->entityId(m_player);
            if (!id) throw std::runtime_error("Could not spawn the combat player ship.");
            players.push_back(*id);
#ifndef VOXELLANCER_HEADLESS_SERVER
            if (m_world->hasPresentation()) {
                m_world->player().setShip(m_player);
                m_world->player().setTarget(nullptr);
            }
#endif
            continue;
        }
        (entry.side == CombatSide::Hostile ? spec.hostiles : spec.allies).push_back(aiEntry(entry, std::move(built)));
    }
    m_runner = std::make_unique<CombatRunner>(*m_world, std::move(players), std::move(spec));
    for (auto* listener : m_listeners) m_runner->addListener(listener);
    m_runner->start();
    for (auto& group : m_groups)
        for (const auto& handle : group.handles) {
            const auto id = m_world->entityId(handle.get());
            if (id) group.actors.push_back(*id);
        }
}

void CombatScenario::addListener(CombatListener* listener) {
    m_listeners.push_back(listener);
    if (m_runner) m_runner->addListener(listener);
}

std::size_t CombatScenario::addGroup(CombatSide side, std::vector<CombatShipSetup> ships) {
    if (ships.empty() || !m_runner) throw std::invalid_argument("A joining group needs ships and a running fight.");
    Group group;
    std::vector<CombatShip> entries;
    for (auto& entry : ships) {
        entry.side = side == CombatSide::Hostile ? CombatSide::Hostile : CombatSide::Ally;
        auto built = buildEntry(entry);
        group.handles.push_back(makeHandle<WorldObject>(built.get()));
        group.startRockets.push_back(stockOf(entry));
        entries.push_back(aiEntry(entry, std::move(built)));
    }
    group.actors = side == CombatSide::Hostile ? m_runner->addHostileReinforcements(std::move(entries))
                                               : m_runner->addReinforcements(std::move(entries));
    m_groups.push_back(std::move(group));
    return m_groups.size() - 1;
}

std::optional<voxellancer::protocol::EntityId> CombatScenario::groupMember(std::size_t group, std::size_t index) const {
    if (group >= m_groups.size() || index >= m_groups[group].handles.size()) return std::nullopt;
    const WorldObject* object = m_groups[group].handles[index].get();
    return object ? m_world->entityId(object) : std::nullopt;
}

std::vector<voxellancer::protocol::EntityId> CombatScenario::groupActors(std::size_t group) const {
    return group < m_groups.size() ? m_groups[group].actors : std::vector<voxellancer::protocol::EntityId>();
}

std::vector<bool> CombatScenario::groupAlive(std::size_t group) const {
    std::vector<bool> alive;
    if (group < m_groups.size())
        for (const auto& handle : m_groups[group].handles) alive.push_back(handle.get() != nullptr);
    return alive;
}

std::vector<std::vector<rockets::Stack>> CombatScenario::groupRockets(std::size_t group) const {
    std::vector<std::vector<rockets::Stack>> left;
    if (group >= m_groups.size()) return left;
    const auto& entry = m_groups[group];
    for (std::size_t i = 0; i < entry.handles.size(); ++i) {
        const WorldObject* object = entry.handles[i].get();
        left.push_back(object ? object->components().rocketBay().stacks() : entry.startRockets[i]);
    }
    return left;
}
