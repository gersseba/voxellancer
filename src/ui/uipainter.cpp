#include "uipainter.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <GL/glew.h>
#include <glow/Buffer.h>
#include <glow/Program.h>
#include <glow/Texture.h>
#include <glow/VertexArrayObject.h>
#include <glow/VertexAttributeBinding.h>

#include "display/rendering/screenquad.h"
#include "display/rendering/shaderloader.h"
#include "resource/ddstexture.h"
#include "ui/uifont.h"

namespace {
    class ClipState {
    public:
        explicit ClipState(glm::vec4 bounds) {
            enabled = glIsEnabled(GL_SCISSOR_TEST);
            glGetIntegerv(GL_SCISSOR_BOX, box);
            GLint viewport[4];
            glGetIntegerv(GL_VIEWPORT, viewport);
            int left = viewport[0] + static_cast<int>(std::floor(bounds.x * viewport[2]));
            int bottom = viewport[1] + static_cast<int>(std::floor((1 - bounds.y - bounds.w) * viewport[3]));
            int right = viewport[0] + static_cast<int>(std::ceil((bounds.x + bounds.z) * viewport[2]));
            int top = viewport[1] + static_cast<int>(std::ceil((1 - bounds.y) * viewport[3]));
            left = std::max(left, enabled ? box[0] : viewport[0]);
            bottom = std::max(bottom, enabled ? box[1] : viewport[1]);
            right = std::min(right, enabled ? box[0] + box[2] : viewport[0] + viewport[2]);
            top = std::min(top, enabled ? box[1] + box[3] : viewport[1] + viewport[3]);
            glEnable(GL_SCISSOR_TEST);
            glScissor(left, bottom, std::max(0, right - left), std::max(0, top - bottom));
        }

        ~ClipState() {
            glScissor(box[0], box[1], box[2], box[3]);
            if (!enabled) glDisable(GL_SCISSOR_TEST);
        }

    private:
        GLboolean enabled;
        GLint box[4];
    };

    class DrawState {
    public:
        DrawState() {
            glGetIntegerv(GL_CURRENT_PROGRAM, &program);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &array);
            glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
            glGetIntegerv(GL_BLEND_SRC_RGB, &sourceRgb);
            glGetIntegerv(GL_BLEND_DST_RGB, &destinationRgb);
            glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha);
            glGetIntegerv(GL_BLEND_DST_ALPHA, &destinationAlpha);
            glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
            glActiveTexture(GL_TEXTURE0);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
            depth = glIsEnabled(GL_DEPTH_TEST);
            blend = glIsEnabled(GL_BLEND);
            cull = glIsEnabled(GL_CULL_FACE);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }

        ~DrawState() {
            glUseProgram(program);
            glBindVertexArray(array);
            glBindBuffer(GL_ARRAY_BUFFER, buffer);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, texture);
            glActiveTexture(activeTexture);
            glBlendFuncSeparate(sourceRgb, destinationRgb, sourceAlpha, destinationAlpha);
            if (depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
            if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
            if (cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        }

    private:
        GLint program, array, buffer, sourceRgb, destinationRgb, sourceAlpha, destinationAlpha,
            activeTexture, texture;
        GLboolean depth, blend, cull;
    };
}

UiPainter::UiPainter(): m_quad(new ScreenQuad()) {}
UiPainter::~UiPainter() = default;

void UiPainter::initialize() {
    m_panel = new glow::Program();
    m_panel->attach(createShaderFromFile(GL_VERTEX_SHADER, "data/shader/hud/hudoverlay.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/hud/hudoverlay.frag"));
    m_wire = new glow::Program();
    m_wire->attach(createShaderFromFile(GL_VERTEX_SHADER, "data/shader/ui/wire.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/ui/wire.frag"));
    m_buffer = new glow::Buffer(GL_ARRAY_BUFFER);
    m_array = new glow::VertexArrayObject();
    auto* binding = m_array->binding(0);
    binding->setAttribute(0);
    binding->setBuffer(m_buffer, 0, sizeof(glm::vec2));
    binding->setFormat(2, GL_FLOAT, GL_FALSE, 0);
    m_array->enable(0);
}

