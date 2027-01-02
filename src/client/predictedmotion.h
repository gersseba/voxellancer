#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include "protocol/serverprotocol.h"

/**
 * Smooth motion of the own ship between snapshots. The server sends the ship every other tick; drawing each prediction
 * as it comes makes the ship step while the camera glides after it. This runs a clock between the snapshots, samples
 * the prediction at fractions of a tick, and blends out what a new snapshot corrects instead of jumping to it.
 */
class PredictedMotion {
public:
    // Ticks the clock is ahead of a snapshot when it arrives, and the furthest it may run from it.
    static constexpr double Lead = 1.0;
    static constexpr std::uint64_t MaxLead = 4;

    // The ship as predicted for the end of a simulation tick.
    using Predict = std::function<std::optional<voxellancer::protocol::EntitySnapshot>(std::uint64_t tick)>;

    std::optional<voxellancer::protocol::EntitySnapshot> advance(
        std::uint64_t snapshotTick, float deltaSec, const Predict& predict);
    void reset();

private:
    std::optional<voxellancer::protocol::EntitySnapshot> m_shown;
    std::uint64_t m_snapshotTick = 0;
    double m_tick = 0;
    double m_drift = 0;     // Ticks the clock lags behind the snapshots, averaged over their arrivals.
    glm::vec3 m_offset{0};
    glm::quat m_turn{1, 0, 0, 0};
};
