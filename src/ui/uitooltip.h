#pragma once

#include <optional>
#include <string>
#include <vector>
#include <glm/glm.hpp>

struct UiTooltipPopup {
    glm::vec4 bounds;
    std::vector<std::string> lines;
};

// Passive hover help; timing and layout do not require a graphics context.
class UiTooltip {
public:
    static constexpr float Delay = 0.5f;
    static constexpr float Padding = 12, LineGap = 4;

    void hover(int owner, const std::string& text, glm::vec2 pointer);
    void dismiss();
    void update(float deltaSec);
    std::optional<UiTooltipPopup> popup(glm::vec2 viewport) const;

private:
    int m_owner = -1;
    std::string m_text;
    glm::vec2 m_pointer{0};
    float m_elapsed = 0;
};
