#pragma once

#include <glm/glm.hpp>

// Puts cells in a fixed order, for results that must not depend on how a container is laid out.
inline bool cellLess(const glm::ivec3& a, const glm::ivec3& b) {
    return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
}
