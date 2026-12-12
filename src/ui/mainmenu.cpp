#include <cstdlib>
#include "mainmenu.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glowutils/global.h>

#include "property/property.h"
#include "ui/uipainter.h"
#include "ui/scenariomenu.h"
#include "settings/settingsstore.h"
namespace {
    struct Preference {
        std::string label, group, key, tooltip;
        std::vector<std::pair<std::string,std::string>> choices;
        float minimum = 0, maximum = 0;
        bool slider() const { return maximum > minimum; }
        std::string property() const { return group+"."+key; }
        std::string value() const {
            return choices.empty() && !slider() ? (Property<bool>(property()).get() ? "true" : "false") :
                Property<std::string>(property()).get();
        }
    };
    const std::vector<Preference> Preferences{
        {"VSync","window","vsync","Match frame presentation to the display refresh rate to prevent tearing.",{}},
        {"Antialiasing","vfx","antialiasing","Smooth jagged edges. SSAA costs more GPU time than FXAA.",
            {{"ssaa","SSAA"},{"fxaa","FXAA"},{"none","Off"}}},
        {"Flight HUD","vfx","drawhud","Show aiming, target and flight status overlays.",{}},
        {"Invulnerability","general","playerShipUndestroyable","Prevent the player ship from being destroyed.",{}},
        {"Unlimited funds (Conquest)","general","unlimitedFunds","Make Conquest purchases free.",{}},
        {"Music","audio","musicEnabled","Enable background music.",{}},
        {"Sound effects","audio","effectsEnabled","Enable gameplay sound effects.",{}},
        {"Shield shape","gameplay","shieldShape","Choose a spherical shield or one that follows the ship hull.",
            {{"SPHERE","Sphere"},{"HULL","Hull"}}},
        {"Menu accent","ui","accent","Change menu accent decoration without changing combat status colors.",
            {{"4DD4E6","Cyan"},{"5EAEFF","Sky"},{"F5C45A","Amber"},{"64D9B3","Mint"}}},
        {"Menu scale","ui","scale","Resize menu text, controls and spacing together. Long pages scroll.",
            {{"0.75","75%"},{"1","100%"},{"1.25","125%"},{"1.5","150%"}}},
        {"Panel opacity","ui","panelOpacity","Set menu control opacity. Text and outlines stay opaque.",{},0.6f,1}
    };
}

MainMenu::MainMenu(SettingsStore& settings, std::function<void()> contracts,
    std::function<void()> conquest, std::function<void(int)> scenario,
    std::function<void()> startLocalServer):
    m_settings(settings),
    m_contracts(std::move(contracts)),
    m_conquest(std::move(conquest)),
    m_startLocalServer(std::move(startLocalServer)),
    m_scenario(std::move(scenario)),
    m_theme(UiTheme::fromProperties()),
    m_painter(new UiPainter()) {}
MainMenu::~MainMenu() = default;

void MainMenu::setJoinAddress(const std::string& address) {
    try {
        UiTextInput validated(address);
        m_joinAddress = validated.value();
    } catch (const std::invalid_argument&) {
        m_inputError = "Configured address contains unsupported characters or is too long.";
    }
}

bool MainMenu::visible() const {
    return m_state.visible();
}

void MainMenu::toggle() {
    if (visible() && m_controls.cancelText()) { m_inputError.clear(); return; }
    if (visible() && m_controls.dismissPopup()) return;
    if (m_state.page() == MainMenuState::Page::Mode) {
        m_state.show();
        m_selected = m_campaign;
        m_waitingForServer = false;
    } else if (m_state.page() == MainMenuState::Page::Settings ||
        m_state.page() == MainMenuState::Page::Scenarios) {
        m_state.show();
        m_selected = 2;
    } else if (visible()) {
        m_state.resume();
    } else {
        m_state.show();
        m_selected = m_state.resumeEnabled() ? 3 : 1;
    }
    m_controls.reset();
    m_controlsPage = MainMenuState::Page::Playing;
}

