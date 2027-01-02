#pragma once

#include <memory>
#include <optional>

#include "campaign/conquest/conquesteconomy.h"
#include "campaign/conquest/ui/conquestmapeffects.h"
#include "combat/combatenvironment.h"
#include "combat/shiploadout.h"
#include "gamestate/gamestate.h"
#include "input/inputhandler.h"


class BaseScenario;
class Game;
class World;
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
class AiDuelScenario;
class WeaponRangeScenario;
namespace conquest { class ConquestSession; class ConquestMapView; class ConquestClient; }

class GamePlay: public GameState {
public:
    GamePlay(Game* game);
    ~GamePlay();

    Game* game();
    // The one place the gameplay states reach the active world; the world is replaced when a scenario reloads.
    World& world() const;

    GamePlayScene& scene();

    GamePlayRunning& running();
    GamePlayPaused& paused();

    bool freecamActive() const;
    void setFreecamActive(bool active);
    bool waitingForRemoteWorld() const;
    GamePlayFreecamInput& freecamInput();
    bool mouseCursorFree() const;
    void setMouseCursorFree(bool free);
    void refreshMouseCursorMode();
    void resizeInput(unsigned int width, unsigned int height);

    virtual const Scene& scene() const override;
    virtual const CameraHead& cameraHead() const override;

    virtual InputHandler& inputHandler() override;

    SoundManager& soundManager();

    void setInitialScenario(int scenario);
    void loadScenario(int i);
    void startLocalScenario(int scenario);
    // A local game, or the replica of one running on a server.
    void startConquest(std::unique_ptr<conquest::ConquestClient> client = nullptr);
    void launchConquestCombat();
    // The conquest session while that campaign is being played, otherwise null.
    conquest::ConquestSession* conquest() const;
    // Whether a Conquest fight is running that the player can end from the menu, and ending it.
    bool conquestCombatRunning() const;
    // The player has lost their ship in a fight that goes on.
    bool shipLost() const;
    void endConquestCombat();
    bool conquestMapVisible() const;
    const conquest::ConquestMapView* conquestView() const { return m_conquestView.get(); }
    // The tunable effects of the campaign map (the developer menu edits them, the map view reads them).
    conquest::MapEffectSettings& mapEffects() { return m_mapEffects; }
    // The multiplayer client while it waits in the lobby or watches as a guest; null otherwise.
    conquest::ConquestClient* conquestClient() const { return m_conquestActive ? m_conquestClient.get() : nullptr; }
    void createPresentationShip();
    AiDuelScenario* aiDuel() const;
    // Which of the sixteen AI duels the AI lab loads; loadAiDuel switches to another one.
    void loadAiDuel(std::size_t index);
    WeaponRangeScenario* weaponRange() const;
    // Where the menu's skirmish takes place.
    void setSkirmishEnvironment(CombatEnvironment environment) { m_skirmishEnvironment = std::move(environment); }
    // The surroundings of the fight that is on, as bytes (conquest::decodeEnvironment); empty outside of one.
    std::vector<std::uint8_t> combatEnvironment() const;
    // The fit the practice fighter flies with, chosen in the virtual base.
    void setRangeLoadout(ShipLoadout loadout) { m_rangeLoadout = std::move(loadout); }

    virtual void update(float deltaSec) override;

    virtual void onEntered() override;
    virtual void onLeft() override;

    void updateView();


protected:
    Game* m_game;

    // Before the scene, whose menu edits them.
    conquest::MapEffectSettings m_mapEffects;
    std::unique_ptr<GamePlayScene> m_scene;
    std::unique_ptr<BaseScenario> m_scenario;
    std::shared_ptr<SoundManager> m_soundManager;

    GamePlayRunning* m_runningState;
    GamePlayPaused* m_pausedState;
    std::unique_ptr<GamePlayInput> m_waitingInput;
    std::unique_ptr<GamePlayNormalInput> m_normalInput;
    std::unique_ptr<GamePlayFreecamInput> m_freecamInput;

    bool m_freecamActive;
    bool m_mouseCursorFree;
    int m_initialScenario;
    std::size_t m_aiDuel = 0;
    std::optional<ShipLoadout> m_rangeLoadout;
    std::unique_ptr<conquest::ConquestSession> m_conquest;
    std::unique_ptr<conquest::ConquestClient> m_conquestClient;
    // The voxel scene of the conquest map; exists only while the map is shown.
    std::unique_ptr<conquest::ConquestMapView> m_conquestView;
    void createConquestPresentation();
    // Fleet sizes the next conquest combat is built from.
    struct { unsigned hostiles = 1; std::vector<conquest::OwnedShip> fleet, hostileShips; CombatEnvironment environment; } m_conquestPlan;
    CombatEnvironment m_skirmishEnvironment;
    bool m_conquestActive = false;
    void updateConquest(float deltaSec);
    void enterConquestCombatView();
    void joinConquestCombat(std::uint16_t port);
    void leaveConquestCombat();
    bool m_combatJoined = false;
    unsigned m_combatJoinAttempts = 0;
    void endConquest();
};
