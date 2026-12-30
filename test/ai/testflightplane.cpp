#include <bandit/bandit.h>

#include <cmath>
#include <memory>

#include <glm/gtx/quaternion.hpp>

#include "ai/basictasks/fighttask.h"
#include "ai/basictasks/flytotask.h"
#include "ai/boardcomputer.h"
#include "ai/character.h"
#include "ai/grouptasks/defendareatask.h"
#include "ai/grouptasks/patrolwaypointstask.h"
#include "ai/squad.h"
#include "ai/squadlogic.h"
#include "physics/physics.h"
#include "property/propertydirectory.h"
#include "resource/worldobjectbuilder.h"
#include "scenarios/largecombatscenario.h"
#include "utils/flightplane.h"
#include "voxel/voxel.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"

using namespace bandit;

namespace {
    constexpr float Step = 1.0f / 30.0f;
    const glm::vec3 Up(0, 1, 0);

    void integrate(glm::quat& orientation, Speed& speed, EnginePower power,
        const EngineState& input, float mass = 1.0f) {
        const auto acceleration = power.accelerationAt(input) / mass;
        speed.setDirectional(speed.directional() +
            orientation * acceleration.directional() * Step);
        speed.setAngular(speed.angular() * (1.0f - Step) +
            orientation * acceleration.angular() * Step);
        orientation = glm::normalize(glm::quat(speed.angular() * Step) * orientation);
    }
}

