#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "equipment/enginestate.h"
#include "protocol/serverprotocol.h"

// Turns a player's input into engine power. The server simulates with it and the client predicts
// with it, so both must use this one conversion or predicted ships drift and snap back.
inline float normalizedAxis(std::int16_t value) {
    const float divisor = value < 0 ? 32768.0f : 32767.0f;
    return glm::clamp(static_cast<float>(value) / divisor, -1.0f, 1.0f);
}

inline EngineState engineStateFor(const voxellancer::protocol::InputCommand& command) {
    glm::vec3 directional(
        normalizedAxis(command.moveX),
        normalizedAxis(command.moveY),
        normalizedAxis(command.moveZ));
    glm::vec3 angular(
        normalizedAxis(command.aimX),
        normalizedAxis(command.aimY),
        normalizedAxis(command.roll));
    if (glm::length(directional) > 1.0f) {
        directional = glm::normalize(directional);
    }
    if (glm::length(angular) > 1.0f) {
        angular = glm::normalize(angular);
    }
    return EngineState(directional, angular);
}
