#include "conquestcombatscenario.h"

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
    // The roster hulls have several hundred voxels, so a 10 damage bolt barely scratched them and the
    // shields regenerated faster than the hull wore down; fights need hulls that give way.
    constexpr float HullDurability = 0.2f;

    // Room a ship needs around it (its shield bubble included) so a formation can spawn.
    float spacing(const conquest::OwnedShip& ship) {
        const std::string archetype = conquest::hullInfo(ship.hull).archetype;
        if (archetype == "Cruiser") return 170.0f;
        if (archetype == "Frigate") return 120.0f;
        if (archetype == "Corvette" || archetype == "Freighter" || archetype == "Miner") return 90.0f;
        return 60.0f;
    }

    // A V behind `z`: ships alternate left and right, each pair a little deeper than the last, and
    // every ship is kept clear of its neighbour by their spacings.
    std::vector<glm::vec3> formation(const std::vector<const conquest::OwnedShip*>& ships, float z, float step) {
        std::vector<glm::vec3> result;
        float reach[2] = {0.0f, 0.0f};
        for (std::size_t i = 0; i < ships.size(); ++i) {
            const float room = spacing(*ships[i]);
            if (i == 0) {
                reach[0] = reach[1] = room / 2;
                result.push_back({0.0f, 0.0f, z});
                continue;
            }
            const int side = i % 2;
            const float x = reach[side] + room / 2;
            reach[side] = x + room / 2;
            result.push_back({(side ? -1.0f : 1.0f) * x, 0.0f, z + step * float(i / 2)});
        }
        return result;
    }

    // Builds a ship of the given hull with the weapons and shield the player fitted.
    std::unique_ptr<Ship> buildOwned(World& world, const conquest::OwnedShip& owned, const char* name, glm::vec3 position) {
        std::unique_ptr<Ship> ship(WorldObjectBuilder(conquest::hullInfo(owned.hull).key, world).buildShip());
        auto& components = ship->components();
        const auto crew = conquest::crewOf(owned);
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
            std::shared_ptr<Weapon> weapon(WeaponBuilder(key).build());
            const auto g = owned.weaponGearAt(i);
            weapon->setGear(gear::power(g.mk) * crew.gunnery, static_cast<gear::Mod>(g.mod));
            weapon->setEnergyCost(weapon->energyCost() * gear::gunEnergy(g.mk));
            mounts[i]->setWeapon(weapon);
        }
        if (!components.shieldSlots().empty()) {
            auto shield = std::shared_ptr<Shield>(ShieldBuilder(catalogShield(owned.shield).key).build());
            const auto shieldMod = gear::shieldModifier(static_cast<gear::Mod>(owned.shieldGear.mod));
            const float shieldPower = gear::power(owned.shieldGear.mk);
            shield->setMaxHP(shield->maxHP() * shieldPower * shieldMod.capacity);
            shield->setRegeneration(shield->regeneration() * shieldPower * shieldMod.regeneration * crew.shield);
            shield->setRechargeDelay(shield->rechargeDelay() * shieldMod.delay);
            components.shieldSlots().front()->setShield(shield);
            shield->refill();   // a built shield starts empty
        }
        // Same finite weapon reserve as the other conquest ships, so the flight HUD shows an energy bar.
        const auto key = ship->info().definitionKey() + ".general.";
        const auto& tier = conquest::energyTier(owned.energy);
        const auto reactorMod = gear::reactorModifier(static_cast<gear::Mod>(owned.energyGear.mod));
        const float reactor = gear::power(owned.energyGear.mk);
        components.configureWeaponEnergy(
            Property<float>::get(key + "weaponEnergyCapacity", 100.0f) * tier.capacity * reactor * reactorMod.capacity,
            Property<float>::get(key + "weaponEnergyRegeneration", 40.0f) * tier.regeneration * reactor *
                reactorMod.regeneration * conquest::powerRatio(owned) * crew.energy,
            Property<float>::get(key + "weaponEnergyDelay", 0.0f));
        if (owned.launcher) {
            rockets::Bay bay(owned.launcher, std::max(rocketCapacity(owned), rocketsUsed(owned)));
            for (const auto& stack : owned.rocketStock) bay.add(stack.type, stack.count);
            components.rocketBay() = bay;
        }
        components.setReactorMod(static_cast<gear::Mod>(owned.energyGear.mod),
            static_cast<std::uint32_t>(owned.hull) * 2654435761u + static_cast<std::uint32_t>(position.x * 31.0f));
        const float condition = std::clamp(owned.condition, 0.01f, 1.0f);
        for (const auto& entry : ship->voxelMap())
            entry.second->scaleHP(HullDurability * (1.0f + 0.1f * (owned.grade - 1)) * condition);
        ship->info().setName(name);
        ship->transform().setPosition(position);
        return ship;
    }

    // The interceptor AI caps its speed by the weakest engine axis, which leaves single-engine hulls
    // crawling; fighters simply fly at the target.
    AiArchetype combatArchetype(const Ship& ship) {
        return ship.shipType() == ShipType::Cruiser ? AiArchetype::Cruiser : AiArchetype::Fighter;
    }

    std::unique_ptr<Ship> buildHostile(World& world, const conquest::OwnedShip& owned, glm::vec3 position) {
        auto ship = buildOwned(world, owned, "RAIDER", position);
        // Ships point along -Z; the enemy starts at -Z and has to face the player.
        ship->transform().setOrientation(glm::angleAxis(glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f)));
        return ship;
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
    m_fleetHandles.assign(m_plan.fleet.size(), Handle<WorldObject>());
    m_fleetHandles[0] = makeHandle<WorldObject>(player);
    player->character()->setFaction(factions.playerFaction());
    m_world->god().scheduleSpawn(player);
    m_world->god().spawn();
    m_player = player;
    player->info().setInvulnerable(m_plan.invulnerable);
    const auto playerId = m_world->entityId(player);
    if (!playerId) throw std::runtime_error("Could not spawn the conquest player ship.");
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_world->hasPresentation()) {
        m_world->player().setShip(player);
        m_world->player().setTarget(nullptr);
    }
