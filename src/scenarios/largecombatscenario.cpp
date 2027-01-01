#include "largecombatscenario.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <stdexcept>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ai/basictasks/fighttask.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "campaign/conquest/conquestloadout.h"
#include "combat/combat.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "ai/character.h"
#include "ai/squad.h"
#include "ai/squadlogic.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "player.h"
#endif
#include "utils/handle/handle.h"
#include "voxel/voxel.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectinfo.h"

namespace {
    void validateShipsPerTeam(int shipsPerTeam) {
        if (shipsPerTeam < 1 || shipsPerTeam > 400) {
            throw std::invalid_argument("Benchmark ships per team must be between 1 and 400.");
        }
    }

    constexpr float LargeCombatClusterCenterOffset = 800.0f;
    constexpr float LargeCombatClusterRadius = 300.0f;
    constexpr float LargeCombatMinimumShipSpacing = 32.0f;

    glm::vec3 randomClusterPosition(
        int team,
        std::mt19937& generator,
        std::normal_distribution<float>& directionComponent,
        std::uniform_real_distribution<float>& radiusDistribution,
        const std::vector<glm::vec3>& existingPositions,
        float clusterRadius) {
        const glm::vec3 center(
            team == 0 ? -LargeCombatClusterCenterOffset : LargeCombatClusterCenterOffset,
            0.0f,
            0.0f);
        const float minimumSpacingSquared =
            LargeCombatMinimumShipSpacing * LargeCombatMinimumShipSpacing;

        while (true) {
            glm::vec3 direction(
                directionComponent(generator),
                0.0f,
                directionComponent(generator));
            const float directionLength = glm::length(direction);
            if (directionLength < 0.0001f) {
                continue;
            }
            direction /= directionLength;

            const float radius = clusterRadius * std::sqrt(radiusDistribution(generator));
            const glm::vec3 candidate = center + direction * radius;
            bool hasSpacing = true;
            for (const glm::vec3& position : existingPositions) {
                const glm::vec3 delta = candidate - position;
                if (glm::dot(delta, delta) < minimumSpacingSquared) {
                    hasSpacing = false;
                    break;
                }
            }
            if (hasSpacing) {
                return candidate;
            }
        }
    }
}

namespace {
    CombatSetup largeCombatSetup(World& world, int shipsPerTeam, int squadSize) {
        validateShipsPerTeam(shipsPerTeam);
        if (squadSize < 0 || squadSize > shipsPerTeam) {
            throw std::invalid_argument(
                "Benchmark squad size must be between 0 and the team size.");
        }
        std::mt19937 generator(LargeCombatScenario::PlacementSeed);
        std::normal_distribution<float> directionComponent(0.0f, 1.0f);
        std::uniform_real_distribution<float> radiusDistribution(0.0f, 1.0f);
        const float clusterRadius = std::max(LargeCombatClusterRadius,
            LargeCombatMinimumShipSpacing * std::sqrt(static_cast<float>(shipsPerTeam)));
        const ShipLoadout fit = conquest::stockLoadout("swift");

        // Blue fights as the allies, red as the hostiles: both teams are plain combat ships.
        CombatSetup setup;
        setup.seed = LargeCombatScenario::PlacementSeed;
        for (int team = 0; team < 2; ++team) {
            std::vector<glm::vec3> positions;
            positions.reserve(shipsPerTeam);
            for (int i = 0; i < shipsPerTeam; ++i) {
                CombatShipSetup ship;
                ship.position = randomClusterPosition(
                    team, generator, directionComponent, radiusDistribution, positions, clusterRadius);
                positions.push_back(ship.position);
                ship.loadout = fit;
                ship.name = team == 0 ? "benchmark_blue" : "benchmark_red";
                ship.side = team == 0 ? CombatSide::Ally : CombatSide::Hostile;
                ship.yaw = team == 0 ? -glm::half_pi<float>() : glm::half_pi<float>();
                ship.tracked = false;
                ship.ai.archetype = AiArchetype::Fighter;
                if (squadSize > 0) ship.squad = i / squadSize;
                setup.ships.push_back(std::move(ship));
            }
        }
        // The player flies the first blue ship; the rest of the team fights beside it.
        if (world.hasPresentation()) {
            setup.ships.front().side = CombatSide::Player;
            setup.ships.front().position = glm::vec3(-200.0f, 0.0f, 0.0f);
        }
        return setup;
    }
}

LargeCombatScenario::LargeCombatScenario(World& world, int shipsPerTeam, int squadSize) :
    CombatScenario(world, largeCombatSetup(world, shipsPerTeam, squadSize))
{
}
