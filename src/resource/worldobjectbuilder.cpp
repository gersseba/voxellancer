#include "worldobjectbuilder.h"
#include "world/world.h"

#include <cassert>
#include <algorithm>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#include <glow/logging.h>

#include "property/property.h"
#include "utils/def_filesystem.h"

#include "equipment/engine.h"
#include "equipment/engineslot.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapon.h"

#include "equipment/weapons/bullet.h"
#include "equipment/weapons/rocket.h"
#include "equipment/weapons/splitrocket.h"

#include "worldobject/worldobjectinfo.h"
#include "worldobject/ship.h"
#include "worldobject/worldobject.h"

#include "clustercache.h"
#include "enginebuilder.h"
#include "shieldbuilder.h"
#include "weaponbuilder.h"
#include "worldobject/worldobjectcomponents.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/specialvoxels/engineslotvoxel.h"

namespace {
    // The engine a slot starts with: its first mountable, or the basic engine for a slot without restrictions.
    // Slots without restrictions start with this basic kit; a game mode refits the ship to its own loadout.
    constexpr const char* StarterWeapon = "pulselaser";
    constexpr const char* StarterShield = "thinshield";

    std::string defaultEngine(const EngineSlot& slot) {
        const auto engines = slot.mountables();
        return !engines.empty() ? engines.front() : slot.unrestricted() ? "enginemk1" : "";
    }
}


WorldObjectBuilder::WorldObjectBuilder(const std::string& name):
    m_name(name)
{
}

WorldObjectBuilder::WorldObjectBuilder(const std::string& name, World& world):
    m_name(name),
    m_world(&world)
{
}

WorldObject* WorldObjectBuilder::build() {
    std::string type = Property<std::string>(m_name + ".general.type");

    if(type == "bullet") {
        return buildBullet();
    } else if (type == "rocket") {
        return buildRocket();
    } else if(type == "ship") {
        return buildShip();
    } else if(type == "other") {
        return buildWorldObject();
    } else {
        glow::fatal("Unknown WorldObject-Type '%;'", type);
        assert(0); // Never to be reached
        return nullptr;
    }
}

Bullet* WorldObjectBuilder::buildBullet() {
    Bullet* bullet = makeWorldObject<Bullet>();

    bullet->setEmissiveness(Property<float>(m_name + ".general.emissiveness", 0.0f));
    bullet->setLifetime(Property<float>(m_name + ".general.lifetime"));
    bullet->profile = WeaponProfile::load(m_name);
    bullet->setHitSound(SoundProperties::fromProperties(m_name + ".hitsound"));

    return bullet;
}

Rocket* WorldObjectBuilder::buildRocket() {
    if (m_world == nullptr) {
        throw std::logic_error("Building a rocket requires an explicit world.");
    }

    std::string subtype = Property<std::string>(m_name + ".general.subtype", "");
    Rocket* rocket;
    if (subtype == "split") {
        SplitRocket* splitRocket = makeWorldObject<SplitRocket>(*m_world);

        splitRocket->setChildrenCount(Property<int>(m_name + ".special.childrenCount"));
        splitRocket->setChildrenType(Property<std::string>(m_name + ".special.childrenType"));
        splitRocket->setChildrenSpeedBoost(Property<float>(m_name + ".special.childrenSpeedBoost", 0.0f));
        splitRocket->setChildrenSpeedBoostRandomization(Property<float>(m_name + ".special.childrenSpeedBoostRandomization", 0.0f));
        splitRocket->setSplitDistance(Property<float>(m_name + ".special.splitDistance"));
        splitRocket->setSplitDirectionTolerance(Property<float>(m_name + ".special.splitDirectionTolerance"));
        splitRocket->setSplitAngle(Property<float>(m_name + ".special.splitAngle"));
        splitRocket->setSplitAngleRandomization(Property<float>(m_name + ".special.splitAngleRandomization", 0.0f));
        splitRocket->setMinFlytimeBeforeSplit(Property<float>(m_name + ".special.minFlytimeBeforeSplit"));

        rocket = splitRocket;
    } else {
        rocket = makeWorldObject<Rocket>(*m_world);
    }

    rocket->setLifetime(Property<float>(m_name + ".general.lifetime"));
    rocket->setHitSound(SoundProperties::fromProperties(m_name + ".explosionsound"));
    return rocket;
}

