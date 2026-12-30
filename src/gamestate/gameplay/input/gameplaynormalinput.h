#pragma once

#include <vector>

#include "gameplayflightinput.h"
#include "utils/statemachine/trigger.h"
#include "property/property.h"


class Player;
class WorldObject;
class InputConfigurator;
class GameState;
class HUD;
class Player;

class GamePlayNormalInput : public GamePlayFlightInput {
public:
    GamePlayNormalInput(GamePlay& gamePlay);

    virtual void onResizeEvent(const unsigned int width, const unsigned int height) override;
    virtual void onKeyEvent(int key, int scancode, int action, int mods) override;
    virtual void onMouseButtonEvent(int button, int action, int mods) override;
    virtual void update(float deltaSec) override;


protected:
    InputConfigurator* m_inputConfigurator;
    std::vector<ActionKeyMapping*> m_actions;
    bool m_centerCrosshair;
    glm::vec2 m_lastMousePos;

    bool m_mouseControl;
    int m_cursorMaxDistance;
    int m_lastfocus;

    void toggleControls();

    void processUpdate();
    void processMouseUpdate(float deltaSec);
    void resetHeadOrientation();
    void applyUpdates();

    void processFireActions();
    void processTargetSelectActions();

    void addActionsToVector();
    void onGamepadAxisUsed() override { m_centerCrosshair = true; }

    float m_currentTimePressed;

    Property<float> m_maxClickTime;

    ActionKeyMapping fireAction;
    ActionKeyMapping rocketAction;

    ActionKeyMapping selectNextAction;
    ActionKeyMapping selectPreviousAction;

    bool m_fireUpdate;
    bool m_rocketUpdate;

    void placeCrossHair(double winX, double winY);
};
