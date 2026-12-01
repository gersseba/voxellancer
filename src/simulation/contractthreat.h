#pragma once

#include <vector>

class WorldObject;

struct ContractGunLoad {
    float cooldown, energy, points;
};

namespace ContractThreat {
    constexpr float StarterPoints = 6.0f;
    constexpr float BurstSeconds = 5.0f;
    std::vector<ContractGunLoad> guns(WorldObject& object);
    float firingFraction(const std::vector<ContractGunLoad>& guns, float capacity,
        float regeneration, float delay, float seconds);
    float burstCapacity(const std::vector<ContractGunLoad>& guns, float regeneration, float delay);
    float shieldRecoveryPoints(float capacity, float regeneration, float delay);
    float points(WorldObject& object);
    float budget(unsigned row, bool risky, bool finale);
}
