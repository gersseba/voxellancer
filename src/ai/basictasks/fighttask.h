#pragma once

#include <vector>
#include <glm/glm.hpp>

#include "ai/aitask.h"
#include "ai/doctrine.h"
#include "ai/basictasks/fighttaskimplementation.h"
#include "ai/shootingcontroller.h"

#include "utils/handle/handle.h"


class Ship;
class WorldObject;

// Doctrine flies every class of ship its own way and is the default. The others are single behaviors for any hull.
enum class AiArchetype {
    Fighter,
    Cruiser,
    Interceptor,
    Doctrine
};

// What the combat layer knows about one crew station of a ship: whether somebody serves there and, at a gunner's,
// how well they shoot.
struct StationAi {
    bool manned = true;
    ShootingSkill skill;
};

class FightTask : public AiTask {
public:
    FightTask(BoardComputer* boardComputer, const std::vector<Handle<WorldObject>>& targets);
    FightTask(
        BoardComputer* boardComputer,
        const std::vector<Handle<WorldObject>>& targets,
        AiArchetype archetype,
        const ShootingSkill& skill = ShootingSkill::defaults());

    virtual void update(float deltaSec) override;

    AiArchetype archetype() const;
    ShootingController& shooting() { return m_shooting; }
    const ShootingController& shooting() const { return m_shooting; }
    WorldObject* primaryTarget();
    std::vector<Handle<WorldObject>>& targets();
    virtual void addTarget(const Handle<WorldObject>& targets);
    virtual void setTargets(const std::vector<Handle<WorldObject>>& targets);

    virtual bool isFinished() override;

    /**
     * Holds the ship in place, facing the nearest target, until a target comes
     * within range or the ship takes damage. A range of 0 engages immediately.
     */
    void setEngagementRange(float range);
    float engagementRange() const;
    bool engaged() const;
    bool inCombat() const override;
    void engage();
    // How well a doctrine is flown (Regular unless set) and the fleet that gives the ship orders. The rank does not
    // change the shooting skill.
    void setPilot(PilotRank rank);
    PilotRank pilot() const { return m_pilot; }
    // The stations in the order of the hull (see CrewVoxel::station); a gunner without an entry shoots with the
    // ship's skill.
    void setStations(std::vector<StationAi> stations) { m_stations = std::move(stations); }
    void setFleet(const std::shared_ptr<FleetCommander>& fleet);
    const FightTaskImplementation& behavior() const { return *m_task; }

protected:
    std::unique_ptr<FightTaskImplementation> m_task;
    AiArchetype m_archetype;
    PilotRank m_pilot = PilotRank::Regular;
    ShootingController m_shooting;
    std::vector<StationAi> m_stations;
    float m_engagementRange = 0.0f;
    bool m_engaged = true;
    glm::vec2 m_lastIntegrity{-1.0f};

    bool shouldEngage();
    std::vector<ShootingSkill> gunners();
    glm::vec2 integrity();
};
