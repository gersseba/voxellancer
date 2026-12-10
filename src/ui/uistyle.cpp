#include "uistyle.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "property/property.h"
#include "settings/settingsstore.h"

UiTheme UiTheme::configured(const std::string& color, float scale, float opacity) {
    if (color.size() != 6 || color.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
        throw std::invalid_argument("ui.accent must contain six RGB hex digits without #.");
    if (!std::isfinite(scale) || scale < 0.75f || scale > 1.5f)
        throw std::invalid_argument("ui.scale must be between 0.75 and 1.5.");
    if (!std::isfinite(opacity) || opacity < 0.6f || opacity > 1)
        throw std::invalid_argument("ui.panelOpacity must be between 0.6 and 1.");
    UiTheme theme;
    const auto rgb = std::stoul(color, nullptr, 16);
    theme.accent = glm::vec3((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255) / 255.0f;
    const auto luminance = [](glm::vec3 rgb) {
        const auto linear = [](float channel) {
            return channel <= 0.04045f ? channel / 12.92f :
                std::pow((channel + 0.055f) / 1.055f, 2.4f);
        };
        return 0.2126f * linear(rgb.r) + 0.7152f * linear(rgb.g) + 0.0722f * linear(rgb.b);
    };
    if ((luminance(theme.accent) + 0.05f) / (luminance(theme.surface) + 0.05f) < 3)
        throw std::invalid_argument("ui.accent needs at least 3:1 contrast against the control surface.");
    theme.scale = scale;
    theme.panelOpacity = opacity;
    return theme;
}

UiTheme UiTheme::fromProperties() {
    return configured(Property<std::string>("ui.accent", "4DD4E6").get(),
        SettingsStore::number(Property<std::string>("ui.scale", "1").get()),
        SettingsStore::number(Property<std::string>("ui.panelOpacity", "0.88").get()));
}

UiLayout::UiLayout(glm::vec2 framebuffer, float scale) {
    if (!std::isfinite(framebuffer.x) || !std::isfinite(framebuffer.y) ||
        framebuffer.x <= 0 || framebuffer.y <= 0 || !std::isfinite(scale) || scale <= 0)
        throw std::invalid_argument("UI layout requires a positive finite viewport and scale.");
    const float factor = std::min(framebuffer.x / 1280, framebuffer.y / 800) * scale;
    m_size = framebuffer / factor;
}

glm::vec4 UiLayout::screen(glm::vec4 logical) const {
    return {logical.x / m_size.x, logical.y / m_size.y,
        logical.z / m_size.x, logical.w / m_size.y};
}
