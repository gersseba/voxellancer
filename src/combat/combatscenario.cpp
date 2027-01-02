#include "combatscenario.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ai/character.h"
#include "ai/squad.h"
#include "ai/squadlogic.h"
#include "combat/fightseed.h"
#include "combat/shipbuilder.h"
#include "equipment/hardpoint.h"
#include "voxel/specialvoxels/crewvoxel.h"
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

CombatScenario::CombatScenario(World& world, CombatSetup setup):
    BaseScenario(world), m_setup(std::move(setup)) {}

CombatScenario::~CombatScenario() = default;

Ship* CombatScenario::ship(std::size_t index) {
    return index < m_ships.size() ? m_ships[index].get() : nullptr;
}

std::unique_ptr<Ship> CombatScenario::buildEntry(const CombatShipSetup& entry) {
    auto built = combat::buildShip(*m_world, entry.loadout, entry.name, entry.position);
    if (entry.yaw != 0.0f) built->transform().setOrientation(glm::angleAxis(entry.yaw, glm::vec3(0, 1, 0)));
    combat::manStations(*built, entry.ai.stations);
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
    combatShip.archetype = entry.ai.archetype.value_or(AiArchetype::Doctrine);
    combatShip.skill = entry.ai.skill;
    combatShip.stations = entry.ai.stations;
    combatShip.pilot = entry.ai.pilot;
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

void CombatScenario::jitter(std::vector<CombatShipSetup>& ships) {
    constexpr int Attempts = 8;
    for (std::size_t i = 0; i < ships.size(); ++i) {
        // Every ship uses its own stream, so adding one does not move the others.
        auto random = combat::streamGenerator(m_seed, combat::SeedStream::Placement, m_placed++);
        auto& ship = ships[i];
        if (ship.side == CombatSide::Player) continue;
        ship.yaw += combat::uniform(random, -m_setup.yawJitter, m_setup.yawJitter);
        for (int attempt = 0; attempt < Attempts; ++attempt) {
            const float angle = combat::uniform(random, 0.0f, glm::two_pi<float>());
            const float distance = m_setup.positionJitter * std::sqrt(combat::uniform(random, 0.0f, 1.0f));
            const glm::vec3 place = ship.position + distance * glm::vec3(std::cos(angle), 0.0f, std::sin(angle));
            const bool free = std::none_of(ships.begin(), ships.end(), [&](const CombatShipSetup& other) {
                if (&other == &ship) return false;
                // Ships that stand closer than their spacing by design may not come any closer.
                const float room = std::min((ship.loadout.spacing + other.loadout.spacing) * 0.45f,
                    glm::distance(ship.position, other.position));
                return glm::distance(place, other.position) < room;
            });
            if (!free) continue;
            ship.position = place;
            break;
        }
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
    m_seed = spec.seed = m_setup.seed ? *m_setup.seed : combat::newFightSeed();
    m_placed = 0;
    spec.engagementRange = m_setup.engagementRange;
    spec.friendlyStyle = m_setup.friendlyStyle;
    spec.hostileStyle = m_setup.hostileStyle;
    spec.failIfAllyLost = m_setup.failIfAllyLost;
    spec.timeLimitTicks = m_setup.timeLimitTicks;
    spec.coverLayout = m_setup.environment.cover.layout;
    spec.coverSeed = m_setup.environment.seed;
    spec.coverArena = m_setup.coverArena;
    spec.coverArena.density = m_setup.environment.cover.density;
    spec.coverArena.size = m_setup.environment.cover.size;

    auto ships = m_setup.ships;
    jitter(ships);
    for (std::size_t i = 0; i < ships.size(); ++i) {
        const auto& entry = ships[i];
        auto built = buildEntry(entry);
        const auto stations = built->components().stationBits();
        m_ships[i] = built->handle<Ship>();
        auto& group = m_groups[entry.side == CombatSide::Hostile ? 1 : 0];
        group.handles.push_back(makeHandle<WorldObject>(built.get()));
        group.startRockets.push_back(stockOf(entry));
        group.startStations.push_back(stations);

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
    jitter(ships);
    for (auto& entry : ships) {
        entry.side = side == CombatSide::Hostile ? CombatSide::Hostile : CombatSide::Ally;
        auto built = buildEntry(entry);
        group.handles.push_back(makeHandle<WorldObject>(built.get()));
        group.startRockets.push_back(stockOf(entry));
        group.startStations.push_back(built->components().stationBits());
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

std::vector<std::uint32_t> CombatScenario::groupStationsLost(std::size_t group) const {
    std::vector<std::uint32_t> lost;
    if (group >= m_groups.size()) return lost;
    const auto& entry = m_groups[group];
    for (std::size_t i = 0; i < entry.handles.size(); ++i) {
        const WorldObject* object = entry.handles[i].get();
        const auto left = object ? std::optional<std::uint32_t>(object->components().stationBits())
            : m_runner ? m_runner->stationsAtLoss(entry.actors[i]) : std::nullopt;
        lost.push_back(left ? entry.startStations[i] & ~*left : ~0u);
    }
    return lost;
}
