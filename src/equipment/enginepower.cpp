#include "enginepower.h"

#include "property/property.h"


EnginePower::EnginePower():
    EnginePower(glm::vec4(0.0f), glm::vec3(0.0f))
{
}

EnginePower::EnginePower(const glm::vec4& directional, const glm::vec3& angular):
    m_directional(directional),
    m_angular(angular)
{
}

const glm::vec4& EnginePower::directional() const {
    return m_directional;
}

void EnginePower::setDirectional(const glm::vec4& directional) {
    m_directional = directional;
}

const glm::vec3& EnginePower::angular() const {
    return m_angular;
}

void EnginePower::setAngular(const glm::vec3& angular) {
    m_angular = angular;
}

Acceleration EnginePower::accelerationAt(const EngineState& engineState) {
    return Acceleration(
        glm::vec3(m_directional.x, m_directional.y, engineState.directional().z < 0 ? m_directional.z : m_directional.w) * engineState.directional(),
        m_angular * engineState.angular()
    );
}

EnginePower& EnginePower::operator+=(const EnginePower& other) {
    m_directional += other.directional();
    m_angular += other.angular();
    return *this;
}

EnginePower EnginePower::fromProperties(const std::string& prefix) {
    return EnginePower(
        Property<glm::vec4>::get(prefix + ".directionalAcceleration"),
        Property<glm::vec3>::get(prefix + ".angularAcceleration")
    );
}


bool ShipHandling::defined() const {
    return maxSpeed > 0.0f && turnRate > 0.0f;
}

float ShipHandling::directionalDampening() const {
    return acceleration / maxSpeed;
}

EnginePower ShipHandling::power(float thrustSum, std::size_t engineSlots, float mass,
        float angularDampening) const {
    if (!defined() || engineSlots == 0) {
        return EnginePower();
    }
    // Lateral and reverse thrust keep the proportions of the standard engine.
    static const glm::vec4 shape(0.25f, 0.25f, 1.0f, 0.15f);
    const float share = thrustSum / static_cast<float>(engineSlots);
    const float linear = acceleration * mass * share;
    const float angular = turnRate * angularDampening * mass * share;
    return EnginePower(shape * linear, glm::vec3(angular));
}

ShipHandling ShipHandling::fromProperties(const std::string& shipKey) {
    ShipHandling handling;
    handling.maxSpeed = Property<float>::get(shipKey + ".general.maxSpeed", 0.0f);
    // Without an authored acceleration the hull keeps the global dampening.
    handling.acceleration = Property<float>::get(shipKey + ".general.acceleration",
        handling.maxSpeed * Property<float>::get("physics.globalDirectionalDampening"));
    handling.turnRate = glm::radians(Property<float>::get(shipKey + ".general.turnRate", 0.0f));
    return handling;
}

float ShipHandling::engineThrust(const std::string& engineKey) {
    return Property<float>::get(engineKey + ".general.thrust", 1.0f);
}
