#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <optional>


class Hardpoint;
class Vpxel;
class WorldObject;

/**
 * Identifies the direction a hardpoint must shoot to hit a moving WorldObject
 * given the direction and the speed of this other WorldObject doesn't change too
 * much
 */
class HardpointAimHelper {
public:
    HardpointAimHelper(Hardpoint* hardpoint, WorldObject* targetObject,
        bool accountForSpawnOffset = false, bool aimAtVoxel = false,
        const std::optional<glm::ivec3>& cell = std::nullopt); // Or the survivor nearest to it; default: nearest the center.

    struct Intercept {
        glm::vec3 point;
        float time;
    };
    // Meets a point that sits at the offset from the center of a moving, turning target.
    static std::optional<Intercept> intercept(const glm::vec3& muzzle,
        const glm::vec3& center, const glm::vec3& offset, const glm::vec3& relativeVelocity,
        const glm::vec3& angularVelocity, float speed, float lifetime, float range,
        float spawnOffset = 0.0f);
    // The world space turn of a target within the time.
    static glm::quat rotationIn(const glm::vec3& angularVelocity, float time);
    static std::optional<glm::vec3> interceptPoint(const glm::vec3& muzzle,
        const glm::vec3& targetPosition, const glm::vec3& relativeVelocity,
        float speed, float lifetime, float range, float spawnOffset = 0.0f);

    void aim();

    /**
     * For some reason it might be impossible to hit the target
     * (e.g. ship faster than bullet, target out of range) then this will return false.
     * direction() and point() are invalid then.
     */
    bool isHittable();

    const glm::vec3& direction();
    const glm::vec3& point();


protected:
    static std::optional<float> interceptTime(const glm::vec3& muzzle,
        const glm::vec3& targetPosition, const glm::vec3& relativeVelocity,
        float speed, float lifetime, float range, float spawnOffset);
    float bulletTravelTime(const glm::vec3& point);
    glm::vec3 targetPositionIn(float deltaSec);
    float bulletSpeedInDirection(const glm::vec3& direction);


protected:
    Hardpoint* m_hardpoint;
    WorldObject* m_targetObject;

    bool m_aimed;

    glm::vec3 m_hardpointPosition;

    glm::vec3 m_targetPosition;
    glm::vec3 m_targetOffset{0.0f}; // Of the aimed voxel from the target's center.
    glm::vec3 m_targetAngularSpeed{0.0f};
    glm::vec3 m_targetSpeed;

    float m_bulletSpeed;
    float m_bulletLifetime;
    float m_bulletRange;
    float m_spawnOffset;

    bool m_hitable;
    bool m_hasTargetPoint = true;

    glm::vec3 m_direction;
    glm::vec3 m_point;
};

