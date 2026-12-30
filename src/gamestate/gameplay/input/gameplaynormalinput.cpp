#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "gameplaynormalinput.h"

#ifdef WIN32
#include <windows.h>
#endif
#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>

#include "etc/contextprovider.h"

#include "gamestate/gamestate.h"
#include "gamestate/gameplay/gameplay.h"
#include "gamestate/gameplay/gameplayscene.h"
#include "gamestate/gameplay/running/gameplayrunning.h"

#include "camera/camerahead.h"
#include "camera/cameradolly.h"

#include "input/inputmapping.h"
#include "input/inputconfigurator.h"
#include "input/windowfocus.h"

#include "ui/hud/hud.h"
#include "ui/targetselector.h"

#include "utils/safenormalize.h"


#include "world/world.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/ship.h"

#include "player.h"



/*
 *  360 gamepad assignment: (direction given for positive values)
 *  - A0: left stick right                        move right
 *  - A1: left stick up                           move forward
 *  - A2: left trigger (right trigger is [-1, 0]  -1 = gun trigger, +1 = rocket trigger
 *  - A3: right stick down(!)                     rotate down
 *  - A4: right stick right                       rotate up
 */

/*
 *  Button assignment
 *  B0: A
 *  B1: B
 *  B2: X
 *  B3: Y
 *  B4: left bumper               --previous target
 *  B5: right bumper              next target
 *  B6: back
 *  B7: start
 *  B8: left stick
 *  B9: right stick
 */

GamePlayNormalInput::GamePlayNormalInput(GamePlay& gamePlay) :
    GamePlayFlightInput(gamePlay),

    m_maxClickTime("input.maxClickTime"),

    fireAction("input.mappingFirePrimary", "input.mappingFireSecondary", "Fire"),
    rocketAction("input.mappingRocketPrimary", "input.mappingRocketSecondary", "Launch Rockets"),

    selectNextAction("input.mappingSelectNextPrimary", "input.mappingSelectNextSecondary", "Select Next Target", true),
    selectPreviousAction("input.mappingSelectPreviousPrimary", "input.mappingSelectPreviousSecondary", "Select Previous Target", true),

    m_actions(),

    m_inputConfigurator(new InputConfigurator(&m_actions, &m_secondaryInputValues, &m_deadzoneGamepad, &World::instance()->player().hud())),
    m_fireUpdate(false),
    m_rocketUpdate(false),
    m_centerCrosshair(false),
    m_lastMousePos()
{
    addActionsToVector();

    m_cursorMaxDistance = glm::min(ContextProvider::instance()->resolution().width(), ContextProvider::instance()->resolution().height()) / 2;

    m_mouseControl = false;
    m_lastfocus = gameWindowFocused();

    retrieveInputValues();
    m_currentTimePressed = 0;
}

void GamePlayNormalInput::onResizeEvent(const unsigned int width, const unsigned int height) {
    m_lastfocus = false; // through window resize everything becomes scrambled
    m_cursorMaxDistance = glm::min(ContextProvider::instance()->resolution().width(), ContextProvider::instance()->resolution().height()) / 2;
}

void GamePlayNormalInput::onKeyEvent(int key, int scancode, int action, int mods) {
    GamePlayInput::onKeyEvent(key, scancode, action, mods);

    if (action == GLFW_PRESS) {
        m_inputConfigurator->setLastInput(InputClass::Primary, InputMapping(InputType::Keyboard, key, 1, 0.0f));
    } else {
        m_inputConfigurator->setLastInput(InputClass::Primary, InputMapping());
    }

    if(action == GLFW_PRESS) {
        switch(key) {
            case GLFW_KEY_F10:
                if (glfwJoystickPresent(GLFW_JOYSTICK_1)) {
                    m_inputConfigurator->startConfiguration(InputClass::Secondary);
                }
            break;

            case GLFW_KEY_F11:
                m_inputConfigurator->startConfiguration(InputClass::Primary);
                m_inputConfigurator->setLastInput(InputClass::Primary, InputMapping());
            break;

            case GLFW_KEY_SPACE:
                m_mouseControl = !m_mouseControl;
            break;
        }
    }
}


void GamePlayNormalInput::onMouseButtonEvent(int button, int action, int mods) {
    if (handleHudOverlayMouseButtonEvent(button, action, mods)) {
        m_currentTimePressed = 0;
        return;
    }

    if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_RELEASE) {
        if (m_currentTimePressed > 0 && m_currentTimePressed < m_maxClickTime) {
            World::instance()->player().hud().selectAtCrosshair();
        } else {
        }
        m_currentTimePressed = 0;
    }
}

void GamePlayNormalInput::update(float deltaSec) {
    if (m_gamePlay.scene().developerConsoleVisible()) {
        m_fireUpdate = false;
        m_rocketUpdate = false;
        World::instance()->player().move(glm::vec3(0));
        World::instance()->player().rotate(glm::vec3(0));
        return;
    }
    if (gameWindowFocused()) {
        if (m_lastfocus) {
            if (glfwJoystickPresent(GLFW_JOYSTICK_1)) {
                retrieveInputValues();
            }
            if (m_inputConfigurator->isConfiguring()) {
                m_inputConfigurator->update();
            } else {
                processUpdate();
                if (mouseInputCaptured()) {
                    m_currentTimePressed = 0;
                } else {
                    processMouseUpdate(deltaSec);
                }
                applyUpdates();
                resetHeadOrientation();
            }
        }
    }
    m_lastfocus = gameWindowFocused();
}


