#include "uicontrols.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

#include "ui/configurationmenu.h"

namespace {
    bool contains(glm::vec4 bounds, glm::vec2 point) {
        return point.x >= bounds.x && point.x < bounds.x + bounds.z &&
            point.y >= bounds.y && point.y < bounds.y + bounds.w;
    }

    bool finite(glm::vec4 v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
    }
}

void UiControls::reset() {
    *this = UiControls();
}

const UiControl* UiControls::find(int id) const {
    const auto item = std::find_if(m_items.begin(), m_items.end(),
        [id](const auto& item) { return item.id == id; });
    return item == m_items.end() ? nullptr : &*item;
}

void UiControls::setItems(std::vector<UiControl> items, glm::vec4 clip, glm::vec2 viewport) {
    if (!finite(clip) || clip.z <= 0 || clip.w <= 0 ||
        !std::isfinite(viewport.x) || !std::isfinite(viewport.y) || viewport.x <= 0 || viewport.y <= 0)
        throw std::invalid_argument("Invalid UI control viewport.");
    std::set<int> ids;
    for (const auto& item : items) {
        if (item.id < 0 || !ids.insert(item.id).second || !finite(item.bounds) ||
            item.bounds.z <= 0 || item.bounds.w <= 0)
            throw std::invalid_argument("UI controls require unique nonnegative IDs and finite positive bounds.");
        if (item.kind == UiControl::Kind::Select &&
            (item.selected < -1 || item.selected >= static_cast<int>(item.options.size())))
            throw std::invalid_argument("Invalid UI select value.");
        if (item.kind == UiControl::Kind::Slider) {
            if (!std::isfinite(item.range.minimum) || !std::isfinite(item.range.maximum) ||
                item.range.minimum >= item.range.maximum || !std::isfinite(item.step) || item.step <= 0)
                throw std::invalid_argument("Invalid UI slider range or step.");
            item.range.validate(item.value);
        }
    }
    const bool layoutChanged = clip != m_clip || viewport != m_viewport;
    const auto* oldPressed = find(m_pressed);
    const auto* oldPopup = find(m_popup);
    const auto sameKind = [&](int id, const UiControl* old) {
        const auto next = std::find_if(items.begin(), items.end(), [id](const auto& item) { return item.id == id; });
        return old && next != items.end() && next->enabled && next->kind == old->kind;
    };
    if (!sameKind(m_pressed, oldPressed)) m_pressed = -1;
    if (popupOpen()) {
        const auto next = std::find_if(items.begin(), items.end(),
            [&](const auto& item) { return item.id == m_popup; });
        if (!sameKind(m_popup, oldPopup) ||
            oldPopup->options.size() != next->options.size() ||
            !std::equal(oldPopup->options.begin(), oldPopup->options.end(), next->options.begin(),
                [](const auto& a, const auto& b) { return a.label == b.label && a.enabled == b.enabled; }))
            dismissPopup();
    }
    m_items = std::move(items);
    m_clip = clip;
    m_viewport = viewport;
    m_maxScroll = 0;
    for (const auto& item : m_items)
        m_maxScroll = std::max(m_maxScroll, item.bounds.y + item.bounds.w - clip.y - clip.w);
    m_scroll = std::clamp(m_scroll, 0.0f, m_maxScroll);
    const auto* focused = find(m_focus);
    if (!focused || !focused->enabled) {
        m_focus = -1;
        moveFocus(1);
    }
    if (layoutChanged) {
        m_pressed = -1;
        pointerLeave();
        revealFocus();
    }
    if (const auto* popup = find(m_popup)) {
        if (m_popupOption >= static_cast<int>(popup->options.size()) ||
            m_popupOption < 0 || !popup->options[m_popupOption].enabled) dismissPopup();
        else m_popupFirst = std::clamp(m_popupFirst, 0,
            static_cast<int>(popup->options.size()) - popupRows());
    }
    refreshTooltip();
}

glm::vec4 UiControls::visibleBounds(int id) const {
    const auto* item = find(id);
    if (!item) throw std::out_of_range("Unknown UI control.");
    return item->bounds - glm::vec4(0, m_scroll, 0, 0);
}

void UiControls::revealFocus() {
    if (const auto* item = find(m_focus)) {
        if (item->bounds.y < m_clip.y + m_scroll) m_scroll = item->bounds.y - m_clip.y;
        else if (item->bounds.y + item->bounds.w > m_clip.y + m_clip.w + m_scroll)
            m_scroll = item->bounds.y + item->bounds.w - m_clip.y - m_clip.w;
        m_scroll = std::clamp(m_scroll, 0.0f, m_maxScroll);
    }
}

void UiControls::focus(int id) {
    const auto* item = find(id);
    if (!item || !item->enabled) return;
    if (m_focus != id) {
        pointerLeave();
        dismissPopup();
        m_pressed = -1;
    }
    m_focus = id;
    revealFocus();
}

