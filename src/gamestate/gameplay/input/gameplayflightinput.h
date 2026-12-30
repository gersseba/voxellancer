#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "gamestate/gameplay/gameplayinput.h"
#include "input/actionkeymapping.h"
#include "input/inputmapping.h"
#include "property/property.h"

/**
 * Reads the move and rotate actions from keyboard and gamepad. Shared by flying a ship and
 * flying the free camera, which differ in what they do with the result.
 */
class GamePlayFlightInput : public GamePlayInput {
public:
    explicit GamePlayFlightInput(GamePlay& gamePlay);

protected:
    Property<float> m_deadzoneMouse;
    Property<float> m_deadzoneGamepad;

    SecondaryInputValues m_secondaryInputValues;

    ActionKeyMapping moveLeftAction;
    ActionKeyMapping moveRightAction;
    ActionKeyMapping moveForwardAction;
    ActionKeyMapping moveBackwardAction;

    ActionKeyMapping rotateLeftAction;
    ActionKeyMapping rotateRightAction;
    ActionKeyMapping rotateUpAction;
    ActionKeyMapping rotateDownAction;
    ActionKeyMapping rotateClockwiseAction;
    ActionKeyMapping rotateCClockwiseAction;

    glm::vec3 m_moveUpdate;
    glm::vec3 m_rotateUpdate;

    std::vector<ActionKeyMapping*> flightActions();

    void retrieveInputValues();
    float getInputValue(ActionKeyMapping* action);
    float getInputValue(InputMapping mapping);

    void processMoveActions();
    void processRotateActions();

    // Called whenever a gamepad axis contributes to an action.
    virtual void onGamepadAxisUsed() {}
};