void UiPainter::beforeContextDestroy() {
    m_panel = nullptr;
    m_wire = nullptr;
    m_backgroundProgram = nullptr;
    m_buffer = nullptr;
    m_array = nullptr;
}

void UiPainter::draw(const std::function<void()>& content) {
    DrawState state;
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);
    if (viewport[2] <= 0 || viewport[3] <= 0) return;
    m_aspect = static_cast<float>(viewport[2]) / viewport[3];
    if (!m_panel) initialize();
    content();
}

void UiPainter::clipped(glm::vec4 bounds, const std::function<void()>& content) {
    ClipState state(bounds);
    content();
}

void UiPainter::viewport(glm::vec4 b, const std::function<void()>& content) {
    GLint outer[4];
    glGetIntegerv(GL_VIEWPORT, outer);
    const int width = static_cast<int>(std::lround(b.z * outer[2]));
    const int height = static_cast<int>(std::lround(b.w * outer[3]));
    if (width <= 0 || height <= 0) return;
    const GLboolean depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND);
    GLboolean depthMask;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    {
        ClipState clip(b);
        glViewport(outer[0] + static_cast<int>(std::lround(b.x * outer[2])),
            outer[1] + static_cast<int>(std::lround((1 - b.y - b.w) * outer[3])), width, height);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        content();
    }
    glViewport(outer[0], outer[1], outer[2], outer[3]);
    glDepthMask(depthMask);
    if (depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
}

void UiPainter::rectangle(glm::vec4 b, glm::vec3 color, float opacity) {
    m_panel->use();
    m_panel->setUniform("panelBounds", glm::vec4(b.x * 2 - 1, 1 - (b.y + b.w) * 2, b.z * 2, b.w * 2));
    m_panel->setUniform("panelColor", color);
    m_panel->setUniform("panelOpacity", opacity);
    m_quad->draw();
}

void UiPainter::outline(glm::vec4 b, glm::vec3 color, float opacity) {
    const float t = 0.0025f, tx = t / m_aspect;
    rectangle({b.x, b.y, b.z, t}, color, opacity);
    rectangle({b.x, b.y + b.w - t, b.z, t}, color, opacity);
    rectangle({b.x, b.y, tx, b.w}, color, opacity);
    rectangle({b.x + b.z - tx, b.y, tx, b.w}, color, opacity);
}

void UiPainter::bar(glm::vec4 b, float fraction, glm::vec3 color) {
    rectangle(b, {0.11f, 0.21f, 0.30f});
    fraction = glm::clamp(fraction, 0.0f, 1.0f);
    if (fraction > 0) rectangle({b.x, b.y, b.z * fraction, b.w}, color);
}

void UiPainter::text(const std::string& value, glm::vec2 position, float height, glm::vec3 color,
    float width, FontAlign align) {
    UiFont::instance()->drawScreen(value, position, height, glm::vec4(color, 1), align, width);
}

void UiPainter::brackets(glm::vec2 c, float halfHeight, glm::vec3 color) {
    const float hx = halfHeight / m_aspect, hy = halfHeight;
    const float lx = hx * 0.7f, ly = hy * 0.7f;
    const float ty = std::max(0.003f, halfHeight * 0.09f), tx = ty / m_aspect;
    for (int sx : {-1, 1}) for (int sy : {-1, 1}) {
        const float x = c.x + sx * hx, y = c.y + sy * hy;
        rectangle({sx < 0 ? x : x - lx, sy < 0 ? y : y - ty, lx, ty}, color);
        rectangle({sx < 0 ? x : x - tx, sy < 0 ? y : y - ly, tx, ly}, color);
    }
}

void UiPainter::arrow(glm::vec2 position, float size, glm::vec3 color) {
    glm::vec2 direction((position.x - 0.5f) * m_aspect, position.y - 0.5f);
    direction = glm::length(direction) > 1e-4f ? glm::normalize(direction) : glm::vec2(0, 1);
    const glm::vec2 side(-direction.y, direction.x);
    const auto point = [&](glm::vec2 offset) {
        const glm::vec2 p = position + glm::vec2(offset.x / m_aspect, offset.y);
        return glm::vec2(p.x * 2 - 1, 1 - p.y * 2);
    };
    const glm::vec2 vertices[]{
        point(direction * size), point(-direction * size * 0.6f + side * size * 0.7f),
        point(-direction * size * 0.6f - side * size * 0.7f)};
    m_wire->use();
    m_wire->setUniform("lineColor", glm::vec4(color, 0.95f));
    m_buffer->setData(sizeof(vertices), vertices, GL_DYNAMIC_DRAW);
    m_array->drawArrays(GL_TRIANGLES, 0, 3);
}

