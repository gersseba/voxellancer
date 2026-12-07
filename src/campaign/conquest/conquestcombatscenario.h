#pragma once

#include <memory>

#include <vector>

#include "campaign/conquest/conquesteconomy.h"
#include "combat/combat.h"
#include "scenarios/basescenario.h"
#include "utils/handle/handle.h"

class Ship;

// Plays one conquest fight with the combat layer: the player's ship, allies from the same
// fleet and the opposing fleet's ships. It only reports ship counts back.
class ConquestCombatScenario : public BaseScenario {
public:
    static constexpr int ScenarioId = 20;

    struct Plan {
        unsigned hostiles = 1;
        // The player's fleet; the first ship is the flagship the player flies.
        std::vector<conquest::OwnedShip> fleet{conquest::newShip(0)};
    };

    ConquestCombatScenario(World& world, Plan plan);
    void update();
    bool finished() const { return m_runner && m_runner->finished(); }
    bool playerAlive() const;
    unsigned alliesSurvived() const;
    unsigned hostilesRemaining() const;
    unsigned alliesTotal() const { return m_plan.fleet.empty() ? 0 : static_cast<unsigned>(m_plan.fleet.size() - 1); }
    unsigned hostilesTotal() const { return m_plan.hostiles; }
    Ship* playerShip() const { return m_player; }

protected:
    void populateWorld() override;

private:
    Plan m_plan;
    std::unique_ptr<CombatRunner> m_runner;
    Ship* m_player = nullptr;
};
