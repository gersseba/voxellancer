#include "flightcontroller.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/quaternion.hpp>

#include "ai/boardcomputer.h"
#include "collision/collisionfilter.h"
#include "equipment/enginepower.h"
#include "equipment/enginestate.h"
#include "geometry/sphere.h"
#include "physics/physics.h"
#include "utils/safenormalize.h"
#include "voxel/voxelclusterbounds.h"
#include "world/world.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldtree/worldtreegeode.h"
#include "worldtree/worldtreequery.h"

namespace {
    const glm::vec3 Forward(0, 0, -1), Up(0, 1, 0);
    // How far ahead collisions are looked for, in seconds, and the room left between two hulls.
    constexpr float Horizon = 2.5f, Margin = 20.0f;
    // Debris smaller than this is not worth a detour.
    constexpr float SmallestObstacle = 5.0f;
    constexpr float ThrustResponse = 0.5f, TurnResponse = 0.3f, TurnGain = 3.0f;
}

float flight::topSpeed(WorldObject& ship) {
    const auto& physics = ship.physics();
    if (physics.maxMass() <= 0) return 0;
    return ship.components().enginePower().directional().z /
        (physics.maxMass() * std::max(0.1f, physics.directionalDampening()));
}

float flight::radius(const WorldObject& object) {
    auto& ship = const_cast<WorldObject&>(object);   // the bounds are cached lazily
    return ship.bounds().minimalGridSphere().radius() * ship.transform().scale();
}

glm::vec3 flight::sideOf(const glm::vec3& direction, float angle) {
    const auto right = safeNormalize(glm::cross(direction, Up), glm::vec3(1, 0, 0));
    const auto above = glm::cross(right, direction);
    return right * std::cos(angle) + above * std::sin(angle);
}

glm::vec3 flight::avoid(WorldObject& ship, const glm::vec3& velocity) {
    const float speed = glm::length(velocity);
    const float own = radius(ship);
    CollisionFilter filter(&ship, 0);
    filter.setCollideableWith(WorldObjectType::Ship, true);
    filter.setCollideableWith(WorldObjectType::Other, true);
    const Sphere reach(ship.position(), own + Margin + std::max(speed, 30.0f) * Horizon);
    glm::vec3 push(0);
    for (auto* geode : WorldTreeQuery(&ship.world()->worldTree(), &reach, WorldTreeHint(), &filter).nearGeodes()) {
        auto* other = geode->worldObject();
        if (!other || other == &ship) continue;
        const float size = radius(*other);
        if (size < SmallestObstacle) continue;
        const auto offset = other->position() - ship.position();
        const auto closing = velocity - other->physics().speed().directional();
        const float time = glm::clamp(glm::dot(offset, closing) / std::max(1.0f, glm::dot(closing, closing)), 0.0f, Horizon);
        const auto miss = offset - closing * time;
        const float room = own + size + Margin, distance = glm::length(miss);
        if (distance >= room) continue;
        // On a dead straight course both ships turn to their own right.
        const auto away = distance > 0.1f * room ? -miss / distance : sideOf(safeNormalize(closing, Forward), 0);
        const float yield = glm::clamp(2 * size / (own + size), 0.1f, 1.5f);
        push += away * yield * (1 - distance / room) * (1 - 0.7f * time / Horizon);
    }
    const float strength = glm::length(push);
    if (strength <= 0) return velocity;
    const float top = std::max(speed, 0.5f * topSpeed(ship));
    const auto changed = velocity + push * (2 * top / std::max(1.0f, strength));
    const float length = glm::length(changed);
    return length > top ? changed * (top / length) : changed;
}

void flight::steer(BoardComputer& computer, const Command& command) {
    auto& ship = *computer.worldObject();
    const auto& physics = ship.physics();
    const float mass = physics.maxMass();
    if (mass <= 0) return;
    const auto inverse = glm::inverse(ship.orientation());
    const auto power = ship.components().enginePower();
    const auto velocity = physics.speed().directional();

    const auto thrust = power.directional() / mass;
    const auto wanted = inverse * ((command.velocity - velocity) / ThrustResponse +
        command.velocity * physics.directionalDampening());
    glm::vec3 directional(0);
    for (int axis = 0; axis < 3; ++axis) {
        const float available = axis == 2 && wanted.z > 0 ? thrust.w : thrust[axis];
        if (available > 0) directional[axis] = glm::clamp(wanted[axis] / available, -1.0f, 1.0f);
    }
    // The main engine comes first: sideways thrust must not take away its share when the sum is limited.
    const float side = std::sqrt(directional.x * directional.x + directional.y * directional.y);
    const float left = std::sqrt(std::max(0.0f, 1 - directional.z * directional.z));
    const float minimum = std::max(left, 0.3f);
    if (side > minimum) {
        directional.x *= minimum / side;
        directional.y *= minimum / side;
    }

    const auto turnPower = power.angular() / mass;
    const float damping = physics.angularDampening();
    const auto facing = inverse * safeNormalize(glm::length(command.facing) > 0.001f ? command.facing : command.velocity,
        ship.orientation() * Forward);
    const float angle = std::acos(glm::clamp(glm::dot(Forward, facing), -1.0f, 1.0f));
    const auto axis = safeNormalize(glm::cross(Forward, facing), glm::vec3(0, 1, 0));
    const float fastest = turnPower.y / std::max(0.1f, damping);
    auto spin = axis * std::min(angle * TurnGain * command.precision, fastest) + inverse * command.turn * command.precision;
    // Roll: level, or leaning into the turn. Not while the nose points straight up or down.
    const auto lean = inverse * (Up + ship.orientation() * glm::vec3(facing.x, facing.y, 0) * command.bank);
    if (std::abs(lean.x) + std::abs(lean.y) > 0.25f)
        spin.z = glm::clamp(std::atan2(-lean.x, lean.y) * 1.5f, -0.6f * fastest, 0.6f * fastest);
    const auto turn = (spin - inverse * physics.speed().angular()) / TurnResponse + spin * damping;
    glm::vec3 angular(0);
    for (int i = 0; i < 3; ++i)
        if (turnPower[i] > 0) angular[i] = glm::clamp(turn[i] / turnPower[i], -1.0f, 1.0f);
    computer.setEngineState(EngineState(directional, angular));
}
