#include "aiduelscenario.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

#include <glm/gtx/quaternion.hpp>

#include "ai/boardcomputer.h"
#include "ai/character.h"
#include "campaign/conquest/conquestloadout.h"
#include "equipment/engine.h"
#include "equipment/engineslot.h"
#include "physics/physics.h"
#include "utils/simulationtickrunner.h"
#include "voxel/voxel.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobjectinfo.h"
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "player.h"
#endif

namespace {
    constexpr float DuelGap = 500;
    constexpr int TailSeconds = 2;

    float hullHP(WorldObject* ship) {
        float hp = 0;
        if (ship) for (const auto& entry : ship->voxelMap()) hp += entry.second->hp();
        return hp;
    }

    void stop(WorldObject* object) {
        if (!object) return;
        auto* ship = static_cast<Ship*>(object);
        ship->character()->setTask(nullptr);
        ship->components().setEngineState(EngineState());
        ship->physics().setSpeed(Speed());
    }
}

struct AiDuelState {
    AiDuelScenario::Duel duel;
    std::size_t index = 0;
    std::uint64_t startTick = 0;
    std::uint64_t elapsed = 0;

    bool resolved() const { return duel.result != AiDuelScenario::Result::Fighting; }

    void update(World& world) {
        using Result = AiDuelScenario::Result;
        if (resolved()) return;
        elapsed = world.simulationTickIndex()-startTick;
        const auto limit = static_cast<std::uint64_t>(AiDuelScenario::DurationSeconds*SimulationTickRunner::TickRate);
        const bool aAlive = duel.ships[0].valid();
        const bool bAlive = duel.ships[1].valid();
        for (int side = 0; side < 2; ++side) {
            duel.hull[side] = hullHP(duel.ships[side].get())/duel.initialHull[side];
            duel.fire[side] = *duel.statistics[side];
        }
        if ((!aAlive || !bAlive) && duel.firstLossTick == 0) duel.firstLossTick = elapsed;
        // Let already-fired pulse bolts resolve before declaring a one-sided kill.
        if ((!aAlive && !bAlive) ||
                (duel.firstLossTick && elapsed >= duel.firstLossTick+TailSeconds*SimulationTickRunner::TickRate)) {
            duel.result = aAlive ? Result::SideAWin : bAlive ? Result::SideBWin : Result::MutualLoss;
        } else if (elapsed >= limit && !duel.firstLossTick) {
            duel.result = Result::Timeout;
        } else return;
        duel.resolvedTick = elapsed;
        for (auto& ship : duel.ships) stop(ship.get());
        std::cout << "AI_COMPARISON pair=" << index+1
            << " experiment=" << AiDuelScenario::experimentName(duel.experiment)
            << " mirrored=" << duel.mirrored << " geometry=" << duel.geometry
            << " result=" << AiDuelScenario::resultName(duel.result)
            << " hull_a=" << duel.hull[0] << " hull_b=" << duel.hull[1];
        for (int side = 0; side < 2; ++side) {
            const char suffix = side == 0 ? 'a' : 'b';
            const auto& skill = duel.skills[side];
            const auto& fire = duel.fire[side];
            std::cout << " behaviour_" << suffix << "=" << AiDuelScenario::behaviourName(duel.behaviours[side])
                << " lead_" << suffix << "=" << skill.lead
                << " tracking_" << suffix << "=" << skill.tracking
                << " accuracy_" << suffix << "=" << skill.accuracy
                << " shots_" << suffix << "=" << fire.shots
                << " hits_" << suffix << "=" << fire.hits
                << " hit_rate_" << suffix << "=";
            if (fire.shots) std::cout << double(fire.hits)/fire.shots;
            else std::cout << "NA";
        }
        std::cout << " ticks=" << elapsed << std::endl;
    }
};

namespace {
    CombatSetup duelSetup(World& world, const AiDuelScenario::Duel& duel, std::size_t index) {
        CombatSetup setup;
        setup.seed = 0;   // populateWorld gives both duelists matching streams
        setup.timeLimitTicks = static_cast<std::uint64_t>(
            AiDuelScenario::DurationSeconds*SimulationTickRunner::TickRate);
        for (int position = 0; position < 2; ++position) {
            const int side = duel.mirrored ? 1-position : position;
            const float sign = position == 0 ? -1.0f : 1.0f;
            glm::vec3 facing(-sign,0,0);
            if (duel.geometry == 1) facing = glm::normalize(glm::vec3(-sign,0,sign));
            CombatShipSetup ship;
            ship.loadout = conquest::stockLoadout("bolt");
            ship.unlimitedEnergy = true;
            ship.name = "Duel "+std::to_string(index+1)+(side == 0 ? " A " : " B ")+
                AiDuelScenario::experimentName(duel.experiment);
            ship.side = side == 0 ? CombatSide::Hostile : CombatSide::Ally;
            ship.position = glm::vec3(sign*DuelGap*0.5f,0,0);
            ship.yaw = std::atan2(-facing.x,-facing.z);
            ship.ai.archetype = duel.behaviours[side];
            ship.ai.skill = duel.skills[side];
            setup.ships.push_back(std::move(ship));
        }
        if (world.hasPresentation()) {
            CombatShipSetup observer;
            observer.loadout = conquest::stockLoadout("swift");
            observer.name = "AI comparison observer";
            observer.side = CombatSide::Player;
            observer.invulnerable = true;
            observer.unarmed = true;
            setup.ships.push_back(std::move(observer));
        }
        return setup;
    }
}