void MainMenu::setConnection(bool ready, const std::string& note) {
    m_state.setConnectionReady(ready);
    m_note = note;
    if (m_waitingForServer && ready) {
        m_waitingForServer = false;
        m_contracts();
        m_state.selectContracts();
    }
    if (!enabled(m_selected)) {
        const int count = static_cast<int>(labels().size());
        for (int attempt = 0; attempt < count && !enabled(m_selected); ++attempt)
            m_selected = (m_selected + 1) % count;
    }
}

std::vector<std::string> MainMenu::labels() const {
    if (m_state.page() == MainMenuState::Page::Scenarios) {
        std::vector<std::string> items;
        for (const auto& entry : ScenarioMenuEntries) items.emplace_back(entry.name);
        items.emplace_back("Back");
        return items;
    }
    if (m_state.page() == MainMenuState::Page::Mode)
        return m_campaign == 1 ? std::vector<std::string>{"Singleplayer", "Host game", "Join game", "Server address", "Back"}
            : std::vector<std::string>{"Singleplayer", "Multiplayer", "Back"};
    if (m_state.page() != MainMenuState::Page::Settings) {
        return {"Contracts", "Conquest", "Scenarios", "Resume", "Settings", "Exit"};
    }
    std::vector<std::string> items;
    for (const auto& preference : Preferences) items.push_back(preference.label);
    items.emplace_back("Save settings");
    items.emplace_back("Back");
    return items;
}

bool MainMenu::enabled(int index) const {
    if (index < 0 || index >= static_cast<int>(labels().size())) return false;
    if (m_state.page() == MainMenuState::Page::Settings && index == static_cast<int>(Preferences.size()))
        return m_settings.status() != SettingsStore::Status::Saving;
    if (m_state.page() != MainMenuState::Page::Main) return true;
    return index == 3 ? m_state.resumeEnabled() : true;
}

bool MainMenu::synchronizeControls() {
    int width, height;
    glfwGetFramebufferSize(glfwGetCurrentContext(), &width, &height);
    if (width <= 0 || height <= 0) return false;
    m_theme = UiTheme::fromProperties();
    m_layout = UiLayout({width, height}, m_theme.scale);
    const auto size = m_layout.size();
    const bool settings = m_state.page() == MainMenuState::Page::Settings;
    const bool dense = settings || m_state.page() == MainMenuState::Page::Scenarios;
    const float top = dense ? 168 : size.y * 0.36f;
    const float rowHeight = dense ? UiMetrics::rowHeight : UiMetrics::buttonHeight;
    const float step = rowHeight + (dense ? UiMetrics::gap : 20);
    const float rowWidth = std::min(settings ? 600.0f : 410.0f, size.x - 64);
    const float left = (size.x - rowWidth) / 2;
    std::vector<UiControl> controls;
    const auto names = labels();
    for (int index = 0; index < static_cast<int>(names.size()); ++index) {
        UiControl item{index, {left, top + index * step, rowWidth, rowHeight}, names[index], enabled(index)};
        if (m_state.page() == MainMenuState::Page::Mode && m_campaign == 1 && index == 3) {
            item.kind = UiControl::Kind::TextInput;
            item.text = m_joinAddress;
            item.textLimit = 255;
        }
        if (m_state.page() == MainMenuState::Page::Main && index == 3)
            item.tooltip = item.enabled ? "Return to the current game." : "Start a game before using Resume.";
        if (settings && index == static_cast<int>(Preferences.size()))
            item.tooltip = item.enabled ? "Write the current preferences to saved settings." : "Saving settings. Please wait.";
        if (settings && index < static_cast<int>(Preferences.size())) {
            const auto& preference = Preferences[index];
            item.tooltip = preference.tooltip;
            const auto value = preference.value();
            if (preference.slider()) {
                item.kind = UiControl::Kind::Slider;
                item.range = {preference.label, preference.minimum, preference.maximum,
                    preference.minimum, false, preference.property()};
                item.value = SettingsStore::number(value);
                item.step = 0.01f;
                item.valueLabel = std::to_string(static_cast<int>(std::round(item.value * 100))) + "%";
            } else if (preference.choices.empty()) {
                item.kind = UiControl::Kind::Toggle;
                item.checked = value == "true";
            } else {
                item.kind = UiControl::Kind::Select;
                for (const auto& choice : preference.choices) {
                    if (choice.first == value) item.selected = static_cast<int>(item.options.size());
                    item.options.push_back({choice.second});
                }
                item.valueLabel = (preference.group == "ui" ? "Custom: " : "Unknown: ") + value;
            }
        }
        controls.push_back(std::move(item));
    }
    const bool changedPage = m_controlsPage != m_state.page();
    if (changedPage) m_controls.reset();
    m_controls.setItems(std::move(controls), {left, top, rowWidth, size.y - top - 76}, size);
    if (changedPage) m_controls.focus(m_selected);
    m_controlsPage = m_state.page();
    m_selected = m_controls.focused();
    return true;
}

