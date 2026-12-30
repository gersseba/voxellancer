#include "gameplayfreecaminput.h"

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>

#include "etc/contextprovider.h"

#include "camera/camerahead.h"

#include "input/inputmapping.h"
#include "input/windowfocus.h"

#include "utils/safenormalize.h"


GamePlayFreecamInput::GamePlayFreecamInput(GamePlay& gamePlay) :
    GamePlayFlightInput(gamePlay),

    m_cameraDolly(new CameraDolly()),


    m_moveFactor("input.flycamMoveFactor", 1.0f),
    m_rotateFactor("input.flycamRotateFactor", 0.5f),
    m_mouseMultiplier("input.flycamMouseMultiplier", 1.0f)
{
    m_lastfocus = gameWindowFocused();
    m_cursorMaxDistance = glm::min(ContextProvider::instance()->resolution().width(), ContextProvider::instance()->resolution().height()) / 2.0f;

    retrieveInputValues();

    m_cameraDolly->setInertia(0, 0);
}


void GamePlayFreecamInput::onResizeEvent(const unsigned int width, const unsigned int height) {
    m_lastfocus = false; // through window resize the cursor position is scrambled
    m_cursorMaxDistance = glm::min(ContextProvider::instance()->resolution().width(), ContextProvider::instance()->resolution().height()) / 2.0f;
}

void GamePlayFreecamInput::update(float deltaSec) {
    if (gameWindowFocused()) {
        if (m_lastfocus) {
            if (glfwJoystickPresent(GLFW_JOYSTICK_1)) {
                retrieveInputValues();
            }

            processUpdate();
            if (!mouseInputCaptured()) {
                processMouseUpdate(deltaSec);
            }
            applyUpdates();
            resetHeadOrientation();
        }
    }
    m_lastfocus = gameWindowFocused();


    m_cameraDolly->follow(m_position, m_orientation, deltaSec);
}


void GamePlayFreecamInput::applyUpdates() {
    // some actions can be triggered in different ways or multiple times
    // especially those done by the mouse
    // collect them and apply them here

    if (glm::length(m_moveUpdate) > 1.0f) {
        m_moveUpdate = safeNormalize(m_moveUpdate, glm::vec3(0.0f));
    }

    m_position += m_orientation * (m_moveUpdate * m_moveFactor.get());

    m_moveUpdate = glm::vec3(0);

    m_orientation = m_orientation * glm::quat(m_rotateUpdate * m_rotateFactor.get());
    m_rotateUpdate = glm::vec3(0);
}


void GamePlayFreecamInput::processUpdate() {
    processMoveActions();
    processRotateActions();
}

void GamePlayFreecamInput::processMouseUpdate(float deltaSec) {
    // mouse handling
    double x, y;
    glfwGetCursorPos(glfwGetCurrentContext(), &x, &y);

    glm::vec3 rot;
    x = ContextProvider::instance()->resolution().width() / 2 - x;
    y = ContextProvider::instance()->resolution().height() / 2 - y;
    rot = glm::vec3(y, x, 0);
    rot /= m_cursorMaxDistance;

    if (glm::length(rot) < m_deadzoneMouse) {
        rot = glm::vec3(0);
    }
    m_rotateUpdate += rot * m_mouseMultiplier.get();

    x = ContextProvider::instance()->resolution().width() / 2;
    y = ContextProvider::instance()->resolution().height() / 2;
    glfwSetCursorPos(glfwGetCurrentContext(), x, y);
}

void GamePlayFreecamInput::resetHeadOrientation() {
    m_cameraDolly->cameraHead().setRelativeOrientation(glm::quat());
}

const glm::vec3& GamePlayFreecamInput::position() {
    return m_position;
}

const glm::quat& GamePlayFreecamInput::orientation() {
    return m_orientation;
}

void GamePlayFreecamInput::setPosition(const glm::vec3& position) {
    m_position = position;
    m_cameraDolly->setPosition(position);
}

void GamePlayFreecamInput::setOrientation(const glm::quat& orientation) {
    m_orientation = orientation;
    m_cameraDolly->setOrientation(orientation);

    double x = ContextProvider::instance()->resolution().width() / 2;
    double y = ContextProvider::instance()->resolution().height() / 2;
    glfwSetCursorPos(glfwGetCurrentContext(), x, y);
}

CameraHead& GamePlayFreecamInput::cameraHead() {
    return m_cameraDolly->cameraHead();
}
