#pragma once

#include <cmath>
#include <cstdint>

namespace conquest {

// The campaign's clock. A year is one revolution of HAVEN, the home planet of the civilisation,
// around the sun; recurring payments (crew wages, later taxes) are tied to it. It counts world
// time, which only runs while the player sails the map.
constexpr float YearSeconds = 300.0f;
constexpr float YearsPerHour = 3600.0f / YearSeconds;

inline std::uint32_t yearOf(float worldTime) {
    return worldTime > 0 ? static_cast<std::uint32_t>(std::floor(worldTime / YearSeconds)) : 0u;
}
// 0..1 through the current year.
inline float yearProgress(float worldTime) {
    const float year = worldTime / YearSeconds;
    return year > 0 ? year - std::floor(year) : 0.0f;
}

}
