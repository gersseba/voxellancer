#include "gameplay.h"
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "voxeleffect/combateffects.h"
#endif

#include <stdexcept>

#include <glow/logging.h>

#include "client/tcpclient.h"

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include "gamestate/game.h"
#include "gamestate/gameplay/running/gameplayrunning.h"
#include "gamestate/gameplay/paused/gameplaypaused.h"
#include "gamestate/gameplay/input/gameplaynormalinput.h"
#include "gamestate/gameplay/input/gameplayfreecaminput.h"
#include "gameplayscene.h"
#include "benchmark/benchmarkmode.h"

#include "utils/statemachine/trigger.h"
#include "utils/statemachine/triggeredtransition.h"

#include "scenarios/basescenario.h"
#include "scenarios/battlescenario.h"
#include "scenarios/gamescenario.h"
#include "scenarios/frozengamescenario.h"
#include "scenarios/friendlyfirescenario.h"
#include "scenarios/missionscenario.h"
#include "scenarios/scriptedscenario.h"
#include "scenarios/piratescenario.h"
#include "scenarios/largecombatscenario.h"
#include "scenarios/shieldshowcasescenario.h"
#include "scenarios/aicomparisonscenario.h"
#include "scenarios/weaponrangescenario.h"
#include "campaign/conquest/conquestclient.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "campaign/conquest/conquestsession.h"
#include "campaign/conquest/ui/conquestmapview.h"

#include "sound/soundmanager.h"

#include "voxeleffect/voxelparticleengine.h"

#include "world/world.h"
#include "world/god.h"
#include "worldobject/ship.h"
#include "resource/worldobjectbuilder.h"
#include "property/property.h"

#include "player.h"
#include "camera/camerahead.h"
#include "camera/cameradolly.h"
#include "ui/hud/hud.h"
#include "ui/hud/hudoverlay.h"
#include "display/viewer.h"

#include "display/rendering/texturerenderer.h"


GamePlay::GamePlay(Game* game) :
    GameState("In Game", game),
    m_game(game),
    m_scene(new GamePlayScene(*this)),
    m_soundManager(new SoundManager()),
    m_runningState(new GamePlayRunning(this, *World::instance())),
    m_pausedState(new GamePlayPaused(this)),
#ifndef VOXELLANCER_HEADLESS_SERVER
    m_waitingInput(new GamePlayInput(*this, true)),
#endif
    m_normalInput(new GamePlayNormalInput(*this)),
    m_freecamInput(new GamePlayFreecamInput(*this)),
    m_freecamActive(false),
#ifndef VOXELLANCER_HEADLESS_SERVER
    m_mouseCursorFree(false),
#endif
    m_initialScenario(0)
{
    updateView();
    setInitialSubState(m_runningState);

    m_runningState->pauseTrigger().setTarget(new TriggeredTransition(m_runningState, m_pausedState));
    m_pausedState->continueTrigger().setTarget(new TriggeredTransition(m_pausedState, m_runningState));
}

GamePlay::~GamePlay() = default;

Game* GamePlay::game() {
    return m_game;
}

GamePlayScene& GamePlay::scene() {
    return *m_scene;
}

GamePlayRunning& GamePlay::running() {
    return *m_runningState;
}

GamePlayPaused& GamePlay::paused() {
    return *m_pausedState;
}

bool GamePlay::freecamActive() const {
    return m_freecamActive;
}

void GamePlay::setFreecamActive(bool active) {
    m_freecamActive = active;

    if (m_freecamActive) {
        m_freecamInput->setPosition(World::instance()->player().cameraHead().cameraDolly()->position());
        m_freecamInput->setOrientation(World::instance()->player().cameraHead().cameraDolly()->orientation());

        World::instance()->player().move(glm::vec3(0));
        World::instance()->player().rotate(glm::vec3(0));

        Property<bool>("vfx.drawhud").set(false);
    } else {
        Property<bool>("vfx.drawhud").set(true);
    }
}

#ifndef VOXELLANCER_HEADLESS_SERVER
bool GamePlay::waitingForRemoteWorld() const {
    if (!m_runningState->remotePreviewActive()) {
        return false;
    }

    return !m_runningState->remoteWorldReady();
}

GamePlayFreecamInput& GamePlay::freecamInput() {
    return *m_freecamInput;
}

bool GamePlay::mouseCursorFree() const {
    return m_mouseCursorFree;
}

void GamePlay::resizeInput(unsigned int width, unsigned int height) {
    m_normalInput->onResizeEvent(width, height);
    m_freecamInput->onResizeEvent(width, height);
}