void GamePlayNormalInput::applyUpdates() {
    // some actions can be triggered in different ways or multiple times
    // especially those done by the mouse
    // collect them and apply them here

    const bool firePrimary = m_fireUpdate;
    const bool remotePreviewActive =
        m_gamePlay.running().remotePreviewActive();

    if (firePrimary && !remotePreviewActive) {
        World::instance()->player().fire(); // fire checks for existence of ship
    }
    m_fireUpdate = false;

    if (m_rocketUpdate && !remotePreviewActive &&
        World::instance()->player().ship()) {
        World::instance()->player().ship()->components().fireAtObject(World::instance()->player().ship()->targetObject());
        World::instance()->player().ship()->components().launchRocket(World::instance()->player().ship()->targetObject());
    }
    const bool fireRockets = m_rocketUpdate;
    m_rocketUpdate = false;

    if (glm::length(m_moveUpdate) > 1.0f) {
        m_moveUpdate = safeNormalize(m_moveUpdate, glm::vec3(0.0f));
    }
    if (glm::length(m_rotateUpdate) > 1.0f) {
        m_rotateUpdate = safeNormalize(m_rotateUpdate, glm::vec3(0.0f));
    }
    const bool suspendAutoLevel = m_mouseControl ||
        (glfwGetMouseButton(glfwGetCurrentContext(), GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS &&
            m_currentTimePressed > m_maxClickTime);
#ifndef VOXELLANCER_HEADLESS_SERVER
    m_gamePlay.running().submitRemoteInput(
        m_moveUpdate,
        m_rotateUpdate,
        firePrimary,
        suspendAutoLevel,
        fireRockets
    );
#endif

    World::instance()->player().move(
        remotePreviewActive ? glm::vec3(0.0f) : m_moveUpdate);
    m_moveUpdate = glm::vec3(0);

    World::instance()->player().rotate(
        remotePreviewActive ? glm::vec3(0.0f) : m_rotateUpdate,
        remotePreviewActive || suspendAutoLevel);
    m_rotateUpdate = glm::vec3(0);
}

void GamePlayNormalInput::processUpdate() {
    processFireActions();
    processMoveActions();
    processRotateActions();
    processTargetSelectActions();
}

void GamePlayNormalInput::processMouseUpdate(float deltaSec) {
    // mouse handling
    double x, y;
    glfwGetCursorPos(glfwGetCurrentContext(), &x, &y);

    bool pressed = glfwGetMouseButton(glfwGetCurrentContext(), GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;

    World::instance()->player().hud().setFiring(pressed);

    glm::vec2 mousePos(x, y);
    if (glm::length(m_lastMousePos - mousePos) > 0.01f) {
        m_centerCrosshair = false;
        m_lastMousePos = mousePos;
    }

    if (m_centerCrosshair) {
        World::instance()->player().hud().centerCrosshair();
    } else {
        placeCrossHair(x, y);
    }

    if (pressed) {
        m_fireUpdate = true;
    }

    if (glfwGetMouseButton(glfwGetCurrentContext(), GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS){
        m_currentTimePressed += deltaSec;
    }

    if (m_mouseControl || glfwGetMouseButton(glfwGetCurrentContext(), GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS &&  m_maxClickTime < m_currentTimePressed) {
        glm::vec3 rot;
        x = ContextProvider::instance()->resolution().width() / 2 - (int)floor(x);
        y = ContextProvider::instance()->resolution().height() / 2 - (int)floor(y);
        x = glm::min((double)m_cursorMaxDistance, x);
        y = glm::min((double)m_cursorMaxDistance, y);
        rot = glm::vec3(y, x, 0);
        rot /= m_cursorMaxDistance;

        if (glm::length(rot) < m_deadzoneMouse) {
            rot = glm::vec3(0);
        }
        m_rotateUpdate += rot;

    }
}

void GamePlayNormalInput::resetHeadOrientation() {
    World::instance()->player().cameraHead().setRelativeOrientation(glm::quat());
}

void GamePlayNormalInput::addActionsToVector() {
    m_actions.push_back(&fireAction);
    m_actions.push_back(&rocketAction);
    for (auto* action : flightActions()) m_actions.push_back(action);
    m_actions.push_back(&selectNextAction);
    m_actions.push_back(&selectPreviousAction);
}

void GamePlayNormalInput::processFireActions() {
    World::instance()->player().hud().setFiring(getInputValue(&fireAction) > 0.001);

    if (getInputValue(&fireAction)) {
        m_fireUpdate = true;
    }
    if (getInputValue(&rocketAction)) {
        m_rocketUpdate = true;
    }
}

void GamePlayNormalInput::processTargetSelectActions() {
    if (getInputValue(&selectNextAction)) {
        World::instance()->player().selectTarget(true);
    }
    if (getInputValue(&selectPreviousAction)) {
        World::instance()->player().selectTarget(false);
    }
}

void GamePlayNormalInput::placeCrossHair(double winX, double winY) {
    int width, height;
    glfwGetWindowSize(glfwGetCurrentContext(), &width, &height);
    World::instance()->player().hud().setCrossHairOffset(glm::vec2((winX - (width/2))/(width/2), -(winY - (height/2))/(height/2)));
}
