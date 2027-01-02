#pragma once

#include <cmath>

#include <glm/glm.hpp>

namespace conquest::mapspace {

// The map is a flat XZ plane seen from straight above (screen up is -Z). The sun is the origin
// of the simulation; the 3D scene and the 2D overlay share this layout, so a map position
// lands on the same pixel in both.
constexpr glm::vec2 Center(0.5f, 0.48f);
// Screen heights per map unit: an inner orbit (radius 1) spans 0.31 of the screen height.
constexpr float Scale = 0.31f;
// The map shows between the title bar and the bar of hints (screen UV).
constexpr float MapTop = 0.10f, MapBottom = 0.855f;
constexpr float CameraHeight = 1000.0f;
constexpr float FovyDegrees = 60.0f;

// The camera on the map: the map position shown at the screen centre and a magnification.
struct Frame {
    glm::vec2 center{0};
    float zoom = 1.0f;
};

// Screen UV (0..1, y down) of a map position.
inline glm::vec2 toScreen(glm::vec2 point, float aspect, const Frame& frame = {}) {
    const glm::vec2 local = (point - frame.center) * frame.zoom;
    return {Center.x + local.x * Scale / aspect, Center.y + local.y * Scale};
}

inline glm::vec2 fromScreen(glm::vec2 screen, float aspect, const Frame& frame = {}) {
    return glm::vec2((screen.x - Center.x) * aspect / Scale, (screen.y - Center.y) / Scale) / frame.zoom + frame.center;
}

// Map units to 3D scene units, independent of the window shape: one screen height at the plane
// is 2 * CameraHeight * tan(fovy / 2).
inline float unit() { return Scale * 2.0f * CameraHeight * std::tan(glm::radians(FovyDegrees) * 0.5f); }

// The camera looks at the middle of the screen, the map is centred a little above it.
inline glm::vec3 centerOffset() { return {(Center.x - 0.5f) * unit() / Scale, 0.0f, (Center.y - 0.5f) * unit() / Scale}; }

struct FrameChange {
    float scale;
    glm::vec3 translation;
};

inline FrameChange change(const Frame& from, const Frame& to) {
    const glm::vec2 shift = (from.center - to.center) * (to.zoom * unit());
    const float scale = to.zoom / from.zoom;
    return {scale, glm::vec3(shift.x, 0.0f, shift.y) + centerOffset() * (1.0f - scale)};
}

// Position in the 3D scene. The camera never moves; zooming scales the scene about the map centre.
inline glm::vec3 toWorld(glm::vec2 point, const Frame& frame = {}) {
    const glm::vec2 local = (point - frame.center) * frame.zoom * unit();
    return glm::vec3(local.x, 0.0f, local.y) + centerOffset();
}

}