void UiControls::moveFocus(int direction) {
    if (m_items.empty()) return;
    const auto* current = find(m_focus);
    int at = current ? static_cast<int>(current - m_items.data()) :
        (direction > 0 ? -1 : 0);
    const int count = static_cast<int>(m_items.size());
    for (int n = 0; n < count; ++n) {
        at = (at + direction + count) % count;
        if (m_items[at].enabled) {
            focus(m_items[at].id);
            return;
        }
    }
}

int UiControls::hit(glm::vec2 point, bool includeDisabled) const {
    if (!contains(m_clip, point)) return -1;
    for (const auto& item : m_items)
        if (contains(visibleBounds(item.id), point)) return item.enabled || includeDisabled ? item.id : -1;
    return -1;
}

bool UiControls::dismissPopup() {
    const bool open = popupOpen();
    m_popup = -1;
    m_popupOption = -1;
    m_popupFirst = 0;
    m_popupWheel = 0;
    m_pressed = -1;
    m_pressedOption = -1;
    return open;
}

int UiControls::popupRows() const {
    const auto* item = find(m_popup);
    if (!item) return 0;
    const auto bounds = visibleBounds(item->id);
    const float above = std::max(0.0f, bounds.y - 8);
    const float below = std::max(0.0f, m_viewport.y - bounds.y - bounds.w - 8);
    return std::min({6, static_cast<int>(item->options.size()),
        std::max(1, static_cast<int>(std::max(above, below) / popupRowHeight()))});
}

float UiControls::popupRowHeight() const {
    const auto* item = find(m_popup);
    return item ? std::min(item->bounds.w, m_viewport.y) : 0;
}

glm::vec4 UiControls::popupBounds() const {
    const auto* item = find(m_popup);
    if (!item) return glm::vec4(0);
    const auto bounds = visibleBounds(item->id);
    const float height = popupRows() * popupRowHeight();
    const float below = m_viewport.y - bounds.y - bounds.w - 8;
    const float y = below >= height ? bounds.y + bounds.w : bounds.y - height;
    return {std::clamp(bounds.x, 0.0f, std::max(0.0f, m_viewport.x - bounds.z)),
        std::clamp(y, 0.0f, std::max(0.0f, m_viewport.y - height)),
        std::min(bounds.z, m_viewport.x), height};
}

int UiControls::popupHit(glm::vec2 point) const {
    const auto bounds = popupBounds();
    if (!popupOpen() || !contains(bounds, point)) return -1;
    return m_popupFirst + static_cast<int>((point.y - bounds.y) / popupRowHeight());
}

void UiControls::revealOption() {
    m_popupWheel = 0;
    const int rows = popupRows();
    if (m_popupOption < m_popupFirst) m_popupFirst = m_popupOption;
    if (m_popupOption >= m_popupFirst + rows) m_popupFirst = m_popupOption - rows + 1;
}

void UiControls::moveOption(int direction) {
    const auto* item = find(m_popup);
    if (!item) return;
    const int count = static_cast<int>(item->options.size());
    for (int n = 0; n < count; ++n) {
        m_popupOption = (m_popupOption + direction + count) % count;
        if (item->options[m_popupOption].enabled) { revealOption(); return; }
    }
}

glm::vec4 UiControls::sliderTrack(const UiControl& item) const {
    const auto bounds = visibleBounds(item.id);
    return {bounds.x + bounds.z * 0.56f, bounds.y, bounds.z * 0.29f, bounds.w};
}

UiAction UiControls::slide(const UiControl& item, glm::vec2 point) const {
    const auto track = sliderTrack(item);
    return {item.id, -1, configurationSliderValue(item.range, (point.x - track.x) / track.z)};
}

std::optional<UiAction> UiControls::pointerMove(glm::vec2 point) {
    if (!std::isfinite(point.x) || !std::isfinite(point.y)) { pointerLeave(); return {}; }
    m_pointer = point;
    refreshTooltip();
    if (const auto* item = find(m_pressed); item && item->kind == UiControl::Kind::Slider)
        return slide(*item, point);
    if (popupOpen()) {
        const int option = popupHit(point);
        if (option >= 0 && find(m_popup)->options[option].enabled) m_popupOption = option;
    } else {
        const int id = hit(point);
        if (id >= 0) m_focus = id;
    }
    return {};
}

