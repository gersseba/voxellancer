#include "shipbuilder.h"

#include <algorithm>
#include <memory>

#include "equipment/engine.h"
#include "equipment/engineslot.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapon.h"
#include "property/property.h"
#include "resource/shieldbuilder.h"
#include "resource/weaponbuilder.h"
#include "resource/worldobjectbuilder.h"
#include "voxel/specialvoxels/crewvoxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/voxel.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobjectinfo.h"

namespace combat {

namespace {
    // The roster hulls have several hundred voxels, so a 10 damage bolt barely scratched them and the
    // shields regenerated faster than the hull wore down; fights need hulls that give way.
    constexpr float HullDurability = 0.2f;
}

std::vector<glm::vec3> formation(const std::vector<float>& spacings, float z, float step) {
    std::vector<glm::vec3> result;
    float reach[2] = {0.0f, 0.0f};
    for (std::size_t i = 0; i < spacings.size(); ++i) {
        const float room = spacings[i];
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

std::unique_ptr<Ship> buildShip(World& world, const ShipLoadout& loadout, const std::string& name, glm::vec3 position) {
    std::unique_ptr<Ship> ship(WorldObjectBuilder(loadout.hull, world).buildShip());
    auto& components = ship->components();
    std::vector<std::shared_ptr<Hardpoint>> mounts(components.hardpoints().begin(), components.hardpoints().end());
    std::sort(mounts.begin(), mounts.end(), [](const auto& a, const auto& b) {
        const auto x = a->voxel()->cell(), y = b->voxel()->cell();
        return x.x != y.x ? x.x < y.x : x.y != y.y ? x.y < y.y : x.z < y.z;
    });
    for (std::size_t i = 0; i < mounts.size() && i < loadout.weapons.size(); ++i) {
        const auto& fit = loadout.weapons[i];
        if (fit.key.empty()) {
            mounts[i]->setWeapon(nullptr);
            continue;
        }
        mounts[i]->setMountable(fit.key, true);
        std::shared_ptr<Weapon> weapon(WeaponBuilder(fit.key).build());
        weapon->setMk(fit.mk);
        weapon->setGear(fit.power, fit.mod);
        weapon->setEnergyCost(weapon->energyCost() * fit.energyCost);
        mounts[i]->setWeapon(weapon);
    }
    if (!loadout.shield.empty() && !components.shieldSlots().empty()) {
        auto shield = std::shared_ptr<Shield>(ShieldBuilder(loadout.shield).build());
        shield->setMk(loadout.shieldMk);
        if (loadout.shieldCapacity > 0) {
            shield->setMaxHP(loadout.shieldCapacity);
            shield->setRegeneration(loadout.shieldRegeneration);
            shield->setRechargeDelay(loadout.shieldDelay);
        }
        components.shieldSlots().front()->setShield(shield);
        shield->refill();   // a built shield starts empty
    }
    for (const auto& slot : components.engineSlots())
        if (slot->engine()) slot->engine()->setMk(loadout.thrusterMk);
    // A finite weapon reserve, so the flight HUD shows an energy bar.
    const auto key = ship->info().definitionKey() + ".general.";
    if (loadout.energyCapacity > 0)
        components.configureWeaponEnergy(loadout.energyCapacity, loadout.energyRegeneration,
            Property<float>::get(key + "weaponEnergyDelay", 0.0f));
    if (components.handling().defined()) {
        ShipHandling handling = components.handling();
        handling.maxSpeed *= loadout.thrusterSpeed;
        handling.acceleration *= loadout.thrusterAcceleration;
        handling.turnRate *= loadout.thrusterTurn;
        components.setHandling(handling, components.handlingEngineSlots());
    }
    if (loadout.rocketBay) components.rocketBay() = *loadout.rocketBay;
    components.setReactorMod(loadout.reactorMod,
        loadout.reactorSeed + static_cast<std::uint32_t>(position.x * 31.0f));
    for (const auto& entry : ship->voxelMap())
        entry.second->scaleHP(HullDurability * loadout.hullStrength);
    ship->info().setName(name);
    ship->transform().setPosition(position);
    return ship;
}

void manStations(Ship& ship, const std::vector<StationAi>& stations) {
    std::vector<CrewVoxel*> posts;
    for (std::size_t role = 0; role < CrewRoleCount; ++role) {
        const auto& some = ship.components().crewStations(static_cast<CrewRole>(role));
        posts.insert(posts.end(), some.begin(), some.end());
    }
    std::sort(posts.begin(), posts.end(), [](const CrewVoxel* a, const CrewVoxel* b) {
        return stationBefore(a->role(), a->cell(), b->role(), b->cell());
    });
    for (std::size_t i = 0; i < posts.size(); ++i) posts[i]->setStation(static_cast<int>(i));
    for (std::size_t i = 0; i < posts.size() && i < stations.size(); ++i)
        if (!stations[i].manned) ship.components().removeEmptyStation(posts[i]);
}

}
