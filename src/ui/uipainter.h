#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <glow/ref_ptr.h>
#include <glm/glm.hpp>

#include "etc/contextdependant.h"
#include "ui/voxelfontconstants.h"

namespace glow { class Program; class Buffer; class Texture; class VertexArrayObject; }
class ScreenQuad;

// Screen-space primitives shared by HUDs. Bounds are normalized, with the origin at top left.
class UiPainter final : public ContextDependant {
public:
    UiPainter();
    ~UiPainter();

    // Issue primitives inside the callback; the surrounding GL state is restored afterward.
    void draw(const std::function<void()>& content);
    void clipped(glm::vec4 bounds, const std::function<void()>& content);
    float aspect() const { return m_aspect; }
    // For 3D content inside a screen: the bounds become the viewport, with a fresh depth buffer.
    // Usable outside of draw(); the surrounding GL state is restored afterward.
    static void viewport(glm::vec4 bounds, const std::function<void()>& content);

    void rectangle(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void outline(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void bar(glm::vec4 bounds, float fraction, glm::vec3 color);
    void text(const std::string& value, glm::vec2 position, float height, glm::vec3 color,
        float width = 1.0f, FontAlign align = FontAlign::LEFT);
    void brackets(glm::vec2 center, float halfHeight, glm::vec3 color);
    void arrow(glm::vec2 position, float size, glm::vec3 color);
    void crosshair(glm::vec2 position, float size, glm::vec3 color);
    // Every two points form a line, in clip space (-1..1, y up).
    void lines(const std::vector<glm::vec2>& points, glm::vec4 color);
    // A filled convex shape, its corners in order and in the coordinates of the bounds above.
    void polygon(const std::vector<glm::vec2>& corners, glm::vec3 color, float opacity = 1.0f);
    // Station art filling the bounds, cropped instead of stretched so its voxel blocks stay square.
    void background(glow::Texture& texture, glm::vec4 bounds);
    // One tile of an image that is divided into equal columns and rows.
    void tile(glow::Texture& texture, glm::vec4 bounds, glm::ivec2 tile, glm::ivec2 tiles);

    // Both throw when the image cannot be loaded.
    static glow::ref_ptr<glow::Texture> loadBackground(const std::string& path);
    static glow::ref_ptr<glow::Texture> loadIcons(const std::string& path);

private:
    float m_aspect = 1.6f;
    std::unique_ptr<ScreenQuad> m_quad;
    glow::ref_ptr<glow::Program> m_panel, m_wire, m_backgroundProgram;
    glow::ref_ptr<glow::Buffer> m_buffer;
    glow::ref_ptr<glow::VertexArrayObject> m_array;

    void initialize();
    void primitives(const std::vector<glm::vec2>& points, glm::vec4 color, unsigned mode);
    void image(glow::Texture& texture, glm::vec4 bounds, glm::vec2 uvScale, glm::vec2 uvCenter);
    void beforeContextDestroy() override;
    void afterContextRebuild() override {}
};
