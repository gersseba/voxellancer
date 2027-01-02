#include "gameplay.h"
#include "voxeleffect/combateffects.h"

#include <stdexcept>

#include <glow/logging.h>

#include "client/tcpclient.h"

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include "platform/platform.h"
#include "gamestate/game.h"
#include "gamestate/gameplay/running/gameplayrunning.h"
#include "gamestate/gameplay/paused/gameplaypaused.h"
#include "gamestate/gameplay/input/gameplaynormalinput.h"
#include "gamestate/gameplay/input/gameplayfreecaminput.h"
#include "gameplayscene.h"
#include "benchmark/benchmarkmode.h"

#include "utils/statemachine/trigger.h"
#include "utils/statemachine/triggeredtransition.h"

#include "world/basescenario.h"
#include "scenarios/largecombatscenario.h"
#include "scenarios/aiduelscenario.h"
#include "scenarios/weaponrangescenario.h"
#include "campaign/conquest/conquestclient.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "campaign/conquest/conquestenvironment.h"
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
    m_runningState(new GamePlayRunning(this, world())),
    m_pausedState(new GamePlayPaused(this)),
    m_waitingInput(new GamePlayInput(*this, true)),
    m_normalInput(new GamePlayNormalInput(*this)),
    m_freecamInput(new GamePlayFreecamInput(*this)),
    m_freecamActive(false),
    m_mouseCursorFree(false),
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

World& GamePlay::world() const {
    return *World::instance();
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
        m_freecamInput->setPosition(world().player().cameraHead().cameraDolly()->position());
        m_freecamInput->setOrientation(world().player().cameraHead().cameraDolly()->orientation());

        world().player().move(glm::vec3(0));
        world().player().rotate(glm::vec3(0));

        Property<bool>("vfx.drawhud").set(false);
    } else {
        Property<bool>("vfx.drawhud").set(true);
    }
}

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
    platform::setCursorVisible(
        m_game->mainMenuVisible() || m_mouseCursorFree || m_scene->hudOverlay().focused());
}

const Scene& GamePlay::scene() const {
    return *m_scene;
}

const CameraHead& GamePlay::cameraHead() const {
    return m_freecamActive ? m_freecamInput->cameraHead() : world().player().cameraHead();
}