glm::vec2 MainMenu::pointer() const {
    int width, height;
    double x, y;
    glfwGetWindowSize(glfwGetCurrentContext(), &width, &height);
    glfwGetCursorPos(glfwGetCurrentContext(), &x, &y);
    if (width <= 0 || height <= 0) return {-1, -1};
    return m_layout.logical({x / width, y / height});
}

void MainMenu::apply(const std::optional<UiAction>& action) {
    m_selected = m_controls.focused();
    if (action && m_state.page() == MainMenuState::Page::Mode && m_campaign == 1 && action->id == 3) {
        m_joinAddress = action->text;
        m_inputError.clear();
    } else if (action) activate(action->id, action->option, action->value);
}

void MainMenu::update(float deltaSec) {
    if (!visible() || !synchronizeControls()) return;
    if (!glfwGetWindowAttrib(glfwGetCurrentContext(), GLFW_FOCUSED)) {
        m_controls.pointerLeave();
        m_lastPointer = glm::dvec2(-1.0);
        m_controls.update(deltaSec);
        return;
    }
    double x, y;
    glfwGetCursorPos(glfwGetCurrentContext(), &x, &y);
    const glm::dvec2 pointer(x, y);
    if (pointer != m_lastPointer) {
        m_lastPointer = pointer;
        apply(m_controls.pointerMove(this->pointer()));
    }
    m_controls.update(deltaSec);
}

void MainMenu::onKeyEvent(int key, int scancode, int action, int mods) {
    (void)scancode;
    if ((action != GLFW_PRESS && action != GLFW_REPEAT) || !synchronizeControls()) return;
    if (auto* editor = m_controls.textEditor()) {
        const bool shift = (mods & GLFW_MOD_SHIFT) != 0;
#ifdef __APPLE__
        const bool shortcut = (mods & GLFW_MOD_SUPER) != 0;
#else
        const bool shortcut = (mods & GLFW_MOD_CONTROL) != 0;
#endif
        if (shortcut && key == GLFW_KEY_A) editor->selectAll();
        else if (shortcut && (key == GLFW_KEY_C || key == GLFW_KEY_X)) {
            if (!editor->selectedText().empty()) {
                glfwSetClipboardString(glfwGetCurrentContext(), editor->selectedText().c_str());
                const char* description = nullptr;
                if (glfwGetError(&description) != GLFW_NO_ERROR)
                    m_inputError = "Clipboard copy failed.";
                else if (key == GLFW_KEY_X) editor->eraseSelection();
            }
        } else if (shortcut && key == GLFW_KEY_V) {
            const char* text = glfwGetClipboardString(glfwGetCurrentContext());
            if (!text) m_inputError = "Clipboard paste failed.";
            else if (!editor->insert(text)) m_inputError = editor->error();
            else m_inputError.clear();
        } else if (key == GLFW_KEY_BACKSPACE) editor->backspace();
        else if (key == GLFW_KEY_DELETE) editor->eraseForward();
        else if (key == GLFW_KEY_LEFT) editor->left(shift);
        else if (key == GLFW_KEY_RIGHT) editor->right(shift);
        else if (key == GLFW_KEY_HOME) editor->move(0, shift);
        else if (key == GLFW_KEY_END) editor->move(editor->value().size(), shift);
        else if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) apply(m_controls.commitText());
        else if (key == GLFW_KEY_TAB) apply(m_controls.key(shift ? UiKey::BackTab : UiKey::Tab));
        return;
    }
    if (key == GLFW_KEY_P && m_state.page() == MainMenuState::Page::Main &&
        m_state.scenarioActive() && action == GLFW_PRESS) m_state.resume();
    std::optional<UiKey> input;
    if (key == GLFW_KEY_UP) input = UiKey::Up;
    if (key == GLFW_KEY_DOWN) input = UiKey::Down;
    if (key == GLFW_KEY_LEFT) input = UiKey::Left;
    if (key == GLFW_KEY_RIGHT) input = UiKey::Right;
    if (key == GLFW_KEY_HOME) input = UiKey::Home;
    if (key == GLFW_KEY_END) input = UiKey::End;
    if (key == GLFW_KEY_TAB) input = mods & GLFW_MOD_SHIFT ? UiKey::BackTab : UiKey::Tab;
    if ((key == GLFW_KEY_ENTER || key == GLFW_KEY_SPACE) && action == GLFW_PRESS) input = UiKey::Activate;
    if (input) apply(m_controls.key(*input));
}