void GamePlay::setMouseCursorFree(bool free) {
    m_mouseCursorFree = free;
    refreshMouseCursorMode();
}

void GamePlay::refreshMouseCursorMode() {
    GLFWwindow* window = glfwGetCurrentContext();
    if (window == nullptr) {
        return;
    }

    const bool cursorVisible =
        m_game->mainMenuVisible() ||
        m_mouseCursorFree || m_scene->hudOverlay().focused();
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.canvas.style.cursor = $0 ? "default" : "none"; }, cursorVisible);
#else
    const int desiredMode = cursorVisible
        ? GLFW_CURSOR_NORMAL
        : GLFW_CURSOR_HIDDEN;
    if (glfwGetInputMode(window, GLFW_CURSOR) == desiredMode) {
        return;
    }

    if (!cursorVisible && glfwGetWindowAttrib(window, GLFW_FOCUSED)) {
        int width = 0;
        int height = 0;
        glfwGetWindowSize(window, &width, &height);
        glfwSetCursorPos(window, width / 2.0, height / 2.0);
    }
    glfwSetInputMode(window, GLFW_CURSOR, desiredMode);
#endif
}
#endif

const Scene& GamePlay::scene() const {
    return *m_scene;
}

const CameraHead& GamePlay::cameraHead() const {
    return m_freecamActive ? m_freecamInput->cameraHead() : World::instance()->player().cameraHead();
}

InputHandler& GamePlay::inputHandler() {
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (waitingForRemoteWorld()) {
        return *m_waitingInput;
    }
#endif
    if (m_freecamActive) {
        return *m_freecamInput.get();
    } else {
        return *m_normalInput.get();
    }
}

SoundManager& GamePlay::soundManager() {
    return *m_soundManager;
}

void GamePlay::setInitialScenario(int scenario) {
    m_initialScenario = scenario;
}

AiComparisonScenario* GamePlay::aiComparison() const {
    return dynamic_cast<AiComparisonScenario*>(m_scenario.get());
}

WeaponRangeScenario* GamePlay::weaponRange() const {
    return dynamic_cast<WeaponRangeScenario*>(m_scenario.get());
}

void GamePlay::loadScenario(int i) {
#ifndef __EMSCRIPTEN__
    TextureRenderer loadRenderer("data/textures/loading.dds");
    loadRenderer.display("Loading Scenario...");
#endif

    m_soundManager->stopAll();
#ifndef VOXELLANCER_HEADLESS_SERVER
    World& presentationWorld = *World::instance();
    if (presentationWorld.player().ship()) presentationWorld.player().setTarget(nullptr);
    presentationWorld.particleEngine().clear();
#endif
    if (m_scenario) {
        m_scenario->clear();
    }
    updateView();
    World& world = *World::instance();
    world.setShieldShape(Property<std::string>("gameplay.shieldShape","SPHERE").get());

    switch (i) {
    case 0:
        m_scenario.reset(new ScriptedScenario(world, "data/scripts/scenarios/demo.lua"));
        break;
    case 1:
        m_scenario.reset(new GameScenario(world));
        break;
    case BattleScenario::ScenarioId:
        m_scenario.reset(new BattleScenario(world));
        break;
    case 3:
        m_scenario.reset(new FrozenGameScenario(world));
        break;
    case 4:
        m_scenario.reset(new PirateScenario(world));
        break;
    case 5:
        m_scenario.reset(new FriendlyFireScenario(world));
        break;
    case ShieldShowcaseScenario::ScenarioId:
        m_scenario.reset(new ShieldShowcaseScenario(world));
        break;
    case LargeCombatScenario::ScenarioId:
        m_scenario.reset(new LargeCombatScenario(world));
        break;
    case AiComparisonScenario::ScenarioId:
        m_scenario.reset(new AiComparisonScenario(world));
        break;
    case WeaponRangeScenario::ScenarioId:
        m_scenario.reset(new WeaponRangeScenario(world));
        break;
#ifndef VOXELLANCER_HEADLESS_SERVER
    case ConquestCombatScenario::ScenarioId:
        m_scenario.reset(new ConquestCombatScenario(world, {m_conquestPlan.hostiles, m_conquestPlan.fleet, m_conquestPlan.hostileShips}));
        break;
#endif
    default:
        m_scenario.reset(new BaseScenario(world));
    }

    m_scenario->load();
}

#ifndef VOXELLANCER_HEADLESS_SERVER
void GamePlay::startLocalScenario(int scenario) {
    endConquest();
    m_runningState->setLocalScenarioActive(true);
    if (m_freecamActive) setFreecamActive(false);
    m_scene->hudOverlay().setFocused(false);
    setMouseCursorFree(false);
    World::instance()->player().move(glm::vec3(0));
    World::instance()->player().rotate(glm::vec3(0));
    loadScenario(scenario);
}

