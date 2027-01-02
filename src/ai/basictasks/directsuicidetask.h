#pragma once
#include <optional>
#include <set>

#include "glm/glm.hpp"

#include "ai/aitask.h"
#include "equipment/gear.h"
#include "utils/handle/handle.h"


class BoardComputer;
class WorldObject;

class DirectSuicideTask : public AiTask {
public:
    // A seeker mod makes it steer for a module of the target instead of its middle.
    DirectSuicideTask(BoardComputer* boardComputer, WorldObject* target, gear::Mod seeker = gear::Mod::None);

    void setTarget(WorldObject* target);

    virtual void update(float deltaSec) override;
    bool inCombat() const override { return m_target.valid(); }


protected:
    // Where it steers, `seconds` from now; the target must be valid.
    glm::vec3 aimPoint(float seconds);

    Handle<WorldObject> m_target;
    gear::Mod m_seeker;
    std::optional<glm::ivec3> m_module;
};

