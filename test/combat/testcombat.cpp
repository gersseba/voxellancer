#include <bandit/bandit.h>

#include <memory>
#include <optional>
#include <vector>

#include "ai/character.h"
#include "combat/combat.h"
#include "campaign/conquest/conquestloadout.h"
#include "combat/combatscenario.h"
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
        Ship* ship = WorldObjectBuilder("bolt", world).buildShip();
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

        it("goes on without the player while an ally lives and fails once the last friendly is gone", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            auto scene = startScene(world, 1, 1);
            destroy(world, scene.player);
            scene.runner->update();
            AssertThat(scene.runner->result().outcome == CombatOutcome::Running, IsTrue());
            AssertThat(scene.runner->result().players.front().alive, IsFalse());
            destroy(world, shipsWhere(world, *scene.runner, scene.player, false).front());
            scene.runner->update();
            AssertThat(scene.runner->result().outcome == CombatOutcome::Failure, IsTrue());
        });

        it("records the state of a scene that is aborted and ignores a finished one", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            auto scene = startScene(world, 2, 1);
            destroy(world, shipsWhere(world, *scene.runner, scene.player, true).front());
            scene.runner->abort();
            const auto& result = scene.runner->result();
            AssertThat(result.outcome == CombatOutcome::Aborted, IsTrue());
            AssertThat(result.hostilesRemaining(), Equals(std::size_t(1)));
            AssertThat(result.alliesSurvived, Equals(std::size_t(1)));
            AssertThat(scene.runner->finished(), IsTrue());

            World::reset(false);
            auto& second = *World::instance(World::Mode::Server);
            auto done = startScene(second, 0, 0);
            done.runner->update();
            done.runner->abort();
            AssertThat(done.runner->result().outcome == CombatOutcome::Success, IsTrue());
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

    describe("CombatScenario", []() {
        before_each([]() { loadData(); World::reset(false); });

        it("gives every ship the AI its setup describes and keeps it when the AI is resumed", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            CombatSetup setup;
            setup.engagementRange = 50.0f;
            auto ship = [](CombatSide side, float x) {
                CombatShipSetup entry;
                entry.loadout = conquest::stockLoadout("bolt");
                entry.side = side;
                entry.position = glm::vec3(x, 0.0f, 0.0f);
                return entry;
            };
            setup.ships = {ship(CombatSide::Player, 0), ship(CombatSide::Ally, 100),
                ship(CombatSide::Hostile, 300), ship(CombatSide::Hostile, 400)};
            setup.ships[1].ai.archetype = AiArchetype::Cruiser;
            setup.ships[1].ai.skill = {0.5f, 0.6f, 0.25f};
            setup.ships[2].ai.passive = true;
            setup.ships[3].ai.engagementRange = 7.0f;

            CombatScenario scenario(world, setup);
            scenario.load();
            AssertThat(scenario.playerShip() == scenario.ship(0), IsTrue());
            auto fightOf = [&](std::size_t index) {
                return std::dynamic_pointer_cast<FightTask>(scenario.ship(index)->character()->task());
            };
            const auto ally = fightOf(1);
            AssertThat(ally != nullptr, IsTrue());
            AssertThat(ally->archetype() == AiArchetype::Cruiser, IsTrue());
            AssertThat(ally->shooting().skill().accuracy, Equals(0.25f));
            AssertThat(ally->engagementRange(), Equals(50.0f));
            AssertThat(scenario.ship(2)->character()->task() == nullptr, IsTrue());
            AssertThat(fightOf(3)->engagementRange(), Equals(7.0f));

            scenario.ship(1)->character()->setTask(nullptr);
            scenario.runner()->resumeAi(*world.entityId(scenario.ship(1)));
            AssertThat(fightOf(1)->archetype() == AiArchetype::Cruiser, IsTrue());
            AssertThat(fightOf(1)->shooting().skill().accuracy, Equals(0.25f));
        });
    });

    describe("CombatScenario groups and listeners", []() {
        before_each([]() { loadData(); World::reset(false); });

        struct Recorder : CombatListener {
            int ticks = 0, finished = 0;
            CombatOutcome outcome = CombatOutcome::Running;
            void onCombatTick(CombatRunner&) override { ++ticks; }
            void onCombatFinished(const CombatResult& result) override { ++finished; outcome = result.outcome; }
        };

        it("drives its listeners from world updates and reports the end once", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            CombatSetup setup;
            setup.engagementRange = 1000.0f;
            CombatShipSetup ally, hostile;
            ally.loadout.hull = hostile.loadout.hull = "bolt";
            ally.side = CombatSide::Ally;
            hostile.side = CombatSide::Hostile;
            hostile.position = glm::vec3(0, 0, -500);
            setup.ships = {ally, hostile};
            Recorder recorder;
            CombatScenario scenario(world, setup);
            scenario.addListener(&recorder);
            scenario.load();
            world.update(0.05f);
            world.update(0.05f);
            AssertThat(recorder.ticks, Equals(2));
            AssertThat(recorder.finished, Equals(0));
            destroy(world, scenario.groupActors(1).front());
            world.update(0.05f);
            world.update(0.05f);
            AssertThat(recorder.finished, Equals(1));
            AssertThat(recorder.outcome == CombatOutcome::Success, IsTrue());
            AssertThat(recorder.ticks, Equals(3));
        });

        it("adds groups to either side and tracks each one's ships and rockets", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            CombatSetup setup;
            CombatShipSetup player, hostile;
            player.loadout.hull = hostile.loadout.hull = "bolt";
            player.side = CombatSide::Player;
            hostile.side = CombatSide::Hostile;
            hostile.position = glm::vec3(0, 0, -500);
            setup.ships = {player, hostile};
            CombatScenario scenario(world, setup);
            scenario.load();
            AssertThat(scenario.groupCount(), Equals(std::size_t(2)));

            CombatShipSetup joiner;
            joiner.loadout.hull = "bolt";
            joiner.loadout.rocketBay = rockets::Bay(1, 40);
            joiner.loadout.rocketBay->add(0, 2);
            joiner.position = glm::vec3(100, 0, 0);
            auto second = joiner;
            second.position = glm::vec3(200, 0, 0);
            const auto friendly = scenario.addGroup(CombatSide::Ally, {joiner, second});
            joiner.position = glm::vec3(0, 0, -900);
            const auto enemy = scenario.addGroup(CombatSide::Hostile, {joiner});
            AssertThat(scenario.groupActors(friendly).size(), Equals(std::size_t(2)));
            AssertThat(scenario.runner()->isHostile(scenario.groupActors(enemy).front()), IsTrue());
            AssertThat(scenario.runner()->isHostile(scenario.groupActors(friendly).front()), IsFalse());
            AssertThat(scenario.runner()->result().hostilesTotal, Equals(std::size_t(2)));

            destroy(world, scenario.groupActors(friendly)[1]);
            const auto alive = scenario.groupAlive(friendly);
            AssertThat(static_cast<bool>(alive[0]), IsTrue());
            AssertThat(static_cast<bool>(alive[1]), IsFalse());
            const auto left = scenario.groupRockets(friendly);
            AssertThat(left.size(), Equals(std::size_t(2)));
            AssertThat(left[1].front().count, Equals(std::uint16_t(2)));
        });
    });

    describe("CombatScenario without a campaign", []() {
        before_each([]() { loadData(); World::reset(false); });

        it("runs an AI-only battle from loadouts written by hand", []() {
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            CombatSetup setup;
            setup.engagementRange = 1000.0f;
            auto ship = [](CombatSide side, float x) {
                CombatShipSetup entry;
                entry.loadout.hull = "bolt";
                entry.side = side;
                entry.position = glm::vec3(x, 0.0f, 0.0f);
                return entry;
            };
            setup.ships = {ship(CombatSide::Ally, 0), ship(CombatSide::Hostile, 400)};
            CombatScenario scenario(world, setup);
            scenario.load();
            AssertThat(scenario.playerShip() == nullptr, IsTrue());
            scenario.runner()->update();
            AssertThat(scenario.runner()->result().outcome == CombatOutcome::Running, IsTrue());
            AssertThat(scenario.runner()->result().players.empty(), IsTrue());
            scenario.runner()->abort();
            AssertThat(scenario.runner()->result().outcome == CombatOutcome::Aborted, IsTrue());
        });
    });

    describe("Ship handling", [&] {
        it("reaches the authored top speed and turn rate regardless of hull mass", [&] {
            loadData();
            WorldResetGuard guard;
            World::reset(false);
            auto& world = *World::instance(World::Mode::Server);
            for (const std::string key : {"bolt", "dreadnought"}) {
                std::unique_ptr<Ship> ship(WorldObjectBuilder(key, world).buildShip());
                const auto power = ship->components().enginePower();
                const auto& physics = ship->physics();
                const float speed = Property<float>(key + ".general.maxSpeed").get();
                const float turn = Property<float>(key + ".general.turnRate").get();
                AssertThat(power.directional().z / (physics.maxMass() * physics.directionalDampening()),
                    EqualsWithDelta(speed, 0.01f * speed));
                AssertThat(glm::degrees(power.angular().x / (physics.maxMass() * physics.angularDampening())),
                    EqualsWithDelta(turn, 0.01f * turn));
            }
        });

        it("keeps the top speed but spools up faster with an authored acceleration", [&] {
            ShipHandling handling;
            handling.maxSpeed = 100;
            handling.turnRate = 1;
            handling.acceleration = 500;
            AssertThat(handling.directionalDampening(), EqualsWithDelta(5.0f, 0.0001f));
            const auto power = handling.power(1.0f, 1, 2.0f, 1.0f);
            AssertThat(power.directional().z, EqualsWithDelta(1000.0f, 0.01f));
            // Terminal speed of the linear drag: thrust / (mass * dampening).
            AssertThat(power.directional().z / (2.0f * handling.directionalDampening()), EqualsWithDelta(100.0f, 0.01f));
        });
    });
});