#endif

    CombatSpec spec;
    // The fleets are in sight of each other from the start; without a range the enemy would only
    // react once it was hit.
    spec.engagementRange = EnemyDepth + 400.0f;
    const auto hostiles = hostilesTotal();
    std::vector<conquest::OwnedShip> hostileFits;
    for (unsigned i = 0; i < hostiles; ++i)
        hostileFits.push_back(m_plan.hostileShips.empty() ? conquest::newShip(conquest::hullByKey("scrapper"))
            : m_plan.hostileShips[i]);
    std::vector<const conquest::OwnedShip*> hostilePtrs;
    for (const auto& fit : hostileFits) hostilePtrs.push_back(&fit);
    const auto hostilePlaces = formation(hostilePtrs, -EnemyDepth, -60.0f);
    for (unsigned i = 0; i < hostiles; ++i) {
        CombatShip hostile;
        hostile.ship = buildHostile(*m_world, hostileFits[i], hostilePlaces[i]);
        hostile.archetype = combatArchetype(*hostile.ship);
        hostile.ship->character()->setFaction(factions.pirateFaction());
        spec.hostiles.push_back(std::move(hostile));
    }
    // The flagship sits at the origin; wingmen form up beside and behind it.
    std::vector<const conquest::OwnedShip*> allyPtrs;
    for (const auto& fit : m_plan.fleet) allyPtrs.push_back(&fit);
    const auto allyPlaces = formation(allyPtrs, 40.0f, 40.0f);
    for (unsigned i = 1; i < m_plan.fleet.size(); ++i) {
        CombatShip ally;
        ally.ship = buildOwned(*m_world, m_plan.fleet[i], "WINGMAN", allyPlaces[i]);
        m_fleetHandles[i] = makeHandle<WorldObject>(ally.ship.get());
        ally.archetype = combatArchetype(*ally.ship);
        ally.ship->character()->setFaction(factions.playerFaction());
        spec.allies.push_back(std::move(ally));
    }
    m_runner = std::make_unique<CombatRunner>(*m_world, std::vector<voxellancer::protocol::EntityId>{*playerId}, std::move(spec));
    m_runner->start();
}

