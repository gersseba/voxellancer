#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <glm/vec3.hpp>

// What a crew member does aboard. Every one has a station in the hull: a crew voxel whose group is the role.
enum class CrewRole : std::uint8_t { Captain, Gunner, Engineer, Navigator, Tactician };
constexpr std::array<const char*, 5> CrewRoleNames{"CAPTAIN", "GUNNER", "ENGINEER", "NAVIGATOR", "TACTICIAN"};
constexpr std::size_t CrewRoleCount = CrewRoleNames.size();

// The stations of a hull are numbered by role, then by cell (x, y, z). The campaign assigns its crew to these numbers
// and the combat layer takes them over, so both mean the same voxel.
inline bool stationBefore(CrewRole roleA, const glm::ivec3& a, CrewRole roleB, const glm::ivec3& b) {
    if (roleA != roleB) return roleA < roleB;
    return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
}
