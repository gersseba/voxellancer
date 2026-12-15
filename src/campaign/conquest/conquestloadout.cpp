#include "conquestloadout.h"

#include <algorithm>

#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    float spacingOf(const OwnedShip& ship) {
        const std::string archetype = hullInfo(ship.hull).archetype;
        if (archetype == "Cruiser") return 170.0f;
        if (archetype == "Frigate") return 120.0f;
        if (archetype == "Corvette" || archetype == "Freighter" || archetype == "Miner") return 90.0f;
        return 60.0f;
    }
}

ShipLoadout toLoadout(const OwnedShip& owned) {
    ShipLoadout loadout;
    loadout.hull = hullInfo(owned.hull).key;
    loadout.spacing = spacingOf(owned);
    const auto crew = crewOf(owned);
    for (std::size_t i = 0; i < owned.weapons.size(); ++i) {
        WeaponFit fit;
        if (owned.weapons[i]) {
            const auto g = owned.weaponGearAt(i);
            fit.key = catalogWeapon(owned.weapons[i]).key;
            fit.power = gear::power(g.mk) * crew.gunnery;
            fit.mod = static_cast<gear::Mod>(g.mod);
            fit.energyCost = gear::gunEnergy(g.mk);
        }
        loadout.weapons.push_back(std::move(fit));
    }
    loadout.shield = catalogShield(owned.shield).key;
    const auto shieldMod = gear::shieldModifier(static_cast<gear::Mod>(owned.shieldGear.mod));
    const float shieldPower = gear::power(owned.shieldGear.mk);
    loadout.shieldCapacity = shieldPower * shieldMod.capacity;
    loadout.shieldRegeneration = shieldPower * shieldMod.regeneration * crew.shield;
    loadout.shieldDelay = shieldMod.delay;

    const auto& tier = energyTier(owned.energy);
    const auto reactorMod = gear::reactorModifier(static_cast<gear::Mod>(owned.energyGear.mod));
    const float reactor = gear::power(owned.energyGear.mk);
    loadout.energyCapacity = tier.capacity * reactor * reactorMod.capacity;
    loadout.energyRegeneration = tier.regeneration * reactor * reactorMod.regeneration * powerRatio(owned) * crew.energy;
    loadout.reactorMod = static_cast<gear::Mod>(owned.energyGear.mod);
    loadout.reactorSeed = static_cast<std::uint32_t>(owned.hull) * 2654435761u;

    if (owned.launcher) {
        rockets::Bay bay(owned.launcher, std::max(rocketCapacity(owned), rocketsUsed(owned)));
        for (const auto& stack : owned.rocketStock) bay.add(stack.type, stack.count);
        loadout.rocketBay = bay;
    }
    loadout.hullStrength = (1.0f + 0.1f * (owned.grade - 1)) * std::clamp(owned.condition, 0.01f, 1.0f);
    return loadout;
}

ShipLoadout stockLoadout(const std::string& hullKey) {
    return toLoadout(newShip(hullByKey(hullKey)));
}

}
