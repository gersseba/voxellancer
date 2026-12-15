#pragma once

#include <cstdint>

#include "combat/combatscenario.h"

// Two clusters of identical roster ships (blue allies, red hostiles) on the combat basis; with a
// presentation the player flies the first blue ship.
class LargeCombatScenario : public CombatScenario {
public:
    static constexpr int ScenarioId = 8;
    static constexpr std::uint32_t PlacementSeed = 20261104;
    static constexpr unsigned int SimulationRandomSeed = 20261105;

    explicit LargeCombatScenario(
        World& world,
        int shipsPerTeam = 400,
        int squadSize = 0);
};