void GamePlay::returnToContracts() {
    if (!m_runningState->localScenarioActive()) return;
    endConquest();
    if (m_freecamActive) setFreecamActive(false);
    m_scene->hudOverlay().setFocused(false);
    setMouseCursorFree(false);
    World::instance()->player().move(glm::vec3(0));
    World::instance()->player().rotate(glm::vec3(0));
    loadScenario(99);
    createContractPresentation();
    m_runningState->setLocalScenarioActive(false);
}

#ifdef __EMSCRIPTEN__
void GamePlay::startConquest() {
#else
void GamePlay::startConquest(std::unique_ptr<conquest::ConquestClient> client) {
#endif
    endConquest();
#ifndef __EMSCRIPTEN__
    m_conquestClient = std::move(client);
    if (!m_conquestClient)
#endif
        m_conquest = std::make_unique<conquest::ConquestSession>();
    m_conquestActive = true;
    m_runningState->setLocalScenarioActive(true);
    if (m_freecamActive) setFreecamActive(false);
    m_scene->hudOverlay().setFocused(false);
    World::instance()->player().move(glm::vec3(0));
    World::instance()->player().rotate(glm::vec3(0));
    loadScenario(99);
    createConquestPresentation();
}

void GamePlay::endConquest() {
#ifndef __EMSCRIPTEN__
    if (m_combatJoined) {
        m_runningState->disconnectRemotePreview();
        m_combatJoined = false;
    }
    m_combatJoinAttempts = 0;
#endif
    m_conquestActive = false;
    m_conquestView.reset();
    m_conquest.reset();
#ifndef __EMSCRIPTEN__
    m_conquestClient.reset();
#endif
}

conquest::ConquestSession* GamePlay::conquest() const {
    if (!m_conquestActive) return nullptr;
#ifndef __EMSCRIPTEN__
    if (m_conquestClient) return &m_conquestClient->session();
#endif
    return m_conquest.get();
}

bool GamePlay::conquestMapVisible() const {
#ifndef __EMSCRIPTEN__
    if (m_conquestClient && !m_conquestClient->ready()) return false;
#endif
    return conquest() && conquest()->mode() != conquest::ConquestSession::Mode::Combat;
}

void GamePlay::launchConquestCombat() {
    if (!conquest() || conquest()->mode() != conquest::ConquestSession::Mode::Briefing) return;
#ifndef __EMSCRIPTEN__
    // On a server the fight runs there; updateConquest joins it once the server announces it.
    if (m_conquestClient) {
        conquest()->beginCombat();
        return;
    }
#endif
    const auto* briefing = conquest()->briefing();
    m_conquestPlan = {briefing->hostiles, conquest()->ships(), conquest()->hostileWave()};
    m_conquestView.reset();
    enterConquestCombatView();
    conquest()->beginCombat();
    loadScenario(ConquestCombatScenario::ScenarioId);
}

void GamePlay::enterConquestCombatView() {
    // The map parks the camera rigidly; combat flight wants the default camera inertia back.
    World::instance()->player().cameraHead().cameraDolly()->setInertia(80.0f, 80.0f);
    World::instance()->player().move(glm::vec3(0));
    World::instance()->player().rotate(glm::vec3(0));
}

#ifndef __EMSCRIPTEN__
void GamePlay::joinConquestCombat(std::uint16_t port) {
    auto client = std::make_unique<TcpClient>();
    const auto& address = m_conquestClient ? m_conquestClient->address() : std::string();
    if (!(address.empty() ? client->connectLocal(port) : client->connectRemote(address, port))) {
        if (++m_combatJoinAttempts == 300) glow::warning("Could not join the Conquest combat: %;", client->lastError());
        return;
    }
    m_conquestView.reset();
    enterConquestCombatView();
    loadScenario(99);
    createContractPresentation();
    m_runningState->connectRemotePreview(std::move(client));
    m_runningState->setLocalScenarioActive(false);
    m_combatJoined = true;
}

void GamePlay::leaveConquestCombat() {
    m_runningState->setLocalScenarioActive(true);
    m_runningState->disconnectRemotePreview();
    m_combatJoined = false;
    m_combatJoinAttempts = 0;
    loadScenario(99);
    createConquestPresentation();
}
#endif

void GamePlay::updateConquest(float deltaSec) {
    auto* session = conquest();
    if (!session) return;
#ifndef __EMSCRIPTEN__
    if (m_conquestClient) {
        m_conquestClient->update(deltaSec);
        if (!m_conquestClient->connected()) {
            endConquest();
            m_game->conquestEnded("The Conquest server connection was lost.");
            return;
        }
        if (!m_conquestClient->ready()) return;
        const bool fighting = session->mode() == conquest::ConquestSession::Mode::Combat;
        if (fighting && !m_combatJoined && m_conquestClient->combatPort()) joinConquestCombat(m_conquestClient->combatPort());
        else if (!fighting && m_combatJoined) leaveConquestCombat();
        m_runningState->setSpectating(fighting && m_conquestClient->spectating());
    }
#endif
    session->setOptions(Property<bool>("general.playerShipUndestroyable"), Property<bool>("general.unlimitedFunds"));
    if (m_game->mainMenuVisible()) return;
    using Mode = conquest::ConquestSession::Mode;
    if (session->mode() != Mode::Combat && m_conquestView)
        m_conquestView->update(*World::instance(), *session);
    if (session->mode() == Mode::Map) {
        session->update(deltaSec);
    } else if (session->mode() == Mode::Combat) {
        auto* combat = dynamic_cast<ConquestCombatScenario*>(m_scenario.get());
        if (!combat) return;
        combat->update();
        if (!combat->finished()) return;
        session->applyRocketsLeft(combat->rocketsLeft());
        session->endCombat(combat->playerAlive(), combat->alliesSurvived(), combat->hostilesRemaining());
        loadScenario(99);
        createConquestPresentation();
    }
}

void GamePlay::createConquestPresentation() {
    createContractPresentation();
    m_conquestView = std::make_unique<conquest::ConquestMapView>();
    m_conquestView->build(*World::instance(), *conquest());
}

void GamePlay::createContractPresentation() {
    World& world = *World::instance();
    Ship* ship = WorldObjectBuilder("contractship", world).buildShip();
    world.god().scheduleSpawn(ship);
    world.god().spawn();
    if (!world.entityId(ship)) {
        throw std::runtime_error("Could not create the contract camera presentation ship.");
    }
    world.player().setShip(ship);
}
#endif

void GamePlay::update(float deltaSec) {
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (!m_scene->developerConsoleVisible() && !m_game->mainMenuVisible())
        World::instance()->combatEffects().advance(deltaSec);
#endif
    if (!m_game->mainMenuVisible()) {
        if (auto* range = weaponRange()) range->update(deltaSec);
    }
#ifndef VOXELLANCER_HEADLESS_SERVER
    updateConquest(deltaSec);
#endif
#ifndef VOXELLANCER_HEADLESS_SERVER
    m_scene->applyDeveloperConfiguration();
    refreshMouseCursorMode();
    if (m_scene->hudOverlay().focused()) {
        GLFWwindow* window = glfwGetCurrentContext();
        if (window != nullptr) {
            double cursorX = 0.0;
            double cursorY = 0.0;
            int width = 0;
            int height = 0;
            glfwGetCursorPos(window, &cursorX, &cursorY);
            glfwGetWindowSize(window, &width, &height);
            if (width > 0 && height > 0) {
                m_scene->hudOverlay().updatePointer(
                    static_cast<float>(cursorX / width),
                    static_cast<float>(cursorY / height));
            }
        }
    }
#endif
#ifdef __EMSCRIPTEN__
    // Read the latest local-server snapshot before targeting this frame's input.
    GameState::update(deltaSec);
#endif
    if (m_game->mainMenuVisible()) {
        m_runningState->submitRemoteInput(glm::vec3(0), glm::vec3(0), false);
    } else {
        inputHandler().update(deltaSec);
    }

    if (m_freecamActive) {
        m_soundManager->setListener(m_freecamInput->cameraHead().position(), m_freecamInput->cameraHead().orientation());
    } else {
        m_soundManager->setListener(World::instance()->player().cameraHead().position(), World::instance()->player().cameraHead().orientation());
    }

#ifndef __EMSCRIPTEN__
    GameState::update(deltaSec);
#endif
    m_scene->update(deltaSec);
}

void GamePlay::onEntered() {
    GameState::onEntered();
    m_soundManager->activate();
    loadScenario(m_initialScenario);
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_game->mainMenuEnabled()) {
        createContractPresentation();
    }
    refreshMouseCursorMode();
#endif
}

void GamePlay::onLeft() {
    m_soundManager->deactivate();
#ifndef VOXELLANCER_HEADLESS_SERVER
    m_mouseCursorFree = false;
    m_scene->hudOverlay().setFocused(false);
    refreshMouseCursorMode();
#endif
    GameState::onLeft();
}

void GamePlay::updateView() {
    World::instance()->player().hud().setView(&m_game->viewer().view());
}
