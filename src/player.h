#pragma once

#include <memory>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "equipment/enginestate.h"

#include "utils/handle/handle.h"


class Aimer;
class World;
class Camera;
class CameraHead;
class CameraDolly;
class HUD;
class Mission;
class MissionSystem;

class Player {
public:
    explicit Player(World& world);
    ~Player();

    Ship* ship();
    void setShip(Ship *ship);

    void update(float deltaSec);

    CameraHead& cameraHead();

    HUD& hud();

    // Fires at the crosshair, or leads the given target unless the crosshair is on a voxel.
    void fire(WorldObject* leadTarget = nullptr);
    glm::vec3 aimPoint();

    void move(const glm::vec3& vec);
    void rotate(const glm::vec3& euler, bool suspendAutoLevel = false);

    void setTarget(WorldObject* target);


protected:
    Handle<Ship> m_ship;
    std::unique_ptr<CameraDolly> m_cameraDolly;
    std::unique_ptr<HUD> m_hud;
    World& m_world;
    std::unique_ptr<Aimer> m_aimer;
    EngineState m_engineState;
};

