#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "ai/aitask.h"
#include "ai/doctrine.h"
#include "utils/handle/handle.h"
#include "worldobject/ship.h"


class Ship;
class WorldObject;
class ComponentsInfo;
class FleetCommander;

/**
 *  Base Class for all FightTask variants, e.g. for FighterFightTask
 */
class FightTaskImplementation : public AiTask {
public:
    FightTaskImplementation(BoardComputer* boardComputer, const std::vector<Handle<WorldObject>>& targets);

    virtual void update(float deltaSec) override = 0;

    std::vector<Handle<WorldObject>>& targets();
    virtual void addTarget(const Handle<WorldObject>& targets);
    virtual void setTargets(const std::vector<Handle<WorldObject>>& targets);

    virtual bool isFinished() override = 0;
    bool inCombat() const override;
    WorldObject* primaryTarget();
    virtual bool gunsEnabled() const { return true; }
    // The targets the guns may use, the primary first; null: all of them.
    virtual std::vector<Handle<WorldObject>>* gunTargets() { return nullptr; }
    // Whether guns that could hit the primary target may work on the others.
    virtual bool splitsFire() const { return false; }
    // Only doctrines know pilots and fleets.
    virtual void setPilot(PilotRank) {}
    virtual void setFleet(const std::shared_ptr<FleetCommander>&) {}

protected:
    std::vector<Handle<WorldObject>> m_targets;
    Handle<WorldObject> m_primaryTarget;

    bool updateTargets(std::uint32_t selectionIntervalTicks);
    Handle<WorldObject> nearestTarget(
        std::optional<ShipType> preferredType,
        float maxDistance);
    bool useSharedSquadTarget();
    void setPrimaryTarget(const Handle<WorldObject>& target);
    float targetDistance();

    const ComponentsInfo& componentsInfo();

private:
    std::uint64_t m_nextTargetSelectionTick;
    bool m_targetSelectionInitialized;
    std::uint32_t m_targetSelectionKey;
    std::uint32_t m_targetSelectionCycle;
};
