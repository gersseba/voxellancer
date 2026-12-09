#include <bandit/bandit.h>

#include <memory>
#include <optional>
#include <vector>

#include "combat/combat.h"
#include "property/property.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "world/god.h"
#include "equipment/enginepower.h"
#include "physics/physics.h"
#include "world/world.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/ship.h"

using namespace bandit;
using voxellancer::protocol::EntityId;

namespace {
    struct WorldResetGuard {
        ~WorldResetGuard() { World::reset(false); }
    };

    void loadData() {
        PropertyManager::instance()->load("data/config.ini");
        PropertyManager::instance()->load("data/voxels.ini", "voxels");
        PropertyDirectory("data/worldobjects").read();
        PropertyDirectory("data/equipment/engines").read();
        PropertyDirectory("data/equipment/shields").read();
        PropertyDirectory("data/equipment/weapons").read();
        PropertyDirectory("data/equipment/projectiles").read();
    }

    Ship* buildShip(World& world, float x, float z) {
        Ship* ship = WorldObjectBuilder("contractship", world).buildShip();
        ship->transform().setPosition(glm::vec3(x, 0.0f, z));
        return ship;
    }

    EntityId spawnPlayer(World& world) {
        Ship* ship = buildShip(world, 0, 0);
        world.god().scheduleSpawn(ship);
        world.god().spawn();
        return *world.entityId(ship);
    }

    void destroy(World& world, EntityId id) {
        world.god().scheduleRemoval(world.worldObject(id));
        world.god().remove();
    }

    struct Scene {
        EntityId player;
        std::unique_ptr<CombatRunner> runner;
    };

    Scene startScene(World& world, std::size_t hostiles, std::size_t allies,
            bool failIfAllyLost = false, std::optional<std::uint64_t> limit = std::nullopt) {
        const auto player = spawnPlayer(world);
        CombatSpec spec;
        spec.engagementRange = 100.0f;
        spec.failIfAllyLost = failIfAllyLost;
        spec.timeLimitTicks = limit;
        for (std::size_t i = 0; i < hostiles; ++i) {
            CombatShip hostile;
            hostile.ship.reset(buildShip(world, 100.0f * (i + 1), -900.0f));
            spec.hostiles.push_back(std::move(hostile));
        }
        for (std::size_t i = 0; i < allies; ++i) {
            CombatShip ally;
            ally.ship.reset(buildShip(world, -100.0f * (i + 1), -100.0f));
            spec.allies.push_back(std::move(ally));
        }
        Scene scene{player,
            std::make_unique<CombatRunner>(world, std::vector<EntityId>{player}, std::move(spec))};
        scene.runner->start();
        return scene;
    }

    std::vector<EntityId> shipsWhere(World& world, const CombatRunner& runner,
            EntityId player, bool hostile) {
        std::vector<EntityId> ids;
        for (auto* ship : world.ships()) {
            const auto id = *world.entityId(ship);
            if (id != player && runner.isHostile(id) == hostile) ids.push_back(id);
        }
        return ids;
    }
}

go_bandit([]() {
    describe("CombatRunner", []() {
        before_each([]() { loadData(); World::reset(false); });

        it("reports success, kills and hostile salvage once every hostile is destroyed", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            auto scene = startScene(world, 2, 0);
            const auto hostiles = shipsWhere(world, *scene.runner, scene.player, true);
            AssertThat(hostiles.size(), Equals(std::size_t(2)));
            scene.runner->update();
            AssertThat(scene.runner->result().outcome == CombatOutcome::Running, IsTrue());
            AssertThat(scene.runner->result().hostilesRemaining(), Equals(std::size_t(2)));
            destroy(world, hostiles[0]);
            scene.runner->update();
            AssertThat(scene.runner->result().hostilesDefeated, Equals(std::size_t(1)));
            destroy(world, hostiles[1]);
            scene.runner->update();
            const auto& result = scene.runner->result();
            AssertThat(result.outcome == CombatOutcome::Success, IsTrue());
            AssertThat(result.hostilesDefeated, Equals(std::size_t(2)));
            AssertThat(result.salvage.size(), Equals(std::size_t(2)));
            AssertThat(result.players.size(), Equals(std::size_t(1)));
            AssertThat(result.players.front().alive, IsTrue());
            AssertThat(result.players.front().voxels, Equals(result.players.front().originalVoxels));
        });

        it("fails when every player is destroyed", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            auto scene = startScene(world, 1, 0);
            destroy(world, scene.player);
            scene.runner->update();
            AssertThat(scene.runner->result().outcome == CombatOutcome::Failure, IsTrue());
            AssertThat(scene.runner->result().players.front().alive, IsFalse());
        });

        it("succeeds immediately when the spec has no hostiles", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            auto scene = startScene(world, 0, 0);
            scene.runner->update();
            AssertThat(scene.runner->result().outcome == CombatOutcome::Success, IsTrue());
        });

        it("reports surviving allies and can fail the scene when one is lost", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            auto tolerant = startScene(world, 1, 1);
            tolerant.runner->update();
            AssertThat(tolerant.runner->result().alliesSurvived, Equals(std::size_t(1)));
            destroy(world, shipsWhere(world, *tolerant.runner, tolerant.player, false).front());
            tolerant.runner->update();
            AssertThat(tolerant.runner->result().alliesSurvived, Equals(std::size_t(0)));
            AssertThat(tolerant.runner->result().outcome == CombatOutcome::Running, IsTrue());

            World::reset(false);
            auto& second = *World::instance(World::Mode::Server);
            auto strict = startScene(second, 1, 1, true);
            destroy(second, shipsWhere(second, *strict.runner, strict.player, false).front());
            strict.runner->update();
            AssertThat(strict.runner->result().outcome == CombatOutcome::Failure, IsTrue());
        });

        it("fails once the time limit has elapsed", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            auto scene = startScene(world, 1, 0, false, 2);
            for (int i = 0; i < 5 && !scene.runner->finished(); ++i) {
                world.update(0.05f);
                scene.runner->update();
            }
            AssertThat(scene.runner->result().outcome == CombatOutcome::Failure, IsTrue());
        });
    });

    describe("Ship handling", [] {
        it("reaches the authored top speed and turn rate regardless of hull mass", [] {
            loadData();
            WorldResetGuard guard;
            World::reset(false);
            auto& world = *World::instance(World::Mode::Server);
            for (const std::string key : {"bolt", "dreadnought"}) {
                std::unique_ptr<Ship> ship(WorldObjectBuilder(key, world).buildShip());
                const auto power = ship->components().enginePower();
                const auto& physics = ship->physics();
                const float speed = Property<float>::get(key + ".general.maxSpeed");
                const float turn = Property<float>::get(key + ".general.turnRate");
                AssertThat(power.directional().z / (physics.maxMass() * physics.directionalDampening()),
                    EqualsWithDelta(speed, 0.01f * speed));
                AssertThat(glm::degrees(power.angular().x / (physics.maxMass() * physics.angularDampening())),
                    EqualsWithDelta(turn, 0.01f * turn));
            }
        });
    });
});
