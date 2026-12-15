#include "campaign/conquest/conquestclient.h"
#include "game.h"

#include <GL/glew.h>

#include "etc/contextprovider.h"

#include "display/viewer.h"

#include "utils/statemachine/trigger.h"
#include "utils/statemachine/triggeredtransition.h"

#include "gamestate/gameplay/gameplay.h"
#include "gamestate/gameplay/gameplayscene.h"
#include "gamestate/gameplay/running/gameplayrunning.h"
#include "gamestate/intro/intro.h"
#include "world/basescenario.h"
#include "ui/mainmenu.h"
#include "settings/settingsstore.h"
#include "utils/filesystem.h"


Game::Game(bool showIntro):
    GameState("Game", nullptr),
    m_settings(std::make_unique<SettingsStore>(FileSystem::userConfigDir() + "/settings.ini")),
    m_viewer(new Viewer(Viewport(0, 0, ContextProvider::instance()->resolution().width(), ContextProvider::instance()->resolution().height()))),
    m_gamePlay(new GamePlay(this)),
    m_intro(new Intro(this)),
    m_lastDrawTime(),
    m_smoothedFps(0.0f)
{
    if (showIntro) {
        setInitialSubState(m_intro);
        m_intro->overTrigger().setTarget(new TriggeredTransition(m_intro, m_gamePlay));
    } else {
        setInitialSubState(m_gamePlay);
    }
}

Game::~Game() = default;

GamePlay& Game::gamePlay() {
    return *m_gamePlay;
}

const Scene& Game::scene() const {
    assert(currentSubState());
    const GameState* subState = dynamic_cast<const GameState*>(currentSubState());
    return subState->scene();
}

const CameraHead& Game::cameraHead() const {
    assert(currentSubState());
    const GameState* subState = dynamic_cast<const GameState*>(currentSubState());
    return subState->cameraHead();
}

InputHandler& Game::inputHandler() {
    if (mainMenuVisible()) {
        return *m_mainMenu;
    }
    assert(currentSubState());
    GameState* subState = dynamic_cast<GameState*>(currentSubState());
    return subState->inputHandler();
}

Viewer& Game::viewer() {
    return *m_viewer;
}

SettingsStore& Game::settings() { return *m_settings; }

void Game::enableMainMenu() {
    m_mainMenu = std::make_unique<MainMenu>(
        *m_settings,
        [this]() {
            if (!m_conquestLauncher) {
                m_gamePlay->startConquest();
                m_mainMenu->enterConquest();
            } else if (!m_conquestPending) {
                m_conquestPending = true;
                m_conquestNote = "Starting the Conquest server...";
                m_conquestLauncher();
            }
        },
        [this](int scenario) { m_gamePlay->startLocalScenario(scenario); });
    m_mainMenu->setConquestMultiplayer([this](bool host, const std::string& address) {
        if (!m_conquestMultiplayerLauncher || m_conquestPending) return;
        m_conquestPending = true;
        m_conquestNote = host ? "Starting the multiplayer lobby..." : "Joining the multiplayer game...";
        m_conquestMultiplayerLauncher(host, address);
    });
    m_mainMenu->setCombatControl(
        [this]() { return m_gamePlay->conquestCombatRunning(); },
        [this]() { m_gamePlay->endConquestCombat(); });
    setInitialSubState(m_gamePlay);
    m_gamePlay->setInitialScenario(BaseScenario::ScenarioId);
}

bool Game::mainMenuEnabled() const {
    return m_mainMenu != nullptr;
}

bool Game::mainMenuVisible() const {
    return m_mainMenu && m_mainMenu->visible();
}

void Game::toggleMainMenu() {
    if (m_mainMenu) {
        m_mainMenu->toggle();
        m_gamePlay->refreshMouseCursorMode();
    }
}

void Game::startConquestFromMenu() {
    if (m_mainMenu) {
        m_mainMenu->startConquest();
        m_gamePlay->refreshMouseCursorMode();
    }
}

void Game::setConquestLauncher(std::function<void()> launcher) {
    m_conquestLauncher = std::move(launcher);
}

void Game::setConquestMultiplayerLauncher(std::function<void(bool, const std::string&)> launcher) {
    m_conquestMultiplayerLauncher = std::move(launcher);
}

void Game::setJoinAddress(const std::string& address) {
    if (m_mainMenu) m_mainMenu->setJoinAddress(address);
}

void Game::conquestConnected(std::unique_ptr<conquest::ConquestClient> client) {
    m_conquestPending = false;
    m_conquestNote.clear();
    m_gamePlay->startConquest(std::move(client));
    if (m_mainMenu) m_mainMenu->enterConquest();
    m_gamePlay->refreshMouseCursorMode();
}

void Game::conquestFailed(const std::string& error) {
    m_conquestPending = false;
    m_conquestNote = error;
}

void Game::conquestEnded(const std::string& reason) {
    m_conquestNote = reason;
    if (m_mainMenu) m_mainMenu->toggle();
    m_gamePlay->refreshMouseCursorMode();
}

void Game::setConnectionError(const std::string& error) {
    m_connectionError = error;
}

void Game::update(float deltaSec) {
    GameState::update(deltaSec);

    if (m_mainMenu) {
        const auto& running = m_gamePlay->running();
        std::string note = "Scenarios run offline. Conquest starts its own server.";
        if (!m_connectionError.empty()) {
            note = m_connectionError + " Restart the game to retry.";
        } else if (!running.remoteConnectionError().empty()) {
            note = running.remoteConnectionError() + " Restart to reconnect.";
        }
        if (!m_conquestNote.empty()) note = m_conquestNote;
        m_mainMenu->setNote(note);
        if (mainMenuVisible()) {
            m_mainMenu->update(deltaSec);
        }
        m_gamePlay->refreshMouseCursorMode();
    }
    m_viewer->update(deltaSec);
}

void Game::draw() {
    const auto now = std::chrono::steady_clock::now();
    if (m_lastDrawTime.time_since_epoch().count() != 0) {
        const std::chrono::duration<float> frameDuration = now - m_lastDrawTime;
        if (frameDuration.count() > 0.0f) {
            const float instantaneousFps = 1.0f / frameDuration.count();
            m_smoothedFps = m_smoothedFps == 0.0f
                ? instantaneousFps
                : glm::mix(m_smoothedFps, instantaneousFps, 0.15f);
        }
    }
    m_lastDrawTime = now;
    m_gamePlay->scene().setFps(m_smoothedFps);

    if (mainMenuVisible()) {
        m_mainMenu->draw();
        return;
    }
    m_viewer->draw(scene(), cameraHead());
}
