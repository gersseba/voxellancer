#pragma once

#include <memory>

#include "campaign/conquest/conquesteconomy.h"
#include "gamestate/gamestate.h"
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "input/inputhandler.h"
#endif


class BaseScenario;
class Game;
class GamePlayRunning;
class GamePlayPaused;
class GamePlayScene;
class GamePlayInput;
class GamePlayNormalInput;
class GamePlayFreecamInput;
class Player;
class SoundManager;

/**
 * State that is active whenever the the game is actually played and not
 * in some menustate etc.
 */
class AiComparisonScenario;
class WeaponRangeScenario;
namespace conquest { class ConquestSession; class ConquestMapView; class ConquestClient; }

class GamePlay: public GameState {
public:
    GamePlay(Game* game);
    ~GamePlay();

    Game* game();

    GamePlayScene& scene();

    GamePlayRunning& running();
    GamePlayPaused& paused();

    bool freecamActive() const;
    void setFreecamActive(bool active);
#ifndef VOXELLANCER_HEADLESS_SERVER
    bool waitingForRemoteWorld() const;
    GamePlayFreecamInput& freecamInput();
    bool mouseCursorFree() const;
    void setMouseCursorFree(bool free);
    void refreshMouseCursorMode();
    void resizeInput(unsigned int width, unsigned int height);
#endif

    virtual const Scene& scene() const override;
    virtual const CameraHead& cameraHead() const override;

    virtual InputHandler& inputHandler() override;

    SoundManager& soundManager();

    void setInitialScenario(int scenario);
    void loadScenario(int i);
#ifndef VOXELLANCER_HEADLESS_SERVER
    void startLocalScenario(int scenario);
    void returnToContracts();
#ifdef __EMSCRIPTEN__
    void startConquest();
#else
    // A local game, or the replica of one running on a server.
    void startConquest(std::unique_ptr<conquest::ConquestClient> client = nullptr);
#endif
    void launchConquestCombat();
    // The conquest session while that campaign is being played, otherwise null.
    conquest::ConquestSession* conquest() const;
    bool conquestMapVisible() const;
#ifndef __EMSCRIPTEN__
    // The multiplayer client while it waits in the lobby or watches as a guest; null otherwise.
    conquest::ConquestClient* conquestClient() const { return m_conquestActive ? m_conquestClient.get() : nullptr; }
#endif
    void createContractPresentation();
#endif
    AiComparisonScenario* aiComparison() const;
    WeaponRangeScenario* weaponRange() const;

    virtual void update(float deltaSec) override;

    virtual void onEntered() override;
    virtual void onLeft() override;

    void updateView();


protected:
    Game* m_game;

    std::unique_ptr<GamePlayScene> m_scene;
    std::unique_ptr<BaseScenario> m_scenario;
    std::shared_ptr<SoundManager> m_soundManager;

    GamePlayRunning* m_runningState;
    GamePlayPaused* m_pausedState;
#ifndef VOXELLANCER_HEADLESS_SERVER
    std::unique_ptr<GamePlayInput> m_waitingInput;
#endif
    std::unique_ptr<GamePlayNormalInput> m_normalInput;
    std::unique_ptr<GamePlayFreecamInput> m_freecamInput;

    bool m_freecamActive;
#ifndef VOXELLANCER_HEADLESS_SERVER
    bool m_mouseCursorFree;
#endif
    int m_initialScenario;
#ifndef VOXELLANCER_HEADLESS_SERVER
    std::unique_ptr<conquest::ConquestSession> m_conquest;
#ifndef __EMSCRIPTEN__
    std::unique_ptr<conquest::ConquestClient> m_conquestClient;
#endif
    // The voxel scene of the conquest map; exists only while the map is shown.
    std::unique_ptr<conquest::ConquestMapView> m_conquestView;
    void createConquestPresentation();
    // Fleet sizes the next conquest combat is built from.
    struct { unsigned hostiles = 1; std::vector<conquest::OwnedShip> fleet, hostileShips; } m_conquestPlan;
    bool m_conquestActive = false;
    void updateConquest(float deltaSec);
    void enterConquestCombatView();
#ifndef __EMSCRIPTEN__
    void joinConquestCombat(std::uint16_t port);
    void leaveConquestCombat();
    bool m_combatJoined = false;
    unsigned m_combatJoinAttempts = 0;
#endif
    void endConquest();
#endif
};