void UiPainter::crosshair(glm::vec2 p, float size, glm::vec3 color) {
    const float thickness = 0.002f;
    rectangle({p.x - size / m_aspect, p.y - thickness / 2, size * 2 / m_aspect, thickness}, color);
    rectangle({p.x - thickness / m_aspect / 2, p.y - size, thickness / m_aspect, size * 2}, color);
}

void UiPainter::primitives(const std::vector<glm::vec2>& points, glm::vec4 color, unsigned mode) {
    if (points.empty()) return;
    m_wire->use();
    m_wire->setUniform("lineColor", color);
    m_buffer->setData(points.size() * sizeof(glm::vec2), points.data(), GL_DYNAMIC_DRAW);
    m_array->drawArrays(mode, 0, static_cast<GLsizei>(points.size()));
}

void UiPainter::lines(const std::vector<glm::vec2>& points, glm::vec4 color) { primitives(points, color, GL_LINES); }

void UiPainter::polygon(const std::vector<glm::vec2>& corners, glm::vec3 color, float opacity) {
    std::vector<glm::vec2> points;
    for (const auto& corner : corners) points.push_back({corner.x * 2 - 1, 1 - corner.y * 2});
    primitives(points, {color, opacity}, GL_TRIANGLE_FAN);
}

void UiPainter::image(glow::Texture& texture, glm::vec4 b, glm::vec2 uvScale, glm::vec2 uvCenter) {
    if (!m_backgroundProgram) {
        m_backgroundProgram = new glow::Program();
        m_backgroundProgram->attach(createShaderFromFile(GL_VERTEX_SHADER, "data/shader/ui/stationbackground.vert"),
            createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/ui/stationbackground.frag"));
    }
    m_backgroundProgram->use();
    m_backgroundProgram->setUniform("panelBounds", glm::vec4(b.x * 2 - 1, 1 - (b.y + b.w) * 2, b.z * 2, b.w * 2));
    m_backgroundProgram->setUniform("background", 0);
    m_backgroundProgram->setUniform("uvScale", uvScale);
    m_backgroundProgram->setUniform("uvCenter", uvCenter);
    glActiveTexture(GL_TEXTURE0);
    texture.bind();
    m_quad->draw();
}

void UiPainter::background(glow::Texture& texture, glm::vec4 b) {
    glm::vec2 scale(1.0f);
    if (b.z > 0 && b.w > 0) {
        const float panelAspect = m_aspect * b.z / b.w, imageAspect = 688.0f / 384.0f;
        if (panelAspect < imageAspect) scale.x = panelAspect / imageAspect;
        else scale.y = imageAspect / panelAspect;
    }
    image(texture, b, scale, glm::vec2(0.5f));
}

void UiPainter::tile(glow::Texture& texture, glm::vec4 bounds, glm::ivec2 tile, glm::ivec2 tiles) {
    const glm::vec2 scale = 1.0f / glm::vec2(tiles);
    image(texture, bounds, scale, (glm::vec2(tile) + 0.5f) * scale);
}

namespace {
    glow::ref_ptr<glow::Texture> loadImage(const std::string& path, GLint filter) {
        glow::ref_ptr<glow::Texture> texture = new glow::Texture(GL_TEXTURE_2D);
        if (!DdsTexture::loadImage2d(texture, path)) throw std::runtime_error("Could not load image: " + path);
        texture->setParameter(GL_TEXTURE_MIN_FILTER, filter);
        texture->setParameter(GL_TEXTURE_MAG_FILTER, filter);
        texture->setParameter(GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        texture->setParameter(GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return texture;
    }
}

glow::ref_ptr<glow::Texture> UiPainter::loadBackground(const std::string& path) { return loadImage(path, GL_LINEAR); }
glow::ref_ptr<glow::Texture> UiPainter::loadIcons(const std::string& path) { return loadImage(path, GL_NEAREST); }