AiDuelScenario::Duel AiDuelScenario::plan(std::size_t index) {
    if (index >= DuelCount) throw std::out_of_range("Unknown AI duel.");
    Duel duel;
    duel.mirrored = index%2 != 0;
    duel.geometry = index < 4 ? static_cast<int>(index/2) : 1;
    if (index >= 4) {
        duel.experiment = static_cast<Experiment>(1+(index-4)/4);
        duel.behaviours[0] = AiArchetype::Interceptor;
        const float value = ((index-4)%4)/2 == 0 ? 0.0f : 0.5f;
        switch (duel.experiment) {
        case Experiment::Lead: duel.skills[0].lead = value; break;
        case Experiment::Tracking: duel.skills[0].tracking = value; break;
        case Experiment::Accuracy: duel.skills[0].accuracy = value; break;
        case Experiment::Behaviour: break;
        }
    }
    return duel;
}

AiDuelScenario::AiDuelScenario(World& world, std::size_t index) :
    CombatScenario(world, duelSetup(world, plan(index), index)),
    m_index(index),
    m_state(std::make_shared<AiDuelState>())
{
    m_state->duel = plan(index);
    m_state->index = index;
}

const AiDuelScenario::Duel& AiDuelScenario::duel() const { return m_state->duel; }
std::uint64_t AiDuelScenario::elapsedTicks() const { return m_state->elapsed; }
bool AiDuelScenario::resolved() const { return m_state->resolved(); }

const char* AiDuelScenario::resultName(Result result) {
    switch (result) {
    case Result::Fighting: return "FIGHTING";
    case Result::SideAWin: return "A_WIN";
    case Result::SideBWin: return "B_WIN";
    case Result::MutualLoss: return "MUTUAL_LOSS";
    case Result::Timeout: return "TIMEOUT";
    }
    throw std::invalid_argument("Unknown AI duel result.");
}

const char* AiDuelScenario::experimentName(Experiment experiment) {
    switch (experiment) {
    case Experiment::Behaviour: return "FLIGHT";
    case Experiment::Lead: return "LEAD";
    case Experiment::Tracking: return "TRACKING";
    case Experiment::Accuracy: return "ACCURACY";
    }
    throw std::invalid_argument("Unknown AI comparison experiment.");
}

const char* AiDuelScenario::behaviourName(AiArchetype archetype) {
    switch (archetype) {
    case AiArchetype::Fighter: return "FIGHTER";
    case AiArchetype::Cruiser: return "CRUISER";
    case AiArchetype::Interceptor: return "INTERCEPTOR";
    case AiArchetype::Doctrine: return "DOCTRINE";
    }
    throw std::invalid_argument("Unknown AI flight behaviour.");
}

void AiDuelScenario::populateWorld() {
    CombatScenario::populateWorld();
    m_state = std::make_shared<AiDuelState>();
    m_state->index = m_index;
    m_state->startTick = m_world->simulationTickIndex();
    auto& duel = m_state->duel = plan(m_index);
    std::array<Ship*,2> ships{};
    for (int position = 0; position < 2; ++position) {
        const int side = duel.mirrored ? 1-position : position;
        auto* ship = this->ship(position);
        if (!ship) throw std::logic_error("A duel ship is missing.");
        const float sign = position == 0 ? -1.0f : 1.0f;
        ship->physics().setSpeed(Speed(glm::vec3(0,0,duel.geometry == 1 ? sign*25 : 0),glm::vec3(0)));
        duel.ships[side] = ship->handle<WorldObject>();
        duel.initialHull[side] = hullHP(ship);
        ships[side] = ship;
    }
    for (int side = 0; side < 2; ++side) {
        auto* ship = ships[side];
        ship->boardComputer()->seedRandom(7100+duel.geometry);
        ship->setAiUpdatePhase(0);
        auto task = std::dynamic_pointer_cast<FightTask>(ship->character()->task());
        if (!task) throw std::logic_error("A duel ship has no fight task.");
        task->targets() = {duel.ships[1-side]};
        task->shooting().seed(8100+duel.geometry);
        duel.statistics[side] = task->shooting().statistics();
    }
    // Scoring outlives the runner, which ends on the first loss while the return-fire window is still open.
    std::weak_ptr<AiDuelState> state = m_state;
    World* world = m_world;
    m_world->addUpdateObserver([state, world]() {
        const auto live = state.lock();
        if (!live) return false;
        live->update(*world);
        return !live->resolved();
    });
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_world->hasPresentation()) watch();
#endif
}

void AiDuelScenario::watch() {
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (!m_world->hasPresentation()) return;
    glm::vec3 center(0);
    int alive = 0;
    for (const auto& ship : duel().ships)
        if (ship.valid()) { center += ship.get()->position(); ++alive; }
    if (alive) center /= float(alive);
    auto* observer = m_world->player().ship();
    if (!observer) throw std::logic_error("AI comparison observer is missing.");
    observer->updateTransformAndGeode(center+glm::vec3(0,180,650),
        glm::rotation(glm::vec3(0,0,-1),glm::normalize(glm::vec3(0,-180,-650))));
    observer->physics().setSpeed(Speed());
    // Teleports must not connect the old and new emitter positions with a trail.
    for (const auto& slot : observer->components().engineSlots())
        if (slot->engine()) slot->engine()->setEngineSlot(slot.get());
#endif
}
