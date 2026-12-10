#pragma once

#include <string>
#include <glm/glm.hpp>

struct UiMetrics {
    static constexpr float title = 42, heading = 20, body = 18, small = 14;
    static constexpr float buttonHeight = 52, rowHeight = 44, padding = 12, gap = 8;
};

struct UiTheme {
    glm::vec3 background{0.025f, 0.045f, 0.075f};
    glm::vec3 panel{0.035f, 0.065f, 0.10f};
    glm::vec3 surface{0.055f, 0.105f, 0.15f};
    glm::vec3 accent{0.30f, 0.83f, 0.90f};
    glm::vec3 text{0.90f, 0.97f, 1.0f};
    glm::vec3 muted{0.48f, 0.63f, 0.71f};
    glm::vec3 disabled{0.40f, 0.47f, 0.53f};
    glm::vec3 danger{1.0f, 0.32f, 0.22f};
    float scale = 1, panelOpacity = 0.88f;

    static UiTheme configured(const std::string& accent, float scale, float panelOpacity);
    static UiTheme fromProperties();
};

// Logical pixels are shared by rendering and input; normalized coordinates are top-left based.
class UiLayout {
public:
    explicit UiLayout(glm::vec2 framebuffer = {1280, 800}, float scale = 1);
    glm::vec2 size() const { return m_size; }
    glm::vec2 screen(glm::vec2 logical) const { return logical / m_size; }
    glm::vec4 screen(glm::vec4 logical) const;
    glm::vec2 logical(glm::vec2 normalized) const { return normalized * m_size; }
    float textHeight(float logical) const { return logical / m_size.y; }

private:
    glm::vec2 m_size;
};
