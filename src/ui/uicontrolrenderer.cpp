#include "uicontrols.h"

#include "ui/uipainter.h"
#include "ui/uifont.h"
#include "ui/uistyle.h"

void UiControls::draw(UiPainter& painter, const UiLayout& layout, const UiTheme& theme) const {
    const auto rectangle = [&](glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f) {
        painter.rectangle(layout.screen(bounds), color, opacity);
    };
    const auto text = [&](const std::string& value, glm::vec2 position, glm::vec3 color,
        float width, FontAlign align = FontAlign::LEFT, float height = UiMetrics::body) {
        painter.text(value, layout.screen(position), layout.textHeight(height), color,
            width / layout.size().x, align);
    };
    const auto outline = [&](glm::vec4 b, glm::vec3 color) {
        rectangle({b.x, b.y, b.z, 2}, color);
        rectangle({b.x, b.y + b.w - 2, b.z, 2}, color);
        rectangle({b.x, b.y, 2, b.w}, color);
        rectangle({b.x + b.z - 2, b.y, 2, b.w}, color);
    };
    painter.clipped(layout.screen(m_clip), [&]() {
        for (const auto& item : m_items) {
            const auto b = visibleBounds(item.id);
            if (b.y + b.w <= m_clip.y || b.y >= m_clip.y + m_clip.w) continue;
            const bool focused = item.enabled && item.id == m_focus;
            const bool pressed = item.enabled && item.id == m_pressed;
            const auto foreground = item.enabled ? theme.text : theme.disabled;
            rectangle(b, focused ? glm::mix(theme.surface, theme.accent, pressed ? 0.36f : 0.18f) :
                theme.surface, theme.panelOpacity);
            if (focused) {
                outline(b, theme.accent);
                rectangle({b.x, b.y, 4, b.w}, theme.text);
            }
            const float y = b.y + (b.w - UiMetrics::body) / 2;
            if (item.kind == UiControl::Kind::Button) {
                text(item.label, {b.x + b.z / 2, y}, foreground, b.z - 24, FontAlign::CENTER);
                continue;
            }
            text(item.label, {b.x + 12, y}, foreground,
                item.kind == UiControl::Kind::TextInput ? b.z * 0.39f - 24 : b.z * 0.52f - 24);
            if (item.kind == UiControl::Kind::Toggle) {
                text(item.checked ? "On" : "Off", {b.x + b.z - 46, y}, foreground, 64, FontAlign::RIGHT);
                const glm::vec4 check{b.x + b.z - 32, b.y + (b.w - 20) / 2, 20, 20};
                outline(check, focused ? theme.accent : theme.muted);
                if (item.checked) text("x", {check.x + 10, y}, foreground, 16, FontAlign::CENTER);
            } else if (item.kind == UiControl::Kind::Select) {
                const auto& label = item.selected >= 0 ? item.options[item.selected].label : item.valueLabel;
                text(label, {b.x + b.z - 36, y}, foreground, b.z * 0.44f - 24, FontAlign::RIGHT);
                text(item.id == m_popup ? "-" : "+", {b.x + b.z - 20, y}, foreground, 12, FontAlign::CENTER);
            } else if (item.kind == UiControl::Kind::TextInput) {
                const auto box = textBounds(item);
                rectangle(box, theme.background);
                outline(box, focused ? theme.accent : theme.muted);
                const bool editing = m_editing == item.id;
                const auto& value = editing ? m_editor.value() : item.text;
                const auto first = editing ? textFirst(item) : 0;
                const float advance = UiFont::screenTextWidth(1, UiMetrics::body);
                painter.clipped(layout.screen({box.x + 6, box.y + 2, box.z - 12, box.w - 4}), [&]() {
                    if (editing && m_editor.selectionStart() != m_editor.selectionEnd()) {
                        const float x = box.x + 10 + (static_cast<float>(m_editor.selectionStart()) - first) * advance;
                        rectangle({x, box.y + 5, (m_editor.selectionEnd() - m_editor.selectionStart()) * advance,
                            box.w - 10}, glm::mix(theme.surface, theme.accent, 0.35f));
                    }
                    text(value.substr(first), {box.x + 10, y}, foreground, 100000);
                    if (editing) rectangle({box.x + 10 + (m_editor.caret() - first) * advance,
                        box.y + 5, 2, box.w - 10}, theme.text);
                });
            } else {
                const auto track = sliderTrack(item);
                rectangle({track.x, b.y + b.w / 2 - 3, track.z, 6}, theme.muted);
                const float fraction = (item.value - item.range.minimum) / (item.range.maximum - item.range.minimum);
                rectangle({track.x, b.y + b.w / 2 - 3, track.z * fraction, 6},
                    item.enabled ? theme.accent : theme.disabled);
                rectangle({track.x + track.z * fraction - 4, b.y + b.w / 2 - 9, 8, 18}, foreground);
                text(item.valueLabel, {b.x + b.z - 12, y}, foreground, b.z * 0.12f, FontAlign::RIGHT,
                    UiMetrics::small);
            }
        }
    });
    if (m_maxScroll > 0) {
        const float total = m_clip.w + m_maxScroll;
        const float thumb = m_clip.w * m_clip.w / total;
        rectangle({m_clip.x + m_clip.z + 6, m_clip.y, 3, m_clip.w}, theme.surface);
        rectangle({m_clip.x + m_clip.z + 6, m_clip.y + (m_clip.w - thumb) * m_scroll / m_maxScroll, 3, thumb},
            theme.accent);
    }
    if (const auto* owner = find(m_popup)) {
        const auto b = popupBounds();
        rectangle(b, theme.panel);
        for (int row = 0; row < popupRows(); ++row) {
            const int option = m_popupFirst + row;
            const auto& entry = owner->options[option];
            const glm::vec4 cell{b.x, b.y + row * popupRowHeight(), b.z, popupRowHeight()};
            if (option == m_popupOption) {
                rectangle(cell, glm::mix(theme.surface, theme.accent, 0.18f));
                outline(cell, theme.accent);
            }
            text(entry.label, {cell.x + 12, cell.y + (cell.w - UiMetrics::body) / 2},
                entry.enabled ? theme.text : theme.disabled, cell.z - 48);
            if (option == owner->selected)
                text("x", {cell.x + cell.z - 24, cell.y + (cell.w - UiMetrics::body) / 2},
                    theme.accent, 16, FontAlign::CENTER);
        }
        if (static_cast<int>(owner->options.size()) > popupRows()) {
            const float thumb = b.w * popupRows() / owner->options.size();
            const float offset = (b.w - thumb) * m_popupFirst / (owner->options.size() - popupRows());
            rectangle({b.x + b.z - 6, b.y + offset, 3, thumb}, theme.accent);
        }
        outline(b, theme.accent);
    }
    if (const auto popup = tooltipPopup()) {
        rectangle(popup->bounds, theme.panel);
        outline(popup->bounds, theme.accent);
        float y = popup->bounds.y + UiTooltip::Padding;
        for (const auto& line : popup->lines) {
            text(line, {popup->bounds.x + UiTooltip::Padding, y}, theme.text,
                popup->bounds.z - 2 * UiTooltip::Padding, FontAlign::LEFT, UiMetrics::small);
            y += UiMetrics::small + UiTooltip::LineGap;
        }
    }
}
