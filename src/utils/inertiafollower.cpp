#include "inertiafollower.h"

#include <cassert>
#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace {
    // Axis times angle, the short way round.
    glm::vec3 turnBetween(const glm::quat& from, const glm::quat& to) {
        glm::quat turn = glm::normalize(to * glm::inverse(from));
        if (turn.w < 0.0f) turn = -turn;
        const glm::vec3 axis(turn.x, turn.y, turn.z);
        const float length = glm::length(axis);
        return length > 1e-6f ? axis / length * 2.0f * std::atan2(length, turn.w) : axis * 2.0f;
    }

    glm::quat turned(const glm::vec3& turn) {
        const float angle = glm::length(turn);
        return angle > 1e-6f ? glm::angleAxis(angle, turn / angle) : glm::quat(1, 0, 0, 0);
    }
}

InertiaFollower::InertiaFollower(float directionalInertia, float angularInertia):
    m_directionalInertia(directionalInertia),
    m_angularInertia(angularInertia)
{
    assert(directionalInertia >= 0 && directionalInertia <= 100 && angularInertia >= 0 && angularInertia <= 100);
}

const glm::vec3& InertiaFollower::position() const {
    return m_position;
}

void InertiaFollower::setPosition(const glm::vec3& position) {
    m_position = position;
}

const glm::quat& InertiaFollower::orientation() const {
    return m_orientation;
}

void InertiaFollower::setOrientation(const glm::quat& orientation) {
    m_orientation = orientation;
}

void InertiaFollower::setInertia(float directional, float angular) {
    assert(directional >= 0 && directional <= 100 && angular >= 0 && angular <= 100);
    m_directionalInertia = directional;
    m_angularInertia = angular;
}

// Exact for a target that moves evenly during the frame: the distance kept to a moving target then depends only on its
// speed. Mixing by the frame time instead would let every uneven frame show as a small jump of the target.
void InertiaFollower::follow(const glm::vec3& targetPosition, const glm::quat& targetOrientation, float deltaSec) {
    if (deltaSec <= 0.0f) return;
    const glm::vec3 previousPosition = m_targetPosition.value_or(targetPosition);
    const glm::quat previousOrientation = m_targetOrientation.value_or(targetOrientation);
    m_targetPosition = targetPosition;
    m_targetOrientation = targetOrientation;

    if (m_directionalInertia <= 0.0f) {
        m_position = targetPosition;
    } else if (m_directionalInertia < 100.0f) {
        const float rate = 100.0f - m_directionalInertia;
        const glm::vec3 lag = (targetPosition - previousPosition) / (deltaSec * rate);
        m_position = targetPosition - lag + (m_position - previousPosition + lag) * std::exp(-rate * deltaSec);
    }
    if (m_angularInertia <= 0.0f) {
        m_orientation = targetOrientation;
    } else if (m_angularInertia < 100.0f) {
        const float rate = 100.0f - m_angularInertia;
        const glm::vec3 lag = turnBetween(previousOrientation, targetOrientation) / (deltaSec * rate);
        const glm::vec3 behind = turnBetween(previousOrientation, m_orientation);
        const glm::vec3 turn = (behind + lag) * std::exp(-rate * deltaSec) - lag;
        m_orientation = glm::normalize(turned(turn) * targetOrientation);
    }
}