void MainMenu::onTextEvent(unsigned int codepoint) {
    auto* window = glfwGetCurrentContext();
#ifdef __APPLE__
    if (glfwGetKey(window, GLFW_KEY_LEFT_SUPER) == GLFW_PRESS ||
        glfwGetKey(window, GLFW_KEY_RIGHT_SUPER) == GLFW_PRESS) return;
#else
    if (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
        glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS) return;
#endif
    if (auto* editor = m_controls.textEditor()) {
        if (!editor->character(codepoint)) m_inputError = editor->error();
        else m_inputError.clear();
    }
}

void MainMenu::onMouseButtonEvent(int button, int action, int mods) {
    (void)mods;
    if (button != GLFW_MOUSE_BUTTON_LEFT || !synchronizeControls()) return;
    apply(m_controls.pointerButton(action == GLFW_PRESS, pointer()));
}

void MainMenu::onScrollEvent(double offsetX, double offsetY) {
    (void)offsetX;
    if (synchronizeControls()) m_controls.scroll(static_cast<float>(-offsetY * UiMetrics::rowHeight * 3));
}

void MainMenu::activate(int index, int option, float value) {
    if (!enabled(index)) return;
    if (m_state.page() == MainMenuState::Page::Scenarios) {
        if (index == static_cast<int>(ScenarioMenuEntries.size())) {
            m_state.show();
            m_selected = 2;
        } else {
            m_scenario(ScenarioMenuEntries[index].id);
            m_state.startScenario();
        }
        return;
    }
    if (m_state.page() == MainMenuState::Page::Mode) {
        if (index == 0) {
            if (m_campaign == 1) {
                m_conquest();
            } else {
                if (m_startLocalServer) m_startLocalServer();
                m_waitingForServer = true;
                setConnection(m_state.contractsEnabled(), m_note);
            }
        } else if (m_campaign == 1 && (index == 1 || index == 2)) {
            if (m_conquestMultiplayer) m_conquestMultiplayer(index == 1, m_joinAddress);
        } else if (index == (m_campaign == 1 ? 4 : 2)) {
            m_state.show();
            m_selected = m_campaign;
        }
        return;
    }
    if (m_state.page() == MainMenuState::Page::Main) {
        if (index == 0 || index == 1) {
            m_campaign = index;
            m_state.mode();
            m_selected = 0;
        }
        if (index == 2) {
            m_state.scenarios();
            m_selected = 0;
        }
        if (index == 3) m_state.resume();
        if (index == 4) {
            m_state.settings();
            m_selected = 0;
        }
        if (index == 5) glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        return;
    }
    if (index == static_cast<int>(Preferences.size()+1)) {
        m_state.show();
        m_selected = 4;
        return;
    }
    if (index == static_cast<int>(Preferences.size())) { saveSettings(); return; }
    m_saveAttempted = false;
    m_settingsError.clear();
    const auto& preference = Preferences.at(index);
    if (preference.property() == "window.vsync") {
#ifdef __EMSCRIPTEN__
        m_settingsError = "Display timing is controlled by the browser.";
        return;
#else
        const bool vsync = !Property<bool>("window.vsync").get();
        glfwSwapInterval(vsync ? 1 : 0);
        const char* description = nullptr;
        if (glfwGetError(&description) != GLFW_NO_ERROR) {
            glow::warning("Could not change VSync: %;", description);
            m_settingsError = "Could not change VSync. See the log for details.";
            return;
        }
        Property<bool>("window.vsync").set(vsync);
#endif
    } else if (preference.slider()) {
        Property<std::string>(preference.property()).set(SettingsStore::number(value));
    } else if (!preference.choices.empty()) {
        Property<std::string>(preference.property()).set(preference.choices.at(option).first);
    } else {
        Property<bool> toggle(preference.property());
        toggle.set(!toggle.get());
    }
}

