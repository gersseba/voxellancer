#include "flightplane.h"

#include <cmath>
#include <stdexcept>

#include <glm/gtx/quaternion.hpp>

namespace {
    const glm::vec3 Up(0, 1, 0);

    glm::vec3 bounded(const glm::vec3& value) {
        const float length = glm::length(value);
        return length > 1.0f ? value / length : value;
    }

    glm::vec3 engineInput(const glm::vec3& acceleration, const glm::vec3& capacity) {
        glm::vec3 input(0);
        for (int axis = 0; axis < 3; ++axis) {
            if (capacity[axis] > 0.0f)
                input[axis] = acceleration[axis] / capacity[axis];
        }
        return bounded(input);
    }

    glm::vec3 leveling(const glm::quat& orientation, const Speed& speed,
        const EnginePower& power, float mass, float angularDampening, bool eased = false) {
        if (mass <= 0.0f) return glm::vec3(0);
        glm::quat error = glm::inverse(orientation) *
            FlightPlane::leveledOrientation(orientation);
        if (error.w < 0.0f) error = -error;
        const glm::vec3 axis(error.x, error.y, error.z);
        const float axisLength = glm::length(axis);
        glm::vec3 desiredVelocity(0);
        if (axisLength > 1e-6f) {
            const float angle = 2.0f * std::atan2(axisLength, error.w);
            desiredVelocity = axis / axisLength *
                glm::min(angle * (eased ? 0.5f : 0.8f), 0.4f);
        }
        const glm::vec3 localVelocity = glm::inverse(orientation) * speed.angular();
        glm::vec3 acceleration = 2.0f * (desiredVelocity - localVelocity);
        if (eased) {
            const float magnitude = glm::length(acceleration);
            if (magnitude > 0.2f) acceleration *= 0.2f / magnitude;
        }
        return engineInput(acceleration + angularDampening * localVelocity,
            power.angular() / mass);
    }
}

glm::vec3 FlightPlane::project(const glm::vec3& position) {
    return glm::vec3(position.x, 0, position.z);
}

glm::quat FlightPlane::leveledOrientation(const glm::quat& orientation) {
    const float length = glm::length(orientation);
    if (!std::isfinite(length) || length <= 1e-6f)
        throw std::invalid_argument("Flight-plane leveling requires a finite, nonzero orientation.");
    const glm::quat normalized = orientation / length;
    glm::vec3 forward = project(normalized * glm::vec3(0, 0, -1));
    if (glm::length(forward) < 1e-4f) {
        // At a vertical heading, the ship's right axis still defines its yaw.
        forward = glm::cross(Up, project(normalized * glm::vec3(1, 0, 0)));
    }
    forward = glm::normalize(forward);
    const glm::vec3 right = glm::normalize(glm::cross(forward, Up));
    return glm::normalize(glm::quat_cast(glm::mat3(right, Up, -forward)));
}

EngineState FlightPlane::playerInput(const EngineState& input,
    const glm::quat& orientation, const Speed& speed, const EnginePower& power,
    float mass, float angularDampening, bool suspended) {
    if (suspended || input.angular() != glm::vec3(0)) return input;
    return EngineState(input.directional(),
        leveling(orientation, speed, power, mass, angularDampening, true));
}

EngineState FlightPlane::cruiseInput(const EngineState& input,
    const glm::vec3& position, const glm::quat& orientation, const Speed& speed,
    const EnginePower& power, float mass, float directionalDampening,
    float angularDampening) {
    if (mass <= 0.0f) return input;
    const glm::vec3 directionalPower(power.directional().x, power.directional().y,
        input.directional().z < 0 ? power.directional().z : power.directional().w);
    glm::vec3 worldAcceleration = orientation *
        (directionalPower * input.directional() / mass);
    const float returnVelocity = glm::clamp(-0.35f * position.y, -10.0f, 10.0f);
    worldAcceleration.y = 1.5f * (returnVelocity - speed.directional().y) +
        directionalDampening * speed.directional().y;
    const glm::vec3 localAcceleration = glm::inverse(orientation) * worldAcceleration;
    const glm::vec3 capacity = glm::vec3(power.directional().x, power.directional().y,
        localAcceleration.z < 0 ? power.directional().z : power.directional().w) / mass;
    glm::vec3 directional = input.directional();
    if (glm::length(capacity) > 0.0f)
        directional = engineInput(localAcceleration, capacity);

    glm::vec3 angular = leveling(orientation, speed, power, mass, angularDampening);
    // Navigation owns yaw; the flight-plane assist owns pitch and roll.
    const glm::vec3 angularCapacity = power.angular() / mass;
    glm::vec3 worldAngular = orientation * (angularCapacity * angular);
    worldAngular.y = (orientation * (angularCapacity * input.angular())).y;
    angular = engineInput(glm::inverse(orientation) * worldAngular, angularCapacity);
    return EngineState(directional, angular);
}
