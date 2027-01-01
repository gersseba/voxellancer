#include "hardpointaimhelper.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "equipment/weapon.h"
#include "equipment/hardpoint.h"
#include "equipment/weapons/gun.h"

#include "physics/physics.h"

#include "utils/safenormalize.h"

#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/voxelaimselection.h"

#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"


HardpointAimHelper::HardpointAimHelper(Hardpoint* hardpoint, WorldObject* targetObject,
    bool accountForSpawnOffset, bool aimAtVoxel, const std::optional<glm::ivec3>& cell):
    m_hardpoint(hardpoint),
    m_targetObject(targetObject),
    m_bulletSpeed(0.0f),
    m_hitable(false),
    m_aimed(false),
    m_bulletLifetime(0.0f)
{
    assert(m_hardpoint->weapon());

    Gun& gun = dynamic_cast<Gun&>(*m_hardpoint->weapon().get());

    m_hardpointPosition = m_hardpoint->voxel()->position();

    m_targetPosition = m_targetObject->transform().position();
    if (aimAtVoxel) {
        VoxelAimSelection selection(cell ? glm::vec3(*cell) : m_targetObject->transform().center());
        if (cell && m_targetObject->voxel(*cell)) {
            selection.consider(*cell);
        } else {
            for (const auto& entry : m_targetObject->voxelMap()) selection.consider(entry.first);
        }
        if (selection.cell())
            m_targetOffset = m_targetObject->transform().applyTo(glm::vec3(*selection.cell())) - m_targetPosition;
        else
            m_hasTargetPoint = false;
    }
    m_targetSpeed = m_targetObject->physics().speed().directional();
    m_targetAngularSpeed = m_targetObject->physics().speed().angular();
    m_targetSpeed -= m_hardpoint->components()->worldObject()->physics().speed().directional();
    m_bulletSpeed = gun.bulletSpeed();
    m_bulletLifetime = gun.bulletLifetime();
    m_bulletRange = gun.profile().range;
    m_spawnOffset = accountForSpawnOffset ? gun.bulletSpawnOffset() : 0.0f;
}

void HardpointAimHelper::aim() {
    m_aimed = true;
    if (!m_hasTargetPoint) return;
    const auto hit = intercept(m_hardpointPosition, m_targetPosition, m_targetOffset, m_targetSpeed,
        m_targetAngularSpeed, m_bulletSpeed, m_bulletLifetime, m_bulletRange, m_spawnOffset);
    m_hitable = hit.has_value();
    if (!hit) return;
    m_point = hit->point;
    m_direction = safeNormalize(m_point - m_hardpointPosition, glm::vec3(0.0f, 0.0f, -1.0f));
}

glm::quat HardpointAimHelper::rotationIn(const glm::vec3& angularVelocity, float time) {
    const float rate = glm::length(angularVelocity);
    return rate > 1e-6f ? glm::angleAxis(rate * time, angularVelocity / rate) : glm::quat(1, 0, 0, 0);
}

std::optional<HardpointAimHelper::Intercept> HardpointAimHelper::intercept(const glm::vec3& muzzle,
    const glm::vec3& center, const glm::vec3& offset, const glm::vec3& relativeVelocity,
    const glm::vec3& angularVelocity, float speed, float lifetime, float range, float spawnOffset) {
    // The turn depends on the flight time and the other way round. Hulls turn much slower than
    // projectiles fly, so this settles within a few rounds.
    constexpr int MaxRounds = 8;
    std::optional<float> time;
    glm::vec3 turned = offset;
    for (int round = 0; round < MaxRounds; ++round) {
        const auto next = interceptTime(muzzle, center + turned, relativeVelocity,
            speed, lifetime, range, spawnOffset);
        if (!next) return std::nullopt;
        const bool settled = time && std::abs(*next - *time) < 1e-5f;
        time = next;
        if (settled || angularVelocity == glm::vec3(0.0f) || offset == glm::vec3(0.0f)) break;
        turned = rotationIn(angularVelocity, *time) * offset;
    }
    return Intercept{center + turned + relativeVelocity * *time, *time};
}

std::optional<glm::vec3> HardpointAimHelper::interceptPoint(const glm::vec3& muzzle,
    const glm::vec3& targetPosition, const glm::vec3& relativeVelocity,
    float speed, float lifetime, float range, float spawnOffset) {
    const auto time = interceptTime(muzzle, targetPosition, relativeVelocity,
        speed, lifetime, range, spawnOffset);
    if (!time) return std::nullopt;
    return targetPosition + relativeVelocity * *time;
}

std::optional<float> HardpointAimHelper::interceptTime(const glm::vec3& muzzle,
    const glm::vec3& targetPosition, const glm::vec3& relativeVelocity,
    float speed, float lifetime, float range, float spawnOffset) {
    if (speed <= 0) return std::nullopt;
    const glm::dvec3 offset = glm::dvec3(targetPosition)-glm::dvec3(muzzle);
    const glm::dvec3 velocity(relativeVelocity);
    const double a = glm::dot(velocity,velocity)-double(speed)*speed;
    // At impact the target's relative distance is spawnOffset + speed * time.
    const double b = 2*(glm::dot(offset,velocity)-double(spawnOffset)*speed);
    const double c = glm::dot(offset,offset)-double(spawnOffset)*spawnOffset;
    double time = std::numeric_limits<double>::infinity();
    if (c < 0.000001) return std::nullopt;
    if (std::abs(a) < 0.000001) {
        if (std::abs(b) >= 0.000001 && -c/b > 0) time = -c/b;
    } else {
        const double discriminant = b*b-4*a*c;
        if (discriminant >= 0) {
            const double root = std::sqrt(discriminant);
            for (double candidate : {(-b-root)/(2*a),(-b+root)/(2*a)})
                if (candidate > 0) time = std::min(time,candidate);
        }
    }
    if (!std::isfinite(time) || time > lifetime || time*speed > range) return std::nullopt;
    return static_cast<float>(time);
}

bool HardpointAimHelper::isHittable() {
    if(!m_aimed) {
        aim();
    }
    return m_hitable;
}

const glm::vec3& HardpointAimHelper::direction() {
    if(!m_aimed) {
        aim();
    }
    return m_direction;
}

const glm::vec3& HardpointAimHelper::point() {
    if(!m_aimed) {
        aim();
    }
    return m_point;
}

float HardpointAimHelper::bulletTravelTime(const glm::vec3& point) {
    float distance = glm::length(point - m_hardpointPosition);
    return distance / m_bulletSpeed;
}

glm::vec3 HardpointAimHelper::targetPositionIn(float deltaSec) {
    return m_targetPosition + m_targetSpeed * deltaSec;
}

