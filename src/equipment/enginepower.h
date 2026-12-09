#pragma once

#include <cstddef>
#include <string>

#include <glm/glm.hpp>

#include "geometry/acceleration.h"

#include "enginestate.h"


/**
 * Max acceleration per mass an engine - or mutiple engines accumulated -
 * are able to perform.
 *
 * The glm::vec4 is coded like
 * x = max accel in -x and +x direction
 * y = max accel in -y and +y direction
 * z = max accel in -z direction
 * w = max accel in +z direction
 */
class EnginePower {
public:
    EnginePower();
    EnginePower(const glm::vec4& directional, const glm::vec3& angular);

    const glm::vec4& directional() const;
    void setDirectional(const glm::vec4& directional);

    const glm::vec3& angular() const;
    void setAngular(const glm::vec3& angular);

    Acceleration accelerationAt(const EngineState& engineState);

    EnginePower& operator+=(const EnginePower& other);


    static EnginePower fromProperties(const std::string& prefix);


protected:
    glm::vec4 m_directional;
    glm::vec3 m_angular;
};

/**
 * Base handling of a ship hull, authored as general.maxSpeed (units per second
 * straight ahead) and general.turnRate (degrees per second) in its ini. Engines
 * only scale it through their general.thrust rating (default 1), so a better
 * engine makes the same hull faster and the numbers stay meaningful per hull.
 * Hulls without both values keep the raw engine accelerations.
 */
struct ShipHandling {
    float maxSpeed = 0.0f;
    float turnRate = 0.0f; // rad/s

    bool defined() const;
    // Mean thrust of the engine slots times mass and damping gives the terminal speeds.
    EnginePower power(float thrustSum, std::size_t engineSlots, float mass,
        float directionalDampening, float angularDampening) const;

    static ShipHandling fromProperties(const std::string& shipKey);
    static float engineThrust(const std::string& engineKey);
};