Ship* WorldObjectBuilder::buildShip() {
    if (m_world == nullptr) {
        throw std::logic_error("Building a ship requires an explicit world.");
    }
    // The flight AI follows the archetype: fighters, heavy fighters and bombers fly as fighters, everything
    // else as a cruiser.
    const std::string archetypeName = archetype(m_name);
    ShipType parsedShipType;
    if (archetypeName == "Fighter" || archetypeName == "HeavyFighter" || archetypeName == "Bomber") {
        parsedShipType = ShipType::Fighter;
    } else if (!archetypeName.empty()) {
        parsedShipType = ShipType::Cruiser;
    } else {
        throw std::invalid_argument("Ship '" + m_name + "' needs a general.archetype.");
    }
    const std::string shieldType = Property<std::string>(
        m_name + ".general.shield_type");
    ShieldType parsedShieldType;
    if (shieldType == "HULL") {
        parsedShieldType = ShieldType::Hull;
    } else if (shieldType == "SPHERE") {
        parsedShieldType = ShieldType::Sphere;
    } else if (shieldType == "NONE") {
        parsedShieldType = ShieldType::None;
    } else {
        throw std::invalid_argument(
            "Unknown shield_type '" + shieldType + "' for ship '" + m_name + "'.");
    }
    Ship* ship = makeWorldObject<Ship>(*m_world);
    ship->setShipType(parsedShipType);
    ship->setShieldType(parsedShieldType == ShieldType::None ? ShieldType::None : m_world->shieldShape());
    ship->components().configureWeaponEnergy(
        Property<float>(m_name + ".general.weaponEnergyCapacity", 0),
        Property<float>(m_name + ".general.weaponEnergyRegeneration", 0),
        Property<float>(m_name + ".general.weaponEnergyDelay", 0));
    if (ship->crucialVoxel() == nullptr) {
        glow::warning("WorldObjectBuilder: ship %; has no crucial voxel", m_name);
    }
    if (ship->cockpitVoxels().empty()) {
        glow::warning("WorldObjectBuilder: ship %; has no cockpit voxel(s)", m_name);
    }
    return ship;
}

WorldObject* WorldObjectBuilder::buildWorldObject() {
    WorldObject* worldObject = makeWorldObject<WorldObject>();
    return worldObject;
}

void WorldObjectBuilder::restoreMissingVoxels(WorldObject& object) {
    auto& components = object.components();
    std::vector<glm::ivec3> engines;
    for (const auto& slot : components.engineSlots()) engines.push_back(slot->voxel()->cell());
    ClusterCache::instance()->fillObject(&object, clusterPath(m_name), true);
    setupHardpoints(components);
    setupEngineSlots(components);
    for (const auto& slot : components.engineSlots()) {
        if (std::find(engines.begin(), engines.end(), slot->voxel()->cell()) == engines.end() &&
            !defaultEngine(*slot).empty())
            slot->setEngine(std::shared_ptr<Engine>(EngineBuilder(defaultEngine(*slot)).build()));
    }
    components.restoreGeneratorCapacity();
}

template<typename T, typename... Args>
T* WorldObjectBuilder::makeWorldObject(Args&&... args) {
    static_assert(std::is_base_of<WorldObject, T>::value, "T needs to be derived from WorldObject");

    T* object = new T(std::forward<Args>(args)...);
    WorldObject* worldObject = object;
    if (m_world != nullptr) {
        worldObject->setWorld(*m_world);
    }

    worldObject->info().setName(m_name);
    worldObject->info().setDefinitionKey(m_name);

    setupVoxelCluster(worldObject);
    setupComponents(worldObject->components());

    std::string collisionFieldOfDamageProperty = m_name + ".general.collisionFieldOfDamage";
    if (Property<std::string>(collisionFieldOfDamageProperty, "").get() == "inf") {
        worldObject->setCollisionFieldOfDamage(std::numeric_limits<float>::max());
    } else {
        worldObject->setCollisionFieldOfDamage(Property<float>(collisionFieldOfDamageProperty, glm::pi<float>() * 2));
    }

    equipSomehow(worldObject);
    return object;
}

void WorldObjectBuilder::setupVoxelCluster(WorldObject* worldObject) {
    Property<float> scale(m_name + ".general.scale", 1.0f);
    worldObject->transform().setScale(scale);

    ClusterCache::instance()->fillObject(worldObject, clusterPath(m_name));
}

std::string WorldObjectBuilder::clusterPath(const std::string& definition) {
    const std::string file = Property<std::string>::get(definition + ".general.voxelcluster");
    const std::string shipFile = "data/worldobjects/ships/" + definition + "/" + file;
    return filesystem::exists(shipFile) ? shipFile : "data/voxelcluster/" + file;
}

std::string WorldObjectBuilder::faction(const std::string& definition) {
    return Property<std::string>::get(definition + ".general.faction", "legacy");
}

std::string WorldObjectBuilder::archetype(const std::string& definition) {
    return Property<std::string>::get(definition + ".general.archetype", "");
}

void WorldObjectBuilder::setupComponents(WorldObjectComponents& components) {
    setupHardpoints(components);
    setupEngineSlots(components);
    setupShieldSlots(components);
}