InputHandler& GamePlay::inputHandler() {
    if (waitingForRemoteWorld()) {
        return *m_waitingInput;
    }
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

AiDuelScenario* GamePlay::aiDuel() const {
    return dynamic_cast<AiDuelScenario*>(m_scenario.get());
}

void GamePlay::loadAiDuel(std::size_t index) {
    m_aiDuel = index;
    loadScenario(AiDuelScenario::ScenarioId);
}

WeaponRangeScenario* GamePlay::weaponRange() const {
    return dynamic_cast<WeaponRangeScenario*>(m_scenario.get());
}

void GamePlay::loadScenario(int i) {
    if (!platform::IsWeb) {
        TextureRenderer loadRenderer("data/textures/loading.dds");
        loadRenderer.display("Loading Scenario...");
    }

    m_soundManager->stopAll();
    World& presentationWorld = world();
    if (presentationWorld.player().ship()) presentationWorld.player().setTarget(nullptr);
    presentationWorld.particleEngine().clear();
    if (m_scenario) {
        m_scenario->clear();
    }
    updateView();
    World& world = this->world();
    world.setShieldShape(Property<std::string>("gameplay.shieldShape","SPHERE").get());

    switch (i) {
    case ConquestCombatScenario::SkirmishId:
        {
            auto plan = ConquestCombatScenario::skirmish();
            plan.environment = m_skirmishEnvironment;
            m_scenario.reset(new ConquestCombatScenario(world, std::move(plan)));
        }
        break;
    case ConquestCombatScenario::PracticeId:
        m_scenario.reset(new ConquestCombatScenario(world, ConquestCombatScenario::practice()));
        break;
    case LargeCombatScenario::ScenarioId:
        m_scenario.reset(new LargeCombatScenario(world));
        break;
    case AiDuelScenario::ScenarioId:
        m_scenario.reset(new AiDuelScenario(world, m_aiDuel));
        break;
    case WeaponRangeScenario::ScenarioId:
        m_scenario.reset(m_rangeLoadout ? new WeaponRangeScenario(world, *m_rangeLoadout) : new WeaponRangeScenario(world));
        break;
    case ConquestCombatScenario::ScenarioId:
        {
            ConquestCombatScenario::Plan plan{m_conquestPlan.hostiles, m_conquestPlan.fleet, m_conquestPlan.hostileShips};
            plan.environment = m_conquestPlan.environment;
            m_scenario.reset(new ConquestCombatScenario(world, std::move(plan)));
        }
        break;
    default:
        m_scenario.reset(new BaseScenario(world));
    }

    m_scenario->load();
}

std::vector<std::uint8_t> GamePlay::combatEnvironment() const {
    if (conquestMapVisible()) return {};
    if (m_runningState->remotePreviewActive()) return m_runningState->remoteEnvironment();
    const auto* combat = dynamic_cast<const ConquestCombatScenario*>(m_scenario.get());
    return combat ? conquest::encodeEnvironment(combat->setup().environment) : std::vector<std::uint8_t>();
}

void GamePlay::startLocalScenario(int scenario) {
    endConquest();
    m_runningState->setLocalScenarioActive(true);
    if (m_freecamActive) setFreecamActive(false);
    m_scene->hudOverlay().setFocused(false);
    setMouseCursorFree(false);
    world().player().move(glm::vec3(0));
    world().player().rotate(glm::vec3(0));
    loadScenario(scenario);
}

void GamePlay::startConquest(std::unique_ptr<conquest::ConquestClient> client) {
    endConquest();
    m_conquestClient = std::move(client);
    if (!m_conquestClient)
        m_conquest = std::make_unique<conquest::ConquestSession>();
    m_conquestActive = true;
    m_runningState->setLocalScenarioActive(true);
    if (m_freecamActive) setFreecamActive(false);
    m_scene->hudOverlay().setFocused(false);
    world().player().move(glm::vec3(0));
    world().player().rotate(glm::vec3(0));
    loadScenario(BaseScenario::ScenarioId);
    createConquestPresentation();
}

void GamePlay::endConquest() {
    if (m_combatJoined) {
        m_runningState->disconnectRemotePreview();
        m_combatJoined = false;
    }
    m_combatJoinAttempts = 0;
    m_conquestActive = false;
    m_conquestView.reset();
    m_conquest.reset();
    m_conquestClient.reset();
}

conquest::ConquestSession* GamePlay::conquest() const {
    if (!m_conquestActive) return nullptr;
    if (m_conquestClient) return &m_conquestClient->session();
    return m_conquest.get();
}

bool GamePlay::conquestMapVisible() const {
    if (m_conquestClient && !m_conquestClient->ready()) return false;
    return conquest() && conquest()->mode() != conquest::ConquestSession::Mode::Combat;
}

void GamePlay::launchConquestCombat() {
    if (!conquest() || conquest()->mode() != conquest::ConquestSession::Mode::Briefing) return;
    // On a server the fight runs there; updateConquest joins it once the server announces it.
    if (m_conquestClient) {
        conquest()->beginCombat();
        return;
    }
    const auto* briefing = conquest()->briefing();
    m_conquestPlan = {briefing->hostiles, conquest()->fieldedShips(), conquest()->hostileWave(),
        conquest()->combatEnvironment()};
    m_conquestView.reset();
    enterConquestCombatView();
    conquest()->beginCombat();
    loadScenario(ConquestCombatScenario::ScenarioId);
}

void GamePlay::enterConquestCombatView() {
    // The map parks the camera rigidly; combat flight wants the default camera inertia back.
    world().player().cameraHead().cameraDolly()->setInertia(80.0f, 80.0f);
    world().player().move(glm::vec3(0));
    world().player().rotate(glm::vec3(0));
}

void GamePlay::joinConquestCombat(std::uint16_t port) {
    auto client = std::make_unique<TcpClient>();
    const auto& address = m_conquestClient ? m_conquestClient->address() : std::string();
    if (!(address.empty() ? client->connectLocal(port) : client->connectRemote(address, port))) {
        if (++m_combatJoinAttempts == 300) glow::warning("Could not join the Conquest combat: %;", client->lastError());
        return;
    }
    m_conquestView.reset();
    enterConquestCombatView();
    loadScenario(BaseScenario::ScenarioId);
    createPresentationShip();
    m_runningState->connectRemotePreview(std::move(client));
    m_runningState->setLocalScenarioActive(false);
    m_combatJoined = true;
}

void GamePlay::leaveConquestCombat() {
    m_runningState->setLocalScenarioActive(true);
    m_runningState->disconnectRemotePreview();
    m_combatJoined = false;
    m_combatJoinAttempts = 0;
    loadScenario(BaseScenario::ScenarioId);
    createConquestPresentation();
}

bool GamePlay::conquestCombatRunning() const {
    const auto* session = conquest();
    return session && session->canEndCombat();
}

bool GamePlay::shipLost() const {
    const auto* session = conquest();
    return session && session->mode() == conquest::ConquestSession::Mode::Combat && m_runningState->spectating() &&
        session->assisting() != conquest::ConquestSession::Assist::Spectator;
}

void GamePlay::endConquestCombat() {
    if (auto* session = conquest()) session->requestEndCombat();
}

void GamePlay::updateConquest(float deltaSec) {
    auto* session = conquest();
    if (!session) return;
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
        // Spectating hides all UI and hands over a free camera.
        const bool spectating = fighting && m_conquestClient->spectating();
        if (spectating != m_runningState->spectating()) {
            m_runningState->setSpectating(spectating);
            setFreecamActive(spectating);
        }
    }
    session->setOptions(Property<bool>("general.playerShipUndestroyable"), Property<bool>("general.unlimitedFunds"));
    if (!m_conquestClient) session->heal(deltaSec);
    if (m_game->mainMenuVisible()) return;
    using Mode = conquest::ConquestSession::Mode;
    if (session->mode() != Mode::Combat && m_conquestView)
        m_conquestView->update(world(), *session);
    if (session->mode() == Mode::Map) {
        session->update(deltaSec);
    } else if (session->mode() == Mode::Combat) {
        auto* combat = dynamic_cast<ConquestCombatScenario*>(m_scenario.get());
        if (!combat) return;
        if (session->takeEndRequest()) combat->abort();
        if (!m_conquestClient) {
            // Without a ship the pilot watches from a free camera until they take over the next wingman.
            const bool lost = !combat->finished() && !combat->keepPlayerFlying(deltaSec);
            if (lost != m_runningState->spectating()) {
                m_runningState->setSpectating(lost);
                setFreecamActive(lost);
            }
        }
        if (!combat->finished()) return;
        session->endCombat(combat->playerAlive(), combat->alliesSurvived(), combat->hostilesRemaining(), combat->report());
        loadScenario(BaseScenario::ScenarioId);
        createConquestPresentation();
    }
}

