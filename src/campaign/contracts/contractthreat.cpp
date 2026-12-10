#include "contractthreat.h"
#include "world/handler/splash.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapons/gun.h"
#include "property/property.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

namespace {
    struct EnergyResult { float fired = 0, scheduled = 0, capacity = 0; };

    EnergyResult simulate(const std::vector<ContractGunLoad>& guns, float capacity,
        float regeneration, float delay, float seconds, bool sizeCapacity) {
        if (!std::isfinite(capacity) || capacity < 0 || !std::isfinite(regeneration) ||
            regeneration < 0 || !std::isfinite(delay) || delay < 0 ||
            !std::isfinite(seconds) || seconds <= 0 || seconds > 60)
            throw std::invalid_argument("Invalid contract firing window.");
        constexpr float Tick = 1.0f / 30.0f;
        std::vector<float> next(guns.size(), 0);
        float energy = capacity, remainingDelay = 0;
        EnergyResult result;
        for (int tick = 0; tick < static_cast<int>(std::ceil(seconds / Tick)); ++tick) {
            const float time = tick * Tick;
            if (tick) {
                const float blocked = std::min(Tick, remainingDelay);
                remainingDelay -= blocked;
                energy = std::min(capacity, energy + (Tick - blocked) * regeneration);
            }
            for (std::size_t i = 0; i < guns.size(); ++i) {
                const auto& gun = guns[i];
                if (!std::isfinite(gun.cooldown) || gun.cooldown <= 0 ||
                    !std::isfinite(gun.energy) || gun.energy < 0 ||
                    !std::isfinite(gun.points) || gun.points <= 0)
                    throw std::invalid_argument("Invalid contract gun load.");
                if (time + 1e-5f < next[i]) continue;
                next[i] = time + gun.cooldown;
                result.scheduled += gun.points * gun.cooldown;
                if (sizeCapacity && energy < gun.energy) {
                    const float extra = gun.energy - energy;
                    capacity += extra;
                    energy += extra;
                }
                if (energy + 1e-5f >= gun.energy) {
                    energy = std::max(0.0f, energy - gun.energy);
                    result.fired += gun.points * gun.cooldown;
                    remainingDelay = delay;
                }
            }
        }
        result.capacity = capacity;
        return result;
    }
}

std::vector<ContractGunLoad> ContractThreat::guns(WorldObject& object) {
    std::vector<ContractGunLoad> result;
    for (const auto& mount : object.components().hardpoints()) {
        const auto* gun = dynamic_cast<const Gun*>(mount->weapon().get());
        if (!gun || !gun->profile().enabled) continue;
        const float cooldown = gun->cooldownTime();
        const auto& profile = gun->profile();
        if (!std::isfinite(cooldown) || cooldown <= 0)
            throw std::invalid_argument("Invalid contract weapon cadence.");
        // Shield and per-voxel hull budgets remain equally weighted; pellet output is a ceiling.
        const float points = (profile.shield + (profile.isBlast ? profile.normal / splash::normalization(profile.radius, profile.propagationAngle) : profile.normal)) * profile.pellets /
            cooldown / 40.0f * object.info().weaponDamageMultiplier();
        result.push_back({cooldown, object.components().effectiveGunEnergyCost(gun->energyCost()), points});
    }
    return result;
}

float ContractThreat::firingFraction(const std::vector<ContractGunLoad>& guns,
    float capacity, float regeneration, float delay, float seconds) {
    const auto result = simulate(guns, capacity, regeneration, delay, seconds, false);
    return result.scheduled > 0 ? result.fired / result.scheduled : 0;
}

float ContractThreat::burstCapacity(const std::vector<ContractGunLoad>& guns,
    float regeneration, float delay) {
    return simulate(guns, 0, regeneration, delay, BurstSeconds, true).capacity + 1.0f;
}

float ContractThreat::shieldRecoveryPoints(float capacity, float regeneration, float delay) {
    if (!std::isfinite(capacity) || capacity < 0 || !std::isfinite(regeneration) ||
        regeneration < 0 || !std::isfinite(delay) || delay < 0)
        throw std::invalid_argument("Invalid shield threat profile.");
    // A five-second quiet window after non-breaking damage; the starter recovers 60 HP.
    const float recovered = std::min(capacity, regeneration * std::max(0.0f, 5.0f - delay));
    return glm::clamp((recovered - 60.0f) / 200.0f, 0.0f, 0.5f);
}

float ContractThreat::points(WorldObject& object) {
    auto& components = object.components();
    const auto load = guns(object);
    float offense = 0;
    for (const auto& gun : load) offense += gun.points;
    const float capacity = components.weaponEnergyCapacity();
    const float regeneration = components.weaponEnergyRegeneration();
    const bool unlimited = !components.hasFiniteWeaponEnergy();
    const float duty = unlimited ? 1.0f :
        0.65f * firingFraction(load, capacity, regeneration, components.weaponEnergyDelay(), 5) +
        0.35f * firingFraction(load, capacity, regeneration, components.weaponEnergyDelay(), 20);
    float defense = 0;
    for (const auto& slot : components.shieldSlots()) {
        if (const auto& shield = slot->shield())
            defense += shield->maxHP() / 100.0f + shieldRecoveryPoints(
                shield->maxHP(), shield->regeneration(), shield->rechargeDelay());
    }
    const auto key = object.info().definitionKey() + ".general.";
    const float hull = Property<float>::get(key + "hullThreat", 0.5f);
    const float mobility = Property<float>::get(key + "mobilityThreat", 0.5f);
    if (!std::isfinite(hull) || hull < 0 || !std::isfinite(mobility) || mobility < 0)
        throw std::invalid_argument("Invalid authored hull or mobility threat.");
    return offense * duty + defense + hull + mobility +
        (unlimited ? 0 : capacity / 200.0f + regeneration / 80.0f);
}

float ContractThreat::budget(unsigned row, bool risky, bool finale) {
    if (row < 1 || row > 11) throw std::invalid_argument("Unknown contract threat depth.");
    const float expected = StarterPoints + 1.5f * (row - 1);
    return expected * (finale ? 1.8f : risky ? 1.75f : 1.4f);
}
