#include "conquestloadout.h"

#include <algorithm>
#include <cmath>

#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    float spacingOf(const OwnedShip& ship) {
        const std::string archetype = hullInfo(ship.hull).archetype;
        if (archetype == "Battleship") return 170.0f;
        if (archetype == "Corvette" || archetype == "Freighter" || archetype == "Miner") return 90.0f;
        return 60.0f;
    }
}

ShipLoadout toLoadout(const OwnedShip& owned) {
    ShipLoadout loadout;
    loadout.hull = hullInfo(owned.hull).key;
    loadout.spacing = spacingOf(owned);
    for (std::size_t i = 0; i < owned.weapons.size(); ++i) {
        WeaponFit fit;
        if (owned.weapons[i]) {
            const auto g = owned.weaponGearAt(i);
            fit.key = catalogWeapon(owned.weapons[i]).key;
            fit.mk = g.mk;
            fit.power = gear::gunDamage(g.mk);
            fit.mod = static_cast<gear::Mod>(g.mod);
            fit.energyCost = gear::gunEnergy(g.mk);
        }
        loadout.weapons.push_back(std::move(fit));
    }
    loadout.shield = catalogShield(owned.shield).key;
    loadout.shieldMk = owned.shieldGear.mk;
    loadout.thrusterMk = owned.thrusterGear.mk;
    const auto shieldMod = gear::shieldModifier(static_cast<gear::Mod>(owned.shieldGear.mod));
    // Shield: the surviving shield generator voxels times the base per voxel, the variant, the tier and the mod.
    const auto& curves = gear::curves();
    const auto& hull = hullInfo(owned.hull);
    const auto variant = catalogShield(owned.shield);
    const float shieldPower = partPower(owned, gear::ModSlot::Shield) * static_cast<float>(hull.shieldVoxels);
    loadout.shieldCapacity = shieldPower * curves.shieldPerVoxel * variant.capacity * shieldMod.capacity;
    loadout.shieldRegeneration = shieldPower * curves.shieldRegenPerVoxel * variant.regeneration * shieldMod.regeneration;
    loadout.shieldDelay = variant.rechargeDelay * shieldMod.delay;

    const auto& tier = energyTier(owned.energy);
    const auto reactorMod = gear::reactorModifier(static_cast<gear::Mod>(owned.energyGear.mod));
    const float reactor = partPower(owned, gear::ModSlot::Reactor);
    // The reserve is the hull's energy generator voxels times what one supplies, with the reactor on top.
    loadout.energyCapacity = hull.energyVoxels * curves.energyPerVoxel * tier.capacity * reactor * reactorMod.capacity;
    // Big reactors hold a lot but recharge slowly for their size, so a battleship has to choose when to fire everything.
    const float bulk = std::pow(std::min(1.0f, curves.energyBulkFrom / std::max(1.0f, static_cast<float>(hull.energyVoxels))), curves.energyBulkLoss);
    loadout.energyRegeneration = bulk * hull.energyVoxels * curves.energyRegenPerVoxel * tier.regeneration * reactor *
        reactorMod.regeneration * powerRatio(owned);
    const auto& thruster = thrusterTier(owned.thruster);
    const float thrust = partPower(owned, gear::ModSlot::Thruster);
    loadout.thrusterSpeed = thrust * thruster.speed;
    loadout.thrusterAcceleration = thrust * thruster.acceleration;
    loadout.thrusterTurn = thrust * thruster.turn;
    loadout.reactorMod = static_cast<gear::Mod>(owned.energyGear.mod);
    loadout.reactorSeed = static_cast<std::uint32_t>(owned.hull) * 2654435761u;

    if (owned.launcher) {
        rockets::Bay bay(owned.launcher, std::max(rocketCapacity(owned), rocketsUsed(owned)));
        bay.setMod(static_cast<gear::Mod>(owned.launcherMod));
        for (const auto& stack : owned.rocketStock) bay.add(stack.type, stack.count);
        loadout.rocketBay = bay;
    }
    loadout.hullStrength = std::clamp(owned.condition, 0.01f, 1.0f);
    return loadout;
}

CombatAi toAi(const OwnedShip& owned) {
    const auto skillOf = [](PilotRank rank) {
        const auto& profile = PilotProfile::of(rank);
        return ShootingSkill{profile.lead, profile.tracking, profile.accuracy};
    };
    CombatAi ai;
    ai.pilot = pilotOf(owned);
    ai.skill = skillOf(ai.pilot);
    if (!owned.playerOwned && owned.crew.empty()) return ai;
    for (std::size_t station = 0; station < stationCount(hullInfo(owned.hull).archetype); ++station) {
        const auto* member = memberAt(owned, station);
        StationAi entry{member && (isPlayer(*member) || !stationLost(owned, station)), ai.skill};
        if (member && !isPlayer(*member)) entry.skill = skillOf(member->rank);
        ai.stations.push_back(entry);
    }
    return ai;
}

void reduceToAi(std::vector<OwnedShip>& ships, std::vector<CombatAi>& ai) {
    for (std::size_t i = 0; i < ships.size(); ++i) {
        if (i >= ai.size()) ai.push_back(toAi(ships[i]));
        ships[i].crew.clear();
        ships[i].held.clear();
        ships[i].stationsLost = 0;
    }
}

Force::Force(std::vector<OwnedShip> campaignShips): ships(std::move(campaignShips)) { reduceToAi(ships, ai); }

ShipLoadout stockLoadout(const std::string& hullKey) {
    return toLoadout(newShip(hullByKey(hullKey)));
}

}
