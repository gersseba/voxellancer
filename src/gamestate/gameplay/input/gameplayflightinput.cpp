#include "gameplayflightinput.h"

#include <GLFW/glfw3.h>


GamePlayFlightInput::GamePlayFlightInput(GamePlay& gamePlay) :
    GamePlayInput(gamePlay),

    m_deadzoneMouse("input.deadzoneMouse"),
    m_deadzoneGamepad("input.deadzoneGamepad"),

    m_secondaryInputValues(),

    moveLeftAction("input.mappingMoveLeftPrimary", "input.mappingMoveLeftSecondary", "Move Left"),
    moveRightAction("input.mappingMoveRightPrimary", "input.mappingMoveRightSecondary", "Move Right"),
    moveForwardAction("input.mappingMoveForwardPrimary", "input.mappingMoveForwardSecondary", "Move Forward"),
    moveBackwardAction("input.mappingMoveBackwardPrimary", "input.mappingMoveBackwardSecondary", "Move Backward"),

    rotateLeftAction("input.mappingRotateLeftPrimary", "input.mappingRotateLeftSecondary", "Rotate Left"),
    rotateRightAction("input.mappingRotateRightPrimary", "input.mappingRotateRightSecondary", "Rotate Right"),
    rotateUpAction("input.mappingRotateUpPrimary", "input.mappingRotateUpSecondary", "Rotate Up"),
    rotateDownAction("input.mappingRotateDownPrimary", "input.mappingRotateDownSecondary", "Rotate Down"),
    rotateClockwiseAction("input.mappingRotateClockwisePrimary", "input.mappingRotateClockwiseSecondary", "Rotate Clockwise"),
    rotateCClockwiseAction("input.mappingRotateCClockwisePrimary", "input.mappingRotateCClockwiseSecondary", "Rotate CounterClockwise"),

    m_moveUpdate(0),
    m_rotateUpdate(0)
{
}

std::vector<ActionKeyMapping*> GamePlayFlightInput::flightActions() {
    return {
        &moveLeftAction, &moveRightAction, &moveForwardAction, &moveBackwardAction,
        &rotateLeftAction, &rotateRightAction, &rotateUpAction, &rotateDownAction,
        &rotateClockwiseAction, &rotateCClockwiseAction
    };
}

void GamePlayFlightInput::retrieveInputValues() {
    m_secondaryInputValues.buttonCnt = 0;
    m_secondaryInputValues.axisCnt = 0;
    m_secondaryInputValues.buttonValues = glfwGetJoystickButtons(GLFW_JOYSTICK_1, &m_secondaryInputValues.buttonCnt);
    m_secondaryInputValues.axisValues = glfwGetJoystickAxes(GLFW_JOYSTICK_1, &m_secondaryInputValues.axisCnt);
}

float GamePlayFlightInput::getInputValue(ActionKeyMapping* action) {
    float inputValue = glm::max(getInputValue(action->mapping(InputClass::Primary)), getInputValue(action->mapping(InputClass::Secondary)));
    if (action->toggleAction()) {
        if (inputValue) {
            if (action->toggleStatus()) {
                inputValue = 0;
            }
            action->setToggleStatus(true);
        } else {
            action->setToggleStatus(false);
        }
    }
    return inputValue;
}

float GamePlayFlightInput::getInputValue(InputMapping mapping) {
    switch (mapping.type()) {
        case InputType::None:
            return 0;
        case InputType::Keyboard:
            if (glfwGetKey(glfwGetCurrentContext(), mapping.index()) == GLFW_PRESS) {
                return 1;
            } else {
                return 0;
            }
        case InputType::GamePadKey:
            if (m_secondaryInputValues.buttonCnt > mapping.index() && m_secondaryInputValues.buttonValues[mapping.index()] == GLFW_PRESS) {
                return 1;
            } else {
                return 0;
            }
        case InputType::GamePadAxis:
            if (m_secondaryInputValues.axisCnt > mapping.index() && glm::abs(m_secondaryInputValues.axisValues[mapping.index()]) > m_deadzoneGamepad) {
                float relativeValue = m_secondaryInputValues.axisValues[mapping.index()] / mapping.maxValue();
                if (relativeValue > 0) {
                    onGamepadAxisUsed();
                    return glm::min(relativeValue, 1.0f);
                } else {
                    return 0;
                }
            } else {
                return 0;
            }
        default: return 0;
    }
}

void GamePlayFlightInput::processMoveActions() {
    glm::vec3 direction(
        getInputValue(&moveRightAction) - getInputValue(&moveLeftAction),
        0,
        getInputValue(&moveBackwardAction) - getInputValue(&moveForwardAction)
    );

    m_moveUpdate = direction;
}

void GamePlayFlightInput::processRotateActions() {
    glm::vec3 rot = glm::vec3(0);

    rot.x = getInputValue(&rotateUpAction)
        - getInputValue(&rotateDownAction);
    rot.y = getInputValue(&rotateLeftAction)
        - getInputValue(&rotateRightAction);
    rot.z = -getInputValue(&rotateClockwiseAction)
        + getInputValue(&rotateCClockwiseAction);

    if (glm::length(rot) < m_deadzoneGamepad) {
        rot = glm::vec3(0);
    }

    m_rotateUpdate += rot;
}
