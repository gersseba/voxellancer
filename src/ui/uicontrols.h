#pragma once

#include <optional>
#include <string>
#include <vector>
#include <glm/glm.hpp>

#include "settings/configurationfield.h"
#include "ui/uitooltip.h"
#include "ui/uitextinput.h"

class UiPainter;
class UiLayout;
struct UiTheme;

struct UiOption {
    std::string label;
    bool enabled = true;
};

struct UiControl {
    enum class Kind { Button, Toggle, Select, Slider, TextInput };
    int id;
    glm::vec4 bounds;
    std::string label;
    bool enabled = true;
    Kind kind = Kind::Button;
    bool checked = false;
    std::vector<UiOption> options;
    int selected = -1;
    std::string valueLabel;
    ConfigurationField range{"", 0, 1, 0};
    float value = 0;
    float step = 0.01f;
    std::string tooltip;
    std::string text;
    std::size_t textLimit = 255;
};

struct UiAction {
    int id;
    int option = -1;
    float value = 0;
    std::string text;
};

enum class UiKey { Up, Down, Left, Right, Tab, BackTab, Home, End, Activate, Cancel };

// Owns interaction only. The screen owns values and applies emitted actions.
class UiControls {
public:
    void reset();
    void setItems(std::vector<UiControl> items, glm::vec4 clip, glm::vec2 viewport);
    const std::vector<UiControl>& items() const { return m_items; }
    int focused() const { return m_focus; }
    int pressed() const { return m_pressed; }
    float scrollOffset() const { return m_scroll; }
    bool popupOpen() const { return m_popup >= 0; }
    bool dismissPopup();
    bool editingText() const { return m_editing >= 0; }
    bool cancelText();
    std::optional<UiAction> commitText();
    UiTextInput* textEditor() { return editingText() ? &m_editor : nullptr; }
    const UiTextInput* textEditor() const { return editingText() ? &m_editor : nullptr; }
    void textCharacter(unsigned int codepoint);
    void focus(int id);
    void update(float deltaSec);
    void pointerLeave();
    std::optional<UiTooltipPopup> tooltipPopup() const { return m_tooltip.popup(m_viewport); }
    std::optional<UiAction> pointerMove(glm::vec2 point);
    std::optional<UiAction> pointerButton(bool down, glm::vec2 point);
    std::optional<UiAction> key(UiKey key);
    void scroll(float pixels);
    glm::vec4 visibleBounds(int id) const;
    glm::vec4 popupBounds() const;
    glm::vec4 sliderTrack(const UiControl& item) const;
    glm::vec4 textBounds(const UiControl& item) const;
    std::size_t textFirst(const UiControl& item) const;
    void draw(UiPainter& painter, const UiLayout& layout, const UiTheme& theme) const;

private:
    const UiControl* find(int id) const;
    int hit(glm::vec2 point, bool includeDisabled = false) const;
    void refreshTooltip();
    int popupHit(glm::vec2 point) const;
    int popupRows() const;
    float popupRowHeight() const;
    void revealFocus();
    void revealOption();
    void moveFocus(int direction);
    void moveOption(int direction);
    std::optional<UiAction> activate();
    UiAction slide(const UiControl& item, glm::vec2 point) const;

    std::vector<UiControl> m_items;
    glm::vec4 m_clip{0};
    glm::vec2 m_viewport{1280, 800};
    int m_focus = -1, m_pressed = -1, m_popup = -1, m_editing = -1;
    UiTextInput m_editor;
    int m_popupOption = -1, m_popupFirst = 0, m_pressedOption = -1;
    float m_scroll = 0, m_maxScroll = 0, m_popupWheel = 0;
    std::optional<glm::vec2> m_pointer;
    UiTooltip m_tooltip;
};