std::optional<UiAction> UiControls::pointerButton(bool down, glm::vec2 point) {
    pointerLeave();
    if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
        m_pressed = -1;
        return {};
    }
    if (popupOpen()) {
        const int option = popupHit(point);
        const auto* owner = find(m_popup);
        if (down) {
            m_pressed = -1;
            if (option < 0) dismissPopup();
            else if (owner->options[option].enabled) {
                m_pressed = m_popup;
                m_pressedOption = option;
                m_popupOption = option;
            }
        } else {
            const bool commit = m_pressed == m_popup && option >= 0 && option == m_pressedOption &&
                owner->options[option].enabled;
            const int id = m_popup;
            m_pressed = -1;
            m_pressedOption = -1;
            if (commit) { dismissPopup(); return UiAction{id, option}; }
        }
        return {};
    }
    const int id = hit(point);
    if (down) {
        m_pressed = -1;
        if (id >= 0) {
            m_focus = id;
            const auto* item = find(id);
            if (item->kind == UiControl::Kind::Slider) {
                if (!contains(sliderTrack(*item), point)) return {};
                m_pressed = id;
                return slide(*item, point);
            }
            m_pressed = id;
        }
    } else {
        const auto* pressed = find(m_pressed);
        m_pressed = -1;
        if (pressed && pressed->kind == UiControl::Kind::Slider) return slide(*pressed, point);
        if (pressed && id == pressed->id) { m_focus = id; return activate(); }
    }
    return {};
}

std::optional<UiAction> UiControls::activate() {
    const auto* item = find(m_focus);
    if (!item || !item->enabled) return {};
    if (item->kind == UiControl::Kind::Select) {
        if (std::none_of(item->options.begin(), item->options.end(), [](const auto& o) { return o.enabled; }))
            return {};
        m_popup = item->id;
        m_popupOption = item->selected;
        m_popupFirst = 0;
        if (m_popupOption < 0 || !item->options[m_popupOption].enabled) {
            m_popupOption = -1;
            moveOption(1);
        }
        revealOption();
        return {};
    }
    if (item->kind == UiControl::Kind::Slider) return {};
    return UiAction{item->id, -1, item->checked ? 0.0f : 1.0f};
}

std::optional<UiAction> UiControls::key(UiKey key) {
    pointerLeave();
    m_pressed = -1;
    if (popupOpen()) {
        if (key == UiKey::Activate) {
            const UiAction action{m_popup, m_popupOption};
            dismissPopup();
            return action;
        }
        if (key == UiKey::Cancel) { dismissPopup(); return {}; }
        if (key == UiKey::Up || key == UiKey::Down) moveOption(key == UiKey::Up ? -1 : 1);
        if (key == UiKey::Home || key == UiKey::End) {
            m_popupOption = key == UiKey::Home ? -1 : 0;
            moveOption(key == UiKey::Home ? 1 : -1);
        }
        if (key != UiKey::Tab && key != UiKey::BackTab) return {};
        dismissPopup();
    }
    if (key == UiKey::Up || key == UiKey::BackTab) moveFocus(-1);
    if (key == UiKey::Down || key == UiKey::Tab) moveFocus(1);
    if (key == UiKey::Activate) return activate();
    const auto* item = find(m_focus);
    if (!item || !item->enabled) return {};
    if (item->kind == UiControl::Kind::Slider) {
        float value = item->value;
        if (key == UiKey::Home) value = item->range.minimum;
        else if (key == UiKey::End) value = item->range.maximum;
        else if (key == UiKey::Left || key == UiKey::Right)
            value = std::clamp(value + (key == UiKey::Left ? -1 : 1) * item->step,
                item->range.minimum, item->range.maximum);
        else return {};
        if (item->range.integer) value = std::round(value);
        return UiAction{item->id, -1, value};
    }
    if (key == UiKey::Home || key == UiKey::End) {
        m_focus = -1;
        moveFocus(key == UiKey::Home ? 1 : -1);
    }
    return {};
}

void UiControls::scroll(float pixels) {
    if (!std::isfinite(pixels)) throw std::invalid_argument("Invalid UI scroll distance.");
    pointerLeave();
    m_pressed = -1;
    if (popupOpen()) {
        const auto* item = find(m_popup);
        const float row = std::clamp(m_popupFirst + (m_popupWheel + pixels) / popupRowHeight(),
            0.0f, static_cast<float>(static_cast<int>(item->options.size()) - popupRows()));
        m_popupFirst = static_cast<int>(row);
        m_popupWheel = (row - m_popupFirst) * popupRowHeight();
    } else {
        m_scroll = std::clamp(m_scroll + pixels, 0.0f, m_maxScroll);
    }
}

void UiControls::refreshTooltip() {
    const auto* item = m_pointer && !popupOpen() && m_pressed < 0 ? find(hit(*m_pointer, true)) : nullptr;
    if (item && !item->tooltip.empty()) m_tooltip.hover(item->id, item->tooltip, *m_pointer);
    else m_tooltip.dismiss();
}

void UiControls::pointerLeave() {
    m_pointer.reset();
    m_tooltip.dismiss();
}

void UiControls::update(float deltaSec) {
    m_tooltip.update(deltaSec);
}
