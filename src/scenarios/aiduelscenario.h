#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <glm/glm.hpp>

#include "ai/basictasks/fighttask.h"
#include "combat/combatscenario.h"
#include "utils/handle/handle.h"

class WorldObject;
struct AiDuelState;

// One controlled AI duel, played by the combat layer with its normal exit conditions: side A is the hostile
// ship, side B the allied one, and the fight ends when either is gone or the time limit passes. The duel then
// keeps running for a moment so bolts already in flight resolve before a winner is named.
//
// The AI comparison is sixteen of these, each in its own process (`voxellancer-server --scenario ai-duel`),
// so a duel's outcome never depends on another one.
class AiDuelScenario : public CombatScenario {
public:
    static constexpr int ScenarioId = 9;
    static constexpr std::size_t DuelCount = 16;
    static constexpr int DurationSeconds = 120;
    enum class Result { Fighting, SideAWin, SideBWin, MutualLoss, Timeout };
    enum class Experiment { Behaviour, Lead, Tracking, Accuracy };
    struct Duel {
        std::array<Handle<WorldObject>,2> ships;
        std::array<float,2> initialHull{};
        std::array<float,2> hull{1,1};
        Result result = Result::Fighting;
        std::uint64_t firstLossTick = 0;
        std::uint64_t resolvedTick = 0;
        Experiment experiment = Experiment::Behaviour;
        std::array<AiArchetype,2> behaviours{AiArchetype::Fighter,AiArchetype::Interceptor};
        std::array<ShootingSkill,2> skills{};
        std::array<std::shared_ptr<ShotStatistics>,2> statistics;
        std::array<ShotStatistics,2> fire{};
        bool mirrored = false;
        int geometry = 0;
    };

    AiDuelScenario(World& world, std::size_t index);
    // What duel `index` varies, before any ship exists.
    static Duel plan(std::size_t index);

    std::size_t index() const { return m_index; }
    const Duel& duel() const;
    std::uint64_t elapsedTicks() const;
    // True once the result is final.
    bool resolved() const;
    // Puts the observer on a presentation client in front of the duel.
    void watch();
    static const char* resultName(Result result);
    static const char* experimentName(Experiment experiment);
    static const char* behaviourName(AiArchetype archetype);

protected:
    void populateWorld() override;

private:
    std::size_t m_index;
    std::shared_ptr<AiDuelState> m_state;
};
