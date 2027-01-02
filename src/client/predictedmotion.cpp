#include "predictedmotion.h"

#include <algorithm>
#include <cmath>

#include <glm/gtx/quaternion.hpp>

#include "utils/simulationtickrunner.h"

using voxellancer::protocol::EntitySnapshot;

namespace {
    constexpr float CorrectionSeconds = 0.12f;
    constexpr float JumpDistance = 40.0f;   // A correction this far is a new place, not an error.
    constexpr double ResyncTicks = 6.0;
    constexpr double DriftShare = 0.15, MaxSlew = 0.1;

    const glm::quat NoTurn(1, 0, 0, 0);

    EntitySnapshot between(const EntitySnapshot& from, const EntitySnapshot& to, float share) {
        EntitySnapshot result = to;
        result.position = glm::mix(from.position, to.position, share);
        result.orientation = glm::normalize(glm::slerp(from.orientation, to.orientation, share));
        result.directionalVelocity = glm::mix(from.directionalVelocity, to.directionalVelocity, share);
        result.angularVelocity = glm::mix(from.angularVelocity, to.angularVelocity, share);
        return result;
    }
}

void PredictedMotion::reset() {
    *this = PredictedMotion();
}

std::optional<EntitySnapshot> PredictedMotion::advance(
    std::uint64_t snapshotTick, float deltaSec, const Predict& predict) {
    const double ideal = static_cast<double>(snapshotTick) + Lead;
    const bool corrected = m_shown && snapshotTick != m_snapshotTick;
    if (!m_shown || std::abs(ideal - m_tick) > ResyncTicks) {
        m_tick = ideal;
        m_drift = 0;
    } else {
        // Uneven arrivals only change the pace of the clock; it never jumps.
        m_tick += static_cast<double>(deltaSec) * SimulationTickRunner::TickRate *
            (1.0 + std::clamp(m_drift * 0.1, -MaxSlew, MaxSlew));
        if (corrected) m_drift += (ideal - m_tick - m_drift) * DriftShare;
    }
    m_snapshotTick = snapshotTick;
    m_tick = std::clamp(m_tick, static_cast<double>(snapshotTick), static_cast<double>(snapshotTick + MaxLead));

    const auto whole = std::min(static_cast<std::uint64_t>(m_tick), snapshotTick + MaxLead - 1);
    const auto from = predict(whole), to = predict(whole + 1);
    if (!from || !to) {
        reset();
        return std::nullopt;
    }
    EntitySnapshot result = between(*from, *to, static_cast<float>(m_tick - static_cast<double>(whole)));

    if (corrected) {
        // Go on from where the ship was heading.
        m_offset = m_shown->position + m_shown->directionalVelocity * deltaSec - result.position;
        m_turn = glm::quat(m_shown->angularVelocity * deltaSec) * m_shown->orientation * glm::inverse(result.orientation);
        if (m_turn.w < 0) m_turn = -m_turn;
        if (glm::length(m_offset) > JumpDistance) {
            m_offset = glm::vec3(0);
            m_turn = NoTurn;
        }
    }
    const float keep = std::exp(-deltaSec / CorrectionSeconds);
    m_offset *= keep;
    m_turn = glm::normalize(glm::slerp(NoTurn, m_turn, keep));
    result.position += m_offset;
    result.orientation = glm::normalize(m_turn * result.orientation);
    m_shown = result;
    return result;
}
