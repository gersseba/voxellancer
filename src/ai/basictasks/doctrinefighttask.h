#pragma once

#include <memory>

#include "ai/basictasks/fighttaskimplementation.h"
#include "ai/doctrine.h"
#include "ai/fleetcommander.h"

namespace flight { struct Command; }

/**
 * Flies a ship the way its class fights (see Doctrine), as well as its pilot can (see PilotProfile) and following the
 * orders of its fleet, if it has one. All random choices come from the board computer's generator, so they follow
 * the fight seed.
 */
class DoctrineFightTask : public FightTaskImplementation {
public:
    // What the ship is doing right now.
    enum class Phase { Approach, Attack, Break, Extend, Retreat };

    DoctrineFightTask(BoardComputer* boardComputer, const std::vector<Handle<WorldObject>>& targets);

    void update(float deltaSec) override;
    bool isFinished() override;
    std::vector<Handle<WorldObject>>* gunTargets() override { return &m_gunTargets; }
    bool splitsFire() const override;
    void setPilot(PilotRank rank) override;
    void setFleet(const std::shared_ptr<FleetCommander>& fleet) override { m_fleet = fleet; }

    Phase phase() const { return m_phase; }
    // Distance between the hulls the ship wants to fight at: from its guns, doctrine, fleet and temperament.
    float preferredRange() const { return m_range; }

private:
    // The fight as the ship sees it in this update.
    struct View {
        Ship* self;
        Ship* target;
        glm::vec3 position, toTarget;   // toTarget has length 1
        float distance;                 // between the hulls
        float speed;                    // top speed
        float nose;                     // cosine between the nose and the target
    };

    void begin();
    void measureGuns();
    void chooseTarget();
    // One enemy per living gunner.
    std::size_t gunTargetLimit() const;
    float scoreOf(Ship& enemy, const FleetOrder& order) const;
    void updateThreat(float deltaSec);
    void enter(Phase phase, float seconds);
    View look() const;

    flight::Command dogfight(const View& view);
    flight::Command passes(const View& view);
    flight::Command attackRun(const View& view);
    flight::Command escort(const View& view);
    flight::Command holdRange(const View& view);
    flight::Command anchor(const View& view);
    flight::Command runner(const View& view);
    flight::Command hauler(const View& view);
    // Full speed along a curve that reaches the target from the chosen side.
    glm::vec3 approach(const View& view) const;
    glm::vec3 keepRange(const View& view, float range, float speed) const;
    // Away from the enemies, but never so far from the fight that the ship leaves it.
    glm::vec3 flee(const View& view) const;
    // A break or an extension, flattened and bent back so that the fight neither drifts away nor climbs for ever.
    glm::vec3 inArena(const View& view, const glm::vec3& course) const;
    glm::vec3 stationOf(const FleetOrder& order, const Ship& ward) const;
    WorldObject* findCover(const View& view) const;
    float random(float from, float to) const;

    const Doctrine& m_doctrine;
    PilotProfile m_pilot;
    std::shared_ptr<FleetCommander> m_fleet;
    FleetOrder m_order;
    std::vector<Handle<WorldObject>> m_gunTargets;

    bool m_begun = false;
    glm::vec3 m_home{0};
    float m_startVoxels = 1;
    // Temperament: how close this pilot goes and how long it stays on a target.
    float m_boldness = 1, m_patience = 1;

    Phase m_phase = Phase::Approach;
    float m_phaseLeft = 0;
    glm::vec3 m_course{0};      // direction of a break or an extension
    float m_side = 0;           // where the next attack comes from, as an angle around the line to the target
    float m_drift = 1;          // sense of a circle or a sideways drift
    float m_driftLeft = 0;
    float m_time = 0;

    float m_range = 200, m_gunRange = 500;
    Handle<WorldObject> m_ordered;
    bool m_obeys = true;

    Handle<WorldObject> m_threat;
    float m_threatTime = 0;     // how long it has been threatened
    float m_reaction = 0;
    float m_jink = 0, m_jinkLeft = 0;
    float m_retreatBelow = 0;   // hull share of the next retreat
    Handle<WorldObject> m_cover;
};