void WorldObjectBuilder::setupHardpoints(WorldObjectComponents& components) {
    for (std::shared_ptr<Hardpoint> hardpoint : components.hardpoints()) {
        std::string prefix = m_name + ".hardpointGroup" + std::to_string(hardpoint->group()) + ".";

        hardpoint->setDirection(Property<glm::vec3>(prefix + "direction"));
        hardpoint->setFieldOfAim(Property<float>(prefix + "fieldOfAim"));

        std::list<std::string> mountableWeapons = Property<std::list<std::string>>(prefix + "mountable");
        for(std::string& weapon : mountableWeapons) {
            hardpoint->setMountable(weapon, true);
        }
        hardpoint->setUnrestricted(mountableWeapons.empty());
    }
}

void WorldObjectBuilder::setupEngineSlots(WorldObjectComponents& components) {
    if (!components.handling().defined() && !components.engineSlots().empty()) {
        const ShipHandling handling = ShipHandling::fromProperties(m_name);
        if (handling.defined()) {
            components.setHandling(handling, components.engineSlots().size());
        }
    }
    for (std::shared_ptr<EngineSlot> engineSlot : components.engineSlots()) {
        std::string prefix = m_name + ".engineslotGroup" + std::to_string(engineSlot->group()) + ".";

        engineSlot->setDirection(Property<glm::vec3>(prefix + "direction"));

        std::list<std::string> mountableEngines = Property<std::list<std::string>>(prefix + "mountable");
        for(std::string& engine : mountableEngines) {
            engineSlot->setMountable(engine, true);
        }
        engineSlot->setUnrestricted(mountableEngines.empty());
    }
}

void WorldObjectBuilder::setupShieldSlots(WorldObjectComponents& components) {
    // Ships without [shieldslot] sections have the one slot their shield_type implies.
    const bool implied = !PropertyManager::instance()->hasGroup(m_name + ".shieldslot0") &&
        PropertyManager::instance()->hasGroup(m_name + ".general") &&
        !Property<std::string>::get(m_name + ".general.shield_type", "").empty();
    for (int i = 0; implied ? i < 1 : PropertyManager::instance()->hasGroup(m_name + ".shieldslot" + std::to_string(i)); i++) {
        std::shared_ptr<ShieldSlot> shieldSlot = std::make_shared<ShieldSlot>(&components, i);

        std::string prefix = m_name + ".shieldslot" + std::to_string(i) + ".";
        std::list<std::string> mountableShields = Property<std::list<std::string>>(prefix + "mountable");

        for(std::string& shield : mountableShields) {
            shieldSlot->setMountable(shield, true);
        }
        shieldSlot->setUnrestricted(mountableShields.empty());

        components.addShieldSlot(shieldSlot);
    }
}

void WorldObjectBuilder::equipSomehow(WorldObject* worldObject) {
    for (std::shared_ptr<Hardpoint>& hardpoint : worldObject->components().hardpoints()) {
        if(!hardpoint->mountables().empty() || hardpoint->unrestricted()) {
            const std::string groupKey = Property<std::string>(m_name + ".hardpointGroup" +
                std::to_string(hardpoint->group()) + ".equipped",
                hardpoint->unrestricted() ? StarterWeapon : hardpoint->mountables().front());
            const auto cell = hardpoint->voxel()->cell();
            const std::string key = Property<std::string>(m_name + ".hardpointCell" +
                std::to_string(cell.x) + "_" + std::to_string(cell.y) + "_" +
                std::to_string(cell.z) + ".equipped", groupKey);
            if (key == "none") continue;
            if (!hardpoint->mountable(key))
                throw std::invalid_argument("Default weapon is not mountable: " + key);
            Weapon* weapon = WeaponBuilder(key).build();
            hardpoint->setWeapon(std::shared_ptr<Weapon>(weapon));
        }
    }

    for (std::shared_ptr<EngineSlot>& engineSlot : worldObject->components().engineSlots()) {
        if(!defaultEngine(*engineSlot).empty()) {
            Engine* engine = EngineBuilder(defaultEngine(*engineSlot)).build();
            engineSlot->setEngine(std::shared_ptr<Engine>(engine));
        }
    }

    for (std::shared_ptr<ShieldSlot>& shieldSlot : worldObject->components().shieldSlots()) {
        if(!shieldSlot->mountables().empty() || shieldSlot->unrestricted()) {
            const std::string key = Property<std::string>(m_name + ".shieldslot" +
                std::to_string(shieldSlot->group()) + ".equipped",
                shieldSlot->unrestricted() ? StarterShield : shieldSlot->mountables().front());
            if (!shieldSlot->mountable(key))
                throw std::invalid_argument("Default shield is not mountable: " + key);
            Shield* shield = ShieldBuilder(key).build();
            shieldSlot->setShield(std::shared_ptr<Shield>(shield));
        }
    }
}