std::vector<std::vector<rockets::Stack>> ConquestCombatScenario::rocketsLeft() const {
    std::vector<std::vector<rockets::Stack>> left;
    for (std::size_t i = 0; i < m_plan.fleet.size(); ++i) {
        const WorldObject* object = i < m_fleetHandles.size() ? m_fleetHandles[i].get() : nullptr;
        left.push_back(object ? object->components().rocketBay().stacks() : m_plan.fleet[i].rocketStock);
    }
    return left;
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

std::optional<voxellancer::protocol::EntityId> ConquestCombatScenario::wingman(std::size_t fleetIndex) const {
    if (fleetIndex == 0 || fleetIndex >= m_fleetHandles.size()) return std::nullopt;
    const WorldObject* object = m_fleetHandles[fleetIndex].get();
    return object ? m_world->entityId(object) : std::nullopt;
}

std::size_t ConquestCombatScenario::addFleet(const std::vector<conquest::OwnedShip>& fleet) {
    if (fleet.empty() || !m_runner) throw std::invalid_argument("A joining fleet needs ships and a running fight.");
    auto& factions = m_world->factionMatrix();
    // Beside and slightly behind the first fleet, further fleets farther out.
    const float side = (m_joined.size() % 2 ? -1.0f : 1.0f) * (300.0f + 200.0f * float(m_joined.size() / 2));
    const glm::vec3 anchor = (m_player ? m_player->position() : glm::vec3(0)) + glm::vec3(side, 0.0f, 120.0f);
    std::vector<const conquest::OwnedShip*> pointers;
    for (const auto& fit : fleet) pointers.push_back(&fit);
    const auto places = formation(pointers, 0.0f, 40.0f);
    std::vector<CombatShip> ships;
    Joined joined;
    joined.fleet = fleet;
    for (std::size_t i = 0; i < fleet.size(); ++i) {
        CombatShip entry;
        entry.ship = buildOwned(*m_world, fleet[i], i == 0 ? "ALLY" : "WINGMAN", anchor + places[i]);
        entry.archetype = combatArchetype(*entry.ship);
        entry.ship->character()->setFaction(factions.playerFaction());
        joined.handles.push_back(makeHandle<WorldObject>(entry.ship.get()));
        ships.push_back(std::move(entry));
    }
    joined.actors = m_runner->addReinforcements(std::move(ships));
    m_joined.push_back(std::move(joined));
    return m_joined.size() - 1;
}

void ConquestCombatScenario::addHostiles(const std::vector<conquest::OwnedShip>& ships) {
    if (ships.empty() || !m_runner) return;
    std::vector<const conquest::OwnedShip*> pointers;
    for (const auto& fit : ships) pointers.push_back(&fit);
    const float lateral = (m_arrivals++ % 2 ? -1.0f : 1.0f) * 250.0f;
    const auto places = formation(pointers, -(EnemyDepth + 500.0f), -60.0f);
    std::vector<CombatShip> entries;
    for (std::size_t i = 0; i < ships.size(); ++i) {
        CombatShip entry;
        entry.ship = buildHostile(*m_world, ships[i], places[i] + glm::vec3(lateral, 0.0f, 0.0f));
        entry.archetype = combatArchetype(*entry.ship);
        entry.ship->character()->setFaction(m_world->factionMatrix().pirateFaction());
        entries.push_back(std::move(entry));
    }
    m_runner->addHostileReinforcements(std::move(entries));
}

std::vector<voxellancer::protocol::EntityId> ConquestCombatScenario::fleetActors(std::size_t joined) const {
    return joined < m_joined.size() ? m_joined[joined].actors : std::vector<voxellancer::protocol::EntityId>();
}

std::vector<bool> ConquestCombatScenario::fleetAlive(std::size_t joined) const {
    std::vector<bool> alive;
    if (joined < m_joined.size())
        for (const auto& handle : m_joined[joined].handles) alive.push_back(handle.get() != nullptr);
    return alive;
}

std::vector<std::vector<rockets::Stack>> ConquestCombatScenario::fleetRockets(std::size_t joined) const {
    std::vector<std::vector<rockets::Stack>> left;
    if (joined >= m_joined.size()) return left;
    const auto& fleet = m_joined[joined];
    for (std::size_t i = 0; i < fleet.fleet.size(); ++i) {
        const WorldObject* object = fleet.handles[i].get();
        left.push_back(object ? object->components().rocketBay().stacks() : fleet.fleet[i].rocketStock);
    }
    return left;
}

void ConquestCombatScenario::resumeAi(voxellancer::protocol::EntityId actor) {
    if (m_runner) m_runner->resumeAi(actor);
}
