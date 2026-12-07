#include "conquestcombatscenario.h"

#include <stdexcept>

#include <glm/glm.hpp>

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

    // Builds a ship of the given hull with the weapons and shield the player fitted.
    std::unique_ptr<Ship> buildOwned(World& world, const conquest::OwnedShip& owned, const char* name, glm::vec3 position) {
        std::unique_ptr<Ship> ship(WorldObjectBuilder(conquest::hullInfo(owned.hull).key, world).buildShip());
        auto& components = ship->components();
        std::vector<std::shared_ptr<Hardpoint>> mounts(components.hardpoints().begin(), components.hardpoints().end());
        std::sort(mounts.begin(), mounts.end(), [](const auto& a, const auto& b) {
            const auto x = a->voxel()->cell(), y = b->voxel()->cell();
            return x.x != y.x ? x.x < y.x : x.y != y.y ? x.y < y.y : x.z < y.z;
        });
        for (std::size_t i = 0; i < mounts.size() && i < owned.weapons.size(); ++i) {
            if (!owned.weapons[i]) {
                mounts[i]->setWeapon(nullptr);
                continue;
            }
            const auto& key = catalogWeapon(owned.weapons[i]).key;
            mounts[i]->setMountable(key, true);
            mounts[i]->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder(key).build()));
        }
        if (!components.shieldSlots().empty())
            components.shieldSlots().front()->setShield(std::shared_ptr<Shield>(
                ShieldBuilder(catalogShield(owned.shield).key).build()));
        // Same finite weapon reserve as contract ships, so the flight HUD shows an energy bar.
        const auto key = ship->info().definitionKey() + ".general.";
        components.configureWeaponEnergy(Property<float>::get(key + "weaponEnergyCapacity", 100.0f),
            Property<float>::get(key + "weaponEnergyRegeneration", 40.0f),
            Property<float>::get(key + "weaponEnergyDelay", 0.0f));
        ship->info().setName(name);
        ship->transform().setPosition(position);
        return ship;
    }

    std::unique_ptr<Ship> buildHostile(World& world, glm::vec3 position) {
        return buildOwned(world, conquest::newShip(0), "RAIDER", position);
    }
}

ConquestCombatScenario::ConquestCombatScenario(World& world, Plan plan):
    BaseScenario(world), m_plan(plan) {}

void ConquestCombatScenario::populateWorld() {
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_world->hasPresentation()) m_world->particleEngine().clear();
#endif
    auto& factions = m_world->factionMatrix();
    factions.getRelationToPlayer(factions.pirateFaction()).setFriendliness(-100);

    if (m_plan.fleet.empty()) throw std::invalid_argument("A conquest combat needs a fleet.");
    auto flagship = buildOwned(*m_world, m_plan.fleet.front(), "Flagship", glm::vec3(0));
    Ship* player = flagship.release();
    player->character()->setFaction(factions.playerFaction());
    m_world->god().scheduleSpawn(player);
    m_world->god().spawn();
    m_player = player;
    const auto playerId = m_world->entityId(player);
    if (!playerId) throw std::runtime_error("Could not spawn the conquest player ship.");
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_world->hasPresentation()) {
        m_world->player().setShip(player);
        m_world->player().setTarget(nullptr);
    }
#endif

    CombatSpec spec;
    for (unsigned i = 0; i < m_plan.hostiles; ++i) {
        CombatShip hostile;
        hostile.ship = buildHostile(*m_world,
            {(i % 2 ? -1.0f : 1.0f) * 60.0f * ((i + 1) / 2), 0.0f, -EnemyDepth - 60.0f * (i / 2)});
        hostile.ship->character()->setFaction(factions.pirateFaction());
        spec.hostiles.push_back(std::move(hostile));
    }
    for (unsigned i = 1; i < m_plan.fleet.size(); ++i) {
        CombatShip ally;
        ally.ship = buildOwned(*m_world, m_plan.fleet[i], "WINGMAN",
            {(i % 2 ? 1.0f : -1.0f) * 70.0f * ((i + 1) / 2), 0.0f, 40.0f});
        if (ally.ship->shipType() == ShipType::Cruiser) ally.archetype = AiArchetype::Cruiser;
        ally.ship->character()->setFaction(factions.playerFaction());
        spec.allies.push_back(std::move(ally));
    }
    m_runner = std::make_unique<CombatRunner>(*m_world, std::vector<voxellancer::protocol::EntityId>{*playerId}, std::move(spec));
    m_runner->start();
}

void ConquestCombatScenario::update() {
    if (m_runner && !m_runner->finished()) m_runner->update();
}

bool ConquestCombatScenario::playerAlive() const {
    return m_runner && !m_runner->result().players.empty() && m_runner->result().players.front().alive;
}

unsigned ConquestCombatScenario::alliesSurvived() const {
    return m_runner ? static_cast<unsigned>(m_runner->result().alliesSurvived) : 0;
}

unsigned ConquestCombatScenario::hostilesRemaining() const {
    return m_runner ? static_cast<unsigned>(m_runner->result().hostilesRemaining()) : 0;
}