go_bandit([]() {
    describe("flight plane", []() {
        before_each([]() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment/engines").read();
            PropertyDirectory("data/equipment/shields").read();
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/projectiles").read();
        });

        it("levels pitch and roll without imposing a fixed heading", []() {
            for (const auto angles : {glm::vec3(0.6f, 1.1f, 0.8f),
                    glm::vec3(0, -1.8f, glm::pi<float>()),
                    glm::vec3(glm::half_pi<float>(), 0.7f, 0)}) {
                const glm::quat orientation(angles);
                const auto leveled = FlightPlane::leveledOrientation(orientation);
                AssertThat(glm::dot(leveled * Up, Up), EqualsWithDelta(1.0f, 1e-5f));
                AssertThat(glm::length(leveled), EqualsWithDelta(1.0f, 1e-5f));
                const auto heading = FlightPlane::project(
                    orientation * glm::vec3(0, 0, -1));
                if (glm::length(heading) > 1e-4f)
                    AssertThat(glm::dot(leveled * glm::vec3(0, 0, -1),
                        glm::normalize(heading)), EqualsWithDelta(1.0f, 1e-5f));
            }
        });

        it("gently levels the player and yields to manual and centered mouse steering", []() {
            glm::quat orientation(glm::vec3(0.5f, 1.2f, 0.8f));
            const auto heading = glm::normalize(FlightPlane::project(
                orientation * glm::vec3(0, 0, -1)));
            Speed speed;
            const EnginePower power(glm::vec4(20), glm::vec3(4));
            const EngineState movement(glm::vec3(0, 0, -0.5f), glm::vec3(0));
            const auto mouseInput = FlightPlane::playerInput(
                movement, orientation, speed, power, 1, 1, true);
            AssertThat(mouseInput.angular(), Equals(glm::vec3(0)));
            const EngineState manual(glm::vec3(0), glm::vec3(0.2f, 0.3f, 0));
            AssertThat(FlightPlane::playerInput(manual, orientation, speed, power,
                1, 1, false).angular(), Equals(manual.angular()));
            for (int tick = 0; tick < 450; ++tick) {
                const auto input = FlightPlane::playerInput(
                    movement, orientation, speed, power, 1, 1, false);
                AssertThat(input.directional(), Equals(movement.directional()));
                const auto before = orientation;
                integrate(orientation, speed, power, input);
                AssertThat(std::abs(glm::dot(before, orientation)) > 0.999f, IsTrue());
            }
            AssertThat(glm::dot(orientation * Up, Up), IsGreaterThan(0.999f));
            AssertThat(glm::dot(glm::normalize(FlightPlane::project(
                orientation * glm::vec3(0, 0, -1))), heading), IsGreaterThan(0.999f));
        });

        it("eases player leveling in and out without overshooting across engine strengths", []() {
            for (const float mass : {1.0f, 20.0f}) {
                glm::quat orientation = glm::angleAxis(1.2f, glm::vec3(0, 0, 1));
                Speed speed;
                const EnginePower power(glm::vec4(20), glm::vec3(mass == 1 ? 4.0f : 400.0f));
                float previousRoll = 1.2f;
                float peakSpeed = 0.0f;
                for (int tick = 0; tick < 600; ++tick) {
                    const auto input = FlightPlane::playerInput(
                        EngineState(), orientation, speed, power, mass, 1, false);
                    integrate(orientation, speed, power, input, mass);
                    const float angularSpeed = glm::length(speed.angular());
                    peakSpeed = glm::max(peakSpeed, angularSpeed);
                    if (tick == 0) {
                        AssertThat(angularSpeed, IsLessThan(0.01f));
                    }
                    if (tick == 14) {
                        AssertThat(angularSpeed, IsLessThan(0.12f));
                    }
                    const glm::vec3 right = orientation * glm::vec3(1, 0, 0);
                    const float roll = std::atan2(right.y, right.x);
                    AssertThat(roll >= -0.001f && roll <= previousRoll + 1e-5f, IsTrue());
                    previousRoll = roll;
                }
                AssertThat(peakSpeed, IsGreaterThan(0.25f));
                AssertThat(glm::length(speed.angular()), IsLessThan(0.002f));
                AssertThat(std::abs(previousRoll), IsLessThan(0.002f));
            }
        });

        it("returns cruise flight from either side gradually while retaining horizontal travel", []() {
            const EnginePower power(glm::vec4(20), glm::vec3(4));
            for (const float side : {-1.0f, 1.0f}) {
                glm::vec3 position(0, side * 80, 0);
                glm::quat orientation(1, 0, 0, 0);
                Speed speed(glm::vec3(8, side * 5, 0), glm::vec3(0));
                const EngineState travel(glm::vec3(0, 0, -0.1f), glm::vec3(0));
                for (int tick = 0; tick < 900; ++tick) {
                    const auto input = FlightPlane::cruiseInput(
                        travel, position, orientation, speed, power, 1, 0, 1);
                    integrate(orientation, speed, power, input);
                    const float before = position.y;
                    position += speed.directional() * Step;
                    AssertThat(std::abs(position.y - before) < 1.0f, IsTrue());
                }
                AssertThat(std::abs(position.y), IsLessThan(0.1f));
                AssertThat(position.x, IsGreaterThan(100.0f));
                AssertThat(position.z, IsLessThan(-100.0f));
            }
        });

        it("projects and levels ships before spawning without moving other objects", []() {
            World world(World::Mode::Server);
            auto* ship = new Ship(world);
            ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            ship->transform().setPosition(glm::vec3(10, 80, 20));
            ship->transform().setOrientation(glm::quat(glm::vec3(0.5f, 1, 0.8f)));
            const auto heading = FlightPlane::leveledOrientation(ship->orientation());
            auto* object = new WorldObject();
            object->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            object->transform().setPosition(glm::vec3(10, 80, 20));
            const auto position = object->position();
            world.god().scheduleSpawn(ship);
            world.god().scheduleSpawn(object);
            world.god().spawn();
            AssertThat(ship->spawnState(), Equals(SpawnState::Spawned));
            AssertThat(ship->position(), Equals(glm::vec3(10, 0, 20)));
            AssertThat(std::abs(glm::dot(ship->orientation(), heading)),
                EqualsWithDelta(1.0f, 1e-5f));
            AssertThat(object->position(), Equals(position));
        });

        it("checks collisions at projected spawn positions", []() {
            World world(World::Mode::Server);
            auto* first = new Ship(world);
            auto* second = new Ship(world);
            for (auto* ship : {first, second})
                ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            first->transform().setPosition(glm::vec3(0, 30, 0));
            second->transform().setPosition(glm::vec3(0, -30, 0));
            world.god().scheduleSpawn(first);
            world.god().scheduleSpawn(SpawnRequest(second, false));
            world.god().spawn();
            AssertThat(first->spawnState(), Equals(SpawnState::Spawned));
            AssertThat(second->spawnState(), Equals(SpawnState::Rejected));
            delete second;
        });

        it("returns idle and travelling AI to the plane through the simulation", []() {
            for (const bool travelling : {false, true}) {
                World world(World::Mode::Server);
                auto* ship = WorldObjectBuilder("bolt", world).buildShip();
                world.god().scheduleSpawn(ship);
                world.god().spawn();
                ship->updateTransformAndGeode(glm::vec3(0, 60, 0),
                    glm::quat(glm::vec3(0.3f, 0, 0.5f)));
                if (travelling) {
                    auto task = std::make_shared<FlyToTask>(ship->boardComputer());
                    task->setTargetPoint(glm::vec3(1000, 400, -1000));
                    ship->character()->setTask(task);
                }
                for (int tick = 0; tick < 1200; ++tick) world.update(Step);
                AssertThat(std::abs(ship->position().y), IsLessThan(1.0f));
                AssertThat(glm::dot(ship->orientation() * Up, Up), IsGreaterThan(0.99f));
                if (travelling)
                    AssertThat(glm::length(FlightPlane::project(ship->position())),
                        IsGreaterThan(50.0f));
            }
        });

        it("exempts combat AI and resumes assistance after targets disappear", []() {
            World world(World::Mode::Server);
            auto* ship = WorldObjectBuilder("bolt", world).buildShip();
            auto* target = new WorldObject();
            target->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            target->transform().setPosition(glm::vec3(1000, 60, 0));
            world.god().scheduleSpawn(ship);
            world.god().scheduleSpawn(target);
            world.god().spawn();
            auto task = std::make_shared<FightTask>(ship->boardComputer(),
                std::vector<Handle<WorldObject>>{target->handle<WorldObject>()});
            task->setEngagementRange(100);
            AssertThat(task->inCombat(), IsFalse());
            task->engage();
            AssertThat(task->inCombat(), IsTrue());
            ship->character()->setTask(task);
            ship->setAiUpdatePhase(5);
            ship->updateTransformAndGeode(glm::vec3(0, 60, 0),
                glm::quat(glm::vec3(0.3f, 0, 0.5f)));
            ship->components().setEngineState(EngineState());
            ship->update(Step);
            AssertThat(ship->components().engineState().directional(), Equals(glm::vec3(0)));
            AssertThat(ship->components().engineState().angular(), Equals(glm::vec3(0)));
            world.god().scheduleRemoval(target);
            world.god().remove();
            AssertThat(task->inCombat(), IsFalse());
            for (int tick = 0; tick < 1200; ++tick) world.update(Step);
            AssertThat(std::abs(ship->position().y), IsLessThan(1.0f));
        });

        it("never returns a player-controlled ship's altitude to the plane", []() {
            World world(World::Mode::Server);
            auto* ship = WorldObjectBuilder("bolt", world).buildShip();
            world.god().scheduleSpawn(ship);
            world.god().spawn();
            ship->setPlayerControlled(true);
            ship->updateTransformAndGeode(glm::vec3(0, 60, 0), glm::quat(1, 0, 0, 0));
            for (int tick = 0; tick < 120; ++tick) world.update(Step);
            AssertThat(ship->position().y, Equals(60.0f));
        });

        it("advances patrol waypoints using their projected positions", []() {
            World world(World::Mode::Server);
            auto* ship = WorldObjectBuilder("bolt", world).buildShip();
            ship->transform().setPosition(glm::vec3(0));
            world.god().scheduleSpawn(ship);
            world.god().spawn();
            auto squad = std::make_shared<Squad>();
            ship->squadLogic()->joinSquad(squad);
            PatrolWaypointsTask patrol(*squad, {{0, 500, 0}, {200, -500, 0}});
            patrol.appendWaypoint({400, 100, 0});
            AssertThat(patrol.currentTargetPoint()->y, Equals(0.0f));
            patrol.update(Step);
            AssertThat(*patrol.currentTargetPoint(), Equals(glm::vec3(200, 0, 0)));
            ship->updateTransformAndGeode({200, 0, 0}, ship->orientation());
            patrol.update(Step);
            AssertThat(*patrol.currentTargetPoint(), Equals(glm::vec3(400, 0, 0)));
            DefendAreaTask defend(*squad, {{0, 500, 0}}, 100);
            defend.addPoint({200, -500, 0});
            for (const auto& point : defend.points())
                AssertThat(point.y, Equals(0.0f));
        });

        it("keeps all 800 benchmark ships spaced on the plane", []() {
            World world(World::Mode::Server);
            LargeCombatScenario scenario(world, 400, 0);
            scenario.load();
            AssertThat(world.ships().size(), Equals(std::size_t(800)));
            for (auto* ship : world.ships()) {
                AssertThat(ship->position().y, Equals(0.0f));
                AssertThat(glm::dot(ship->orientation() * Up, Up),
                    EqualsWithDelta(1.0f, 1e-5f));
            }
        });
    });
});
