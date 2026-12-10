#include "uitooltip.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

#include "ui/uifont.h"
#include "ui/uistyle.h"

void UiTooltip::hover(int owner, const std::string& text, glm::vec2 pointer) {
    if (owner < 0 || !std::isfinite(pointer.x) || !std::isfinite(pointer.y))
        throw std::invalid_argument("Invalid UI tooltip owner or pointer.");
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) { dismiss(); return; }
    if (owner != m_owner || text != m_text) m_elapsed = 0;
    m_owner = owner;
    m_text = text;
    m_pointer = pointer;
}

void UiTooltip::dismiss() {
    m_owner = -1;
    m_text.clear();
    m_elapsed = 0;
}

void UiTooltip::update(float deltaSec) {
    if (!std::isfinite(deltaSec) || deltaSec < 0)
        throw std::invalid_argument("UI tooltip time must be finite and nonnegative.");
    if (m_owner >= 0) m_elapsed = std::min(Delay, m_elapsed + deltaSec);
}

std::optional<UiTooltipPopup> UiTooltip::popup(glm::vec2 viewport) const {
    if (m_owner < 0 || m_elapsed < Delay) return {};
    constexpr float Margin = 8, MaxWidth = 360;
    const float advance = UiFont::screenTextWidth(1, UiMetrics::small);
    if (!std::isfinite(viewport.x) || !std::isfinite(viewport.y) ||
        viewport.x < 2 * (Margin + Padding) + advance ||
        viewport.y < 2 * (Margin + Padding) + UiMetrics::small)
        throw std::invalid_argument("UI tooltip viewport must fit a padded line of text.");
    const float width = std::min(MaxWidth, viewport.x - 2 * Margin);
    const auto columns = static_cast<std::size_t>((width - 2 * Padding) / advance);
    const float lineHeight = UiMetrics::small + LineGap;
    const auto maxLines = static_cast<std::size_t>((viewport.y - 2 * (Margin + Padding) + LineGap) / lineHeight);
    UiTooltipPopup result;
    std::istringstream paragraphs(m_text);
    std::string paragraph;
    while (std::getline(paragraphs, paragraph)) {
        std::istringstream words(paragraph);
        std::string word, line;
        while (words >> word) {
            if (!line.empty() && line.size() + 1 + word.size() <= columns) {
                line += " " + word;
                continue;
            }
            if (!line.empty()) { result.lines.push_back(line); line.clear(); }
            std::size_t offset = 0;
            while (word.size() - offset > columns) {
                result.lines.push_back(word.substr(offset, columns));
                offset += columns;
            }
            line = word.substr(offset);
        }
        result.lines.push_back(line);
    }
    if (result.lines.size() > maxLines) {
        result.lines.resize(maxLines);
        auto& last = result.lines.back();
        const auto dots = std::min<std::size_t>(3, columns);
        if (last.size() > columns - dots) last.resize(columns - dots);
        last.append(dots, '.');
    }
    std::size_t longest = 0;
    for (const auto& line : result.lines) longest = std::max(longest, line.size());
    const float popupWidth = longest * advance + 2 * Padding;
    const float popupHeight = result.lines.size() * lineHeight - LineGap + 2 * Padding;
    float x = m_pointer.x + 16, y = m_pointer.y + 20;
    if (x + popupWidth > viewport.x - Margin) x = m_pointer.x - popupWidth - 16;
    if (y + popupHeight > viewport.y - Margin) y = m_pointer.y - popupHeight - 16;
    result.bounds = {std::clamp(x, Margin, viewport.x - Margin - popupWidth),
        std::clamp(y, Margin, viewport.y - Margin - popupHeight), popupWidth, popupHeight};
    return result;
}
