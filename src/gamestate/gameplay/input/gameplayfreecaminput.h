#pragma once

#include <memory>

#include "gameplayflightinput.h"
#include "utils/statemachine/trigger.h"
#include "property/property.h"
#include "camera/cameradolly.h"


class WorldObject;
class GameState;
class HUD;
class CameraDolly;

class GamePlayFreecamInput : public GamePlayFlightInput {
public:
    GamePlayFreecamInput(GamePlay& gamePlay);

    void onResizeEvent(const unsigned int width, const unsigned int height) override;
    //void onKeyEvent(int key, int scancode, int action, int mods);
    //void onMouseButtonEvent(int button, int action, int mods);
	virtual void update(float deltaSec) override;

    const glm::vec3& position();
    const glm::quat& orientation();
    void setPosition(const glm::vec3& position);
    void setOrientation(const glm::quat& orientation);

    CameraHead& cameraHead();


protected:
    std::unique_ptr<CameraDolly> m_cameraDolly;

    int m_lastfocus;
    float m_cursorMaxDistance;

    void processUpdate();
    void processMouseUpdate(float deltaSec);
    void resetHeadOrientation();
    void applyUpdates();

    Property<float> m_moveFactor;
    Property<float> m_rotateFactor;
    Property<float> m_mouseMultiplier;
    glm::vec3 m_position;
    glm::quat m_orientation;
};
