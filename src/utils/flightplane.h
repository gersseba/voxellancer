#pragma once

#include <glm/gtc/quaternion.hpp>

#include "equipment/enginepower.h"
#include "equipment/enginestate.h"
#include "geometry/speed.h"

namespace FlightPlane {
    glm::vec3 project(const glm::vec3& position);
    glm::quat leveledOrientation(const glm::quat& orientation);

    EngineState playerInput(const EngineState& input, const glm::quat& orientation,
        const Speed& speed, const EnginePower& power, float mass,
        float angularDampening, bool suspended);
    EngineState cruiseInput(const EngineState& input, const glm::vec3& position,
        const glm::quat& orientation, const Speed& speed, const EnginePower& power,
        float mass, float directionalDampening, float angularDampening);
}
