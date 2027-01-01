#pragma once

#include <glm/glm.hpp>

class BoardComputer;
class WorldObject;

// Flies a ship towards a wanted velocity and heading with the thrust and turn rate its engines have. Every doctrine
// steers through it, so all of them avoid friends, large ships and cover.
namespace flight {

struct Command {
    glm::vec3 velocity{0};   // wanted velocity in world space
    glm::vec3 facing{0};     // wanted direction of the nose; zero faces along the velocity
    glm::vec3 turn{0};       // how fast `facing` itself turns (rad/s, world space), so that the nose does not lag behind
    float bank = 0;          // how far the ship leans into its turns
    float precision = 1;     // share of the ideal correction
};

// Top speed straight ahead with the engines the ship has left.
float topSpeed(WorldObject& ship);
float radius(const WorldObject& object);
// Any unit vector perpendicular to `direction`, turned by `angle` around it; 0 lies in the horizontal plane.
glm::vec3 sideOf(const glm::vec3& direction, float angle);
// The velocity that passes everything the ship would otherwise run into within the next seconds. Small objects give
// way to large ones.
glm::vec3 avoid(WorldObject& ship, const glm::vec3& velocity);
void steer(BoardComputer& computer, const Command& command);

}