void GamePlay::createConquestPresentation() {
    createPresentationShip();
    m_conquestView = std::make_unique<conquest::ConquestMapView>();
    m_conquestView->setEffects(&m_mapEffects);
    m_conquestView->build(world(), *conquest());
}

void GamePlay::createPresentationShip() {
    World& world = this->world();
    Ship* ship = WorldObjectBuilder("bolt", world).buildShip();
    world.god().scheduleSpawn(ship);
    world.god().spawn();
    if (!world.entityId(ship)) {
        throw std::runtime_error("Could not create the presentation ship.");
    }
    world.player().setShip(ship);
}

void GamePlay::update(float deltaSec) {
    if (!m_scene->virtualBaseVisible() && !m_game->mainMenuVisible())
        world().combatEffects().advance(deltaSec);
    if (!m_game->mainMenuVisible()) {
        if (auto* range = weaponRange()) range->update(deltaSec);
    }
    updateConquest(deltaSec);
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
    // The browser reads the latest local-server snapshot before targeting this frame's input.
    if (platform::IsWeb) GameState::update(deltaSec);
    if (m_game->mainMenuVisible()) {
        m_runningState->submitRemoteInput(glm::vec3(0), glm::vec3(0), false);
    } else {
        inputHandler().update(deltaSec);
    }

    if (m_freecamActive) {
        m_soundManager->setListener(m_freecamInput->cameraHead().position(), m_freecamInput->cameraHead().orientation());
    } else {
        m_soundManager->setListener(world().player().cameraHead().position(), world().player().cameraHead().orientation());
    }

    if (!platform::IsWeb) GameState::update(deltaSec);
    m_scene->update(deltaSec);
}

void GamePlay::onEntered() {
    GameState::onEntered();
    m_soundManager->activate();
    loadScenario(m_initialScenario);
    if (m_game->mainMenuEnabled()) {
        createPresentationShip();
    }
    refreshMouseCursorMode();
}

void GamePlay::onLeft() {
    m_soundManager->deactivate();
    m_mouseCursorFree = false;
    m_scene->hudOverlay().setFocused(false);
    refreshMouseCursorMode();
    GameState::onLeft();
}

void GamePlay::updateView() {
    world().player().hud().setView(&m_game->viewer().view());
}
