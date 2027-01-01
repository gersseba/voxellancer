#include "leadaim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <unordered_map>

#include "geometry/voxelray.h"
#include "property/property.h"
#include "utils/vec3hash.h"
#include "voxel/voxelcluster.h"

AimMode aimMode() {
    // Not the static Property::get, which misses changes made in the settings menu.
    return Property<std::string>("gameplay.aimMode", "GHOST").get() == "DIRECT" ?
        AimMode::Direct : AimMode::Ghost;
}

std::optional<HullPick> pickHullVoxel(const VoxelCluster& hull, const HullPose& pose,
    const glm::vec3& origin, const glm::vec3& direction, float margin) {
    // In the grid of the hull all voxels are unit cubes; distances scale back afterwards.
    const glm::vec3 from = pose.toCell(origin);
    const glm::vec3 along = glm::normalize(glm::inverse(pose.orientation) * direction);
    std::optional<HullPick> hit, close;
    float smallest = std::tan(margin);
    for (const auto& entry : hull.voxelMap()) {
        const glm::vec3 offset = glm::vec3(entry.first) - from;
        const float depth = glm::dot(offset, along);
        if (depth <= 0) continue;
        const float aside = glm::length(offset - along * depth);
        constexpr float HalfDiagonal = 0.8661f;
        if (aside <= HalfDiagonal) {
            const auto interval = voxelRayInterval(from, along, glm::vec3(0), glm::quat(1, 0, 0, 0),
                1.0f, glm::vec3(0), entry.first, std::numeric_limits<float>::max());
            if (interval && (!hit || interval->x < hit->distance))
                hit = HullPick{entry.first, interval->x, true};
        }
        const float miss = std::max(0.0f, aside - 0.5f) / depth;
        if (!hit && miss < smallest) {
            smallest = miss;
            close = HullPick{entry.first, depth, false};
        }
    }
    auto& result = hit ? hit : close;
    if (result) result->distance *= pose.scale;
    return result;
}

void HullOutline::update(const VoxelCluster& hull, std::uint64_t revision) {
    if (m_hull == &hull && m_revision == revision && m_voxelCount == hull.voxelCount()) return;
    m_hull = &hull;
    m_revision = revision;
    m_voxelCount = hull.voxelCount();
    m_edges.clear();
    m_occupied.clear();
    m_size = glm::ivec3(0);
    if (hull.voxelMap().empty()) return;

    m_lower = hull.voxelMap().begin()->first;
    glm::ivec3 upper = m_lower;
    for (const auto& entry : hull.voxelMap()) {
        m_lower = glm::min(m_lower, entry.first);
        upper = glm::max(upper, entry.first);
    }
    m_size = upper - m_lower + 1;
    m_occupied.resize(static_cast<std::size_t>(m_size.x) * m_size.y * m_size.z);
    for (const auto& entry : hull.voxelMap()) {
        const glm::ivec3 cell = entry.first - m_lower;
        m_occupied[(static_cast<std::size_t>(cell.z) * m_size.y + cell.y) * m_size.x + cell.x] = true;
    }

    // An edge is keyed by its middle in half cells: two faces of the hull share it, or four where
    // voxels touch diagonally.
    std::unordered_map<glm::ivec3, std::vector<glm::ivec3>> faces;
    std::unordered_map<glm::ivec3, glm::ivec3> directions;
    for (const auto& entry : hull.voxelMap()) {
        for (int axis = 0; axis < 3; ++axis) for (int side : {-1, 1}) {
            glm::ivec3 normal(0);
            normal[axis] = side;
            if (occupied(entry.first + normal)) continue;
            for (int across = 0; across < 3; ++across) for (int end : {-1, 1}) {
                if (across == axis) continue;
                glm::ivec3 middle = entry.first * 2 + normal;
                middle[across] += end;
                glm::ivec3 direction(0);
                direction[3 - axis - across] = 1;
                faces[middle].push_back(normal);
                directions[middle] = direction;
            }
        }
    }
    for (const auto& entry : faces) {
        const auto& normals = entry.second;
        const auto other = std::find_if(normals.begin(), normals.end(),
            [&](const auto& normal) { return normal != normals.front(); });
        if (other == normals.end()) continue; // Within a flat side.
        const glm::vec3 middle = glm::vec3(entry.first) * 0.5f;
        const glm::vec3 half = glm::vec3(directions[entry.first]) * 0.5f;
        if (normals.size() == 2) {
            m_edges.push_back({middle - half, middle + half, {glm::vec3(normals[0]), glm::vec3(normals[1])}});
        } else {
            // Diagonal neighbours: any two faces at a right angle can form the rim.
            for (std::size_t a = 0; a < normals.size(); ++a)
                for (std::size_t b = a + 1; b < normals.size(); ++b)
                    if (glm::dot(glm::vec3(normals[a]), glm::vec3(normals[b])) == 0)
                        m_edges.push_back({middle - half, middle + half,
                            {glm::vec3(normals[a]), glm::vec3(normals[b])}});
        }
    }
}