void MainMenu::saveSettings() {
    try {
        SettingsStore::Groups groups;
        for (const auto& preference : Preferences) {
            if (groups.count(preference.group) == 0)
                groups[preference.group] = m_settings.group(preference.group);
            groups[preference.group][preference.key] = preference.value();
        }
        m_settings.save(groups);
        m_saveAttempted = true;
        m_settingsError.clear();
    } catch (const std::exception& error) {
        glow::warning("Could not save settings: %;",error.what());
        m_settingsError = "Could not save settings. See the log and retry.";
    }
}

void MainMenu::draw() {
    if (!synchronizeControls()) return;
    int width, height;
    glfwGetFramebufferSize(glfwGetCurrentContext(), &width, &height);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    const bool scenarios = m_state.page() == MainMenuState::Page::Scenarios;
    const bool settings = m_state.page() == MainMenuState::Page::Settings;
    const auto size = m_layout.size();
    m_painter->draw([&]() {
        m_painter->rectangle({0, 0, 1, 1}, m_theme.background);
        const auto text = [&](const std::string& value, float y, float height, glm::vec3 color) {
            m_painter->text(value, m_layout.screen(glm::vec2(size.x / 2, y)), m_layout.textHeight(height),
                color, 0.9f, FontAlign::CENTER);
        };
        text("VOXELLANCER", scenarios || settings ? 64 : size.y * 0.19f, UiMetrics::title, m_theme.text);
        text(settings ? "SETTINGS" : m_state.page() == MainMenuState::Page::Mode ?
            (m_campaign == 1 ? "CONQUEST" : "CONTRACTS") : scenarios ? "SCENARIO SELECTION" : "MAIN MENU",
            scenarios || settings ? 120 : size.y * 0.285f, UiMetrics::heading, m_theme.accent);
        m_controls.draw(*m_painter, m_layout, m_theme);
        std::string status = m_note;
        bool error = false;
        if (!m_inputError.empty()) { status = m_inputError; error = true; }
        if (settings) {
            status = "Changes apply immediately. Save settings to keep them.";
            if (!m_settingsError.empty()) { status = m_settingsError; error = true; }
            else if (m_saveAttempted) {
                if (m_settings.status() == SettingsStore::Status::Saving) status = "Saving settings...";
                else if (m_settings.status() == SettingsStore::Status::Failed) {
                    status = "Could not save settings. Retry Save settings.";
                    error = true;
                } else status = "Settings saved.";
            }
        }
        std::string hint = "Up/Down / Tab: focus   Enter / Space: select   Wheel: scroll   Esc: back";
        if (m_controls.editingText())
            hint = "Enter: confirm   Esc: cancel   Shift + arrows: select   Tab: next";
        else if (m_controls.popupOpen())
            hint = "Up/Down: option   Enter / Space: confirm   Wheel: scroll   Esc: cancel";
        else if (settings && m_selected >= 0 && m_selected < static_cast<int>(Preferences.size()) &&
            Preferences[m_selected].slider())
            hint = "Left/Right: adjust   Home/End: limits   Up/Down / Tab: focus   Esc: back";
        text(hint, size.y - 56, UiMetrics::small, m_theme.muted);
        text(status, size.y - 30, UiMetrics::small, error ? m_theme.danger : m_theme.text);
    });
}
