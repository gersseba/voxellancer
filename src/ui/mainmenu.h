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
    MainMenu(SettingsStore& settings, std::function<void()> contracts,
        std::function<void()> conquest, std::function<void(int)> scenario,
        std::function<void()> startLocalServer = {});
    ~MainMenu() override;

    bool visible() const;
    void toggle();
    // Same as choosing Conquest and Singleplayer, without the local server (used by the UI script).
    void startConquest() { m_conquest(); }
    // Hosts (true) or joins (false) a multiplayer Conquest game.
    void setConquestMultiplayer(std::function<void(bool, const std::string&)> launcher) { m_conquestMultiplayer = std::move(launcher); }
    void setJoinAddress(const std::string& address);
    // Called once the Conquest game is ready to be shown.
    void enterConquest() { m_state.startConquest(); }
    void setConnection(bool ready, const std::string& note);
    void draw();
    void update(float deltaSec) override;
    void onKeyEvent(int key, int scancode, int action, int mods) override;
    void onTextEvent(unsigned int codepoint) override;
    bool wantsTextInput() const override { return m_controls.editingText(); }
    void onMouseButtonEvent(int button, int action, int mods) override;
    void onScrollEvent(double offsetX, double offsetY) override;

private:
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
    int m_selected = 1;
    glm::dvec2 m_lastPointer = glm::dvec2(-1.0);
    std::string m_note = "Connecting to Contracts server. Scenarios are available offline.";
    std::string m_settingsError;
    std::string m_joinAddress = "127.0.0.1";
    std::string m_inputError;
    std::function<void()> m_contracts;
    std::function<void()> m_conquest;
    std::function<void(bool, const std::string&)> m_conquestMultiplayer;
    std::function<void()> m_startLocalServer;
    // Contracts or Conquest, remembered while the singleplayer/multiplayer page is shown.
    int m_campaign = 0;
    bool m_waitingForServer = false;
    std::function<void(int)> m_scenario;
    MainMenuState::Page m_controlsPage = MainMenuState::Page::Playing;
    UiTheme m_theme;
    UiLayout m_layout;
    UiControls m_controls;
    std::unique_ptr<UiPainter> m_painter;
};
