#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "input/inputhandler.h"
#include "ui/uicontrols.h"
#include "ui/uistyle.h"
#include "ui/mainmenustate.h"

class UiPainter;
class SettingsStore;

class MainMenu : public InputHandler {
public:
    MainMenu(SettingsStore& settings,
        std::function<void()> conquest, std::function<void(int)> scenario);
    ~MainMenu() override;

    bool visible() const;
    void toggle();
    // Same as choosing Conquest and Singleplayer (used by the UI script).
    void startConquest() { m_conquest(); }
    // Hosts (true) or joins (false) a multiplayer Conquest game.
    void setConquestMultiplayer(std::function<void(bool, const std::string&)> launcher) { m_conquestMultiplayer = std::move(launcher); }
    // Adds an "End combat" entry to the main page while `running` is true; choosing it calls `end` and
    // returns to the game.
    void setCombatControl(std::function<bool()> running, std::function<void()> end) {
        m_combatRunning = std::move(running);
        m_endCombat = std::move(end);
    }
    void setJoinAddress(const std::string& address);
    // Called once the Conquest game is ready to be shown.
    void enterConquest() { m_state.startConquest(); }
    void setNote(const std::string& note) { m_note = note; }
    void draw();
    void update(float deltaSec) override;
    void onKeyEvent(int key, int scancode, int action, int mods) override;
    void onTextEvent(unsigned int codepoint) override;
    bool wantsTextInput() const override { return m_controls.editingText(); }
    void onMouseButtonEvent(int button, int action, int mods) override;
    void onScrollEvent(double offsetX, double offsetY) override;

private:
    bool combatRunning() const;
    int mainEntry(int index) const;
    std::vector<std::string> labels() const;
    bool enabled(int index) const;
    glm::vec2 pointer() const;
    bool synchronizeControls();
    void apply(const std::optional<UiAction>& action);
    void activate(int index, int option = -1, float value = 0);
    void saveSettings();

    MainMenuState m_state;
    SettingsStore& m_settings;
    bool m_saveAttempted = false;
    int m_selected = 0;
    glm::dvec2 m_lastPointer = glm::dvec2(-1.0);
    std::string m_note = "Scenarios run offline. Conquest starts its own server.";
    std::string m_settingsError;
    std::string m_joinAddress = "127.0.0.1";
    std::string m_inputError;
    std::function<void()> m_conquest;
    std::function<void(bool, const std::string&)> m_conquestMultiplayer;
    std::function<void(int)> m_scenario;
    std::function<bool()> m_combatRunning;
    std::function<void()> m_endCombat;
    MainMenuState::Page m_controlsPage = MainMenuState::Page::Playing;
    UiTheme m_theme;
    UiLayout m_layout;
    UiControls m_controls;
    std::unique_ptr<UiPainter> m_painter;
};
