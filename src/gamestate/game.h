#pragma once

#include <chrono>
#include <functional>
#include <memory>

#include <string>

#include "gamestate.h"


class GamePlay;
class Intro;
class Viewer;
class MainMenu;
namespace conquest { class ConquestClient; }
class SettingsStore;

/**
 * Mainstate of the Game, entered once when libraries and context are setup
 * and left just before they are teared down again
 */
class Game: public GameState {
public:
    Game(bool showIntro);
    ~Game();

    GamePlay& gamePlay();

    virtual const Scene& scene() const override;
    virtual const CameraHead& cameraHead() const override;

    virtual InputHandler& inputHandler() override;

    Viewer& viewer();
    SettingsStore& settings();
    void enableMainMenu();
    bool mainMenuEnabled() const;
    bool mainMenuVisible() const;
    void toggleMainMenu();
    void startConquestFromMenu();
    // Starts a Conquest game on a forked server; without a launcher the game runs locally.
    void setConquestLauncher(std::function<void()> launcher);
    // Hosts (true) or joins (false) a multiplayer Conquest game.
    void setConquestMultiplayerLauncher(std::function<void(bool, const std::string&)> launcher);
    void setJoinAddress(const std::string& address);
#ifndef __EMSCRIPTEN__
    void conquestConnected(std::unique_ptr<conquest::ConquestClient> client);
#endif
    void conquestFailed(const std::string& error);
    void conquestEnded(const std::string& reason);
    void setConnectionError(const std::string& error);
    // Called when the player picks singleplayer; forks the local server process.
    void setLocalServerLauncher(std::function<void()> launcher);

    virtual void update(float deltaSec) override;
    void draw();


protected:
    std::unique_ptr<SettingsStore> m_settings;
    std::unique_ptr<Viewer> m_viewer;

    GamePlay* m_gamePlay;
    Intro* m_intro;
    std::chrono::steady_clock::time_point m_lastDrawTime;
    float m_smoothedFps;
    std::unique_ptr<MainMenu> m_mainMenu;
    std::string m_connectionError;
    std::function<void()> m_localServerLauncher;
    std::function<void()> m_conquestLauncher;
    std::function<void(bool, const std::string&)> m_conquestMultiplayerLauncher;
    std::string m_conquestNote;
    bool m_conquestPending = false;
};