bool HullOutline::occupied(const glm::ivec3& position) const {
    const glm::ivec3 cell = position - m_lower;
    if (glm::any(glm::lessThan(cell, glm::ivec3(0))) ||
        glm::any(glm::greaterThanEqual(cell, m_size))) return false;
    return m_occupied[(static_cast<std::size_t>(cell.z) * m_size.y + cell.y) * m_size.x + cell.x];
}

// Whether the line of sight through the point meets the hull, in front of the point or behind it.
bool HullOutline::covered(const glm::vec3& eye, const glm::vec3& point) const {
    const glm::vec3 direction = glm::normalize(point - eye);
    const glm::vec3 lower = glm::vec3(m_lower) - 0.5f, upper = lower + glm::vec3(m_size);
    float enter = 0, exit = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-8f) {
            if (eye[axis] < lower[axis] || eye[axis] > upper[axis]) return false;
            continue;
        }
        const float a = (lower[axis] - eye[axis]) / direction[axis];
        const float b = (upper[axis] - eye[axis]) / direction[axis];
        enter = std::max(enter, std::min(a, b));
        exit = std::min(exit, std::max(a, b));
    }
    if (enter >= exit) return false;

    const glm::vec3 start = eye + direction * (enter + 1e-4f);
    glm::ivec3 cell = glm::clamp(glm::ivec3(glm::round(start)), m_lower, m_lower + m_size - 1);
    glm::ivec3 step(0);
    glm::vec3 next(std::numeric_limits<float>::max()), stride(std::numeric_limits<float>::max());
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-8f) continue;
        step[axis] = direction[axis] > 0 ? 1 : -1;
        next[axis] = (cell[axis] + 0.5f * step[axis] - start[axis]) / direction[axis];
        stride[axis] = 1.0f / std::abs(direction[axis]);
    }
    const int steps = m_size.x + m_size.y + m_size.z;
    for (int i = 0; i <= steps; ++i) {
        if (occupied(cell)) return true;
        const int axis = next.x < next.y ? (next.x < next.z ? 0 : 2) : (next.y < next.z ? 1 : 2);
        cell[axis] += step[axis];
        next[axis] += stride[axis];
        if (cell[axis] < m_lower[axis] || cell[axis] >= m_lower[axis] + m_size[axis]) return false;
    }
    return false;
}

std::vector<glm::vec3> HullOutline::lines(const HullPose& pose, const glm::vec3& eye) const {
    std::vector<glm::vec3> result;
    const glm::vec3 viewer = pose.toCell(eye);
    for (const auto& edge : m_edges) {
        const glm::vec3 sight = viewer - edge.from;
        if ((glm::dot(edge.normals[0], sight) > 0) == (glm::dot(edge.normals[1], sight) > 0)) continue;
        // Parts of the hull also have such edges in front of other parts; only the rim is wanted.
        const glm::vec3 outside = (edge.from + edge.to) * 0.5f + (edge.normals[0] + edge.normals[1]) * 0.05f;
        if (covered(viewer, outside)) continue;
        result.push_back(pose.toWorld(edge.from));
        result.push_back(pose.toWorld(edge.to));
    }
    return result;
}
