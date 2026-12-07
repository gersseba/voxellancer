#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <glow/ref_ptr.h>
#include <glm/glm.hpp>

#include "etc/contextdependant.h"
#include "input/inputhandler.h"
#include "ui/mainmenustate.h"

namespace glow { class Program; }
class ScreenQuad;
class SettingsStore;

class MainMenu : public InputHandler, public ContextDependant {
public:
    MainMenu(SettingsStore& settings, std::function<void()> contracts,
        std::function<void()> conquest, std::function<void(int)> scenario,
        std::function<void()> startLocalServer = {});
    ~MainMenu() override;

    bool visible() const;
    void toggle();
    // Same as choosing Conquest and Singleplayer, without the local server (used by the UI script).
    void startConquest() { m_conquest(); }
    // Called once the Conquest game is ready to be shown.
    void enterConquest() { m_state.startConquest(); }
    void setConnection(bool ready, const std::string& note);
    void draw();
    void update(float deltaSec) override;
    void onKeyEvent(int key, int scancode, int action, int mods) override;
    void onMouseButtonEvent(int button, int action, int mods) override;

private:
    std::vector<std::string> labels() const;
    bool enabled(int index) const;
    int itemAtPointer() const;
    float buttonTop() const;
    float buttonStep() const;
    float buttonHeight() const;
    void activate(int index);
    void selectNext(int direction);
    void saveSettings();
    void rectangle(const glm::vec4& bounds, const glm::vec3& color);
    void initialize();
    void beforeContextDestroy() override;
    void afterContextRebuild() override;

    MainMenuState m_state;
    SettingsStore& m_settings;
    bool m_saveAttempted = false;
    int m_selected = 1;
    int m_pressed = -1;
    glm::dvec2 m_lastPointer = glm::dvec2(-1.0);
    std::string m_note = "Connecting to Contracts server. Scenarios are available offline.";
    std::string m_settingsError;
    std::function<void()> m_contracts;
    std::function<void()> m_conquest;
    std::function<void()> m_startLocalServer;
    // Contracts or Conquest, remembered while the singleplayer/multiplayer page is shown.
    int m_campaign = 0;
    bool m_waitingForServer = false;
    std::function<void(int)> m_scenario;
    std::unique_ptr<ScreenQuad> m_quad;
    glow::ref_ptr<glow::Program> m_program;
};
