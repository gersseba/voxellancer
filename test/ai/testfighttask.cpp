#include <bandit/bandit.h>

#include <memory>
#include <limits>
#include <stdexcept>
#include <iostream>
#include <cmath>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "ai/basictasks/fighttask.h"
#include "ai/boardcomputer.h"
#include "ai/character.h"
#include "ai/squad.h"
#include "ai/squadlogic.h"
#include "client/remotevoxelgeometry.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "equipment/hardpoint.h"
#include "equipment/weapons/gun.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/voxel.h"
#include "voxel/voxelaimselection.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "resource/weaponbuilder.h"
#include "physics/physics.h"
#include "scenarios/aiduelscenario.h"
#include "utils/simulationtickrunner.h"
#include "utils/aimer.h"
#include "worldobject/helper/hardpointaimhelper.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobjectinfo.h"
#include "utils/handle/handle.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/ship.h"

using namespace bandit;

namespace {
    Ship* buildTarget(
        World& world,
        const std::string& definition,
        const glm::vec3& position)
    {
        Ship* ship = WorldObjectBuilder(definition, world).buildShip();
        ship->transform().setPosition(position);
        world.god().scheduleSpawn(ship);
        return ship;
    }

    void advanceAi(World& world) {
        for (std::uint32_t tick = 0; tick < Ship::AiUpdateIntervalTicks; ++tick)
            world.update(1.0f / 30.0f);
    }

    void advanceTasks(
        World& world,
        const std::vector<FightTask*>& tasks,
        int ticks)
    {
        for (int tick = 0; tick < ticks; ++tick) {
            world.update(1.0f / 30.0f);
            for (FightTask* task : tasks) {
                task->update(1.0f / 30.0f);
            }
        }
    }
}

go_bandit([]() {
    describe("FightTask", []() {
        before_each([]() {
            PropertyManager::instance()->reset();
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment/engines").read();
            PropertyDirectory("data/equipment/shields").read();
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/projectiles").read();
            World::reset(false);
        });

        it("flies every ship by the doctrine of its class unless told otherwise", []() {
            World world(World::Mode::Server);
            Ship* fighter = WorldObjectBuilder("bolt", world).buildShip();
            Ship* cruiser = WorldObjectBuilder("capital", world).buildShip();

            AssertThat(fighter->shipType(), Equals(ShipType::Fighter));
            AssertThat(cruiser->shipType(), Equals(ShipType::Cruiser));
            AssertThat(fighter->shipClass() == ShipClass::Fighter, IsTrue());
            AssertThat(cruiser->shipClass() == ShipClass::Battleship, IsTrue());
            AssertThat(
                FightTask(fighter->boardComputer(), {}).archetype(),
                Equals(AiArchetype::Doctrine));
            AssertThat(
                FightTask(cruiser->boardComputer(), {}).archetype(),
                Equals(AiArchetype::Doctrine));

            delete fighter;
            delete cruiser;
        });

        it("holds dormant ships until a target closes in or they take damage", []() {
            World world(World::Mode::Server);
            Ship* owner = buildTarget(world, "bolt", glm::vec3(0.0f));
            Ship* target = buildTarget(world, "bolt", glm::vec3(1500.0f, 0.0f, 0.0f));
            Ship* bystander = buildTarget(world, "bolt", glm::vec3(0.0f, 0.0f, 1500.0f));
            world.god().spawn();
            auto task = std::make_shared<FightTask>(owner->boardComputer(),
                std::vector<Handle<WorldObject>>{target->handle<WorldObject>()});
            task->setEngagementRange(900.0f);
            owner->character()->setTask(task);
            for (int tick = 0; tick < 60; ++tick) world.update(1.0f / 30.0f);
            AssertThat(task->engaged(), IsFalse());
            AssertThat(glm::length(owner->position()) < 1.0f, IsTrue());
            AssertThat(glm::length(owner->components().engineState().directional()), Equals(0.0f));

            target->transform().setPosition(glm::vec3(850.0f, 0.0f, 0.0f));
            advanceAi(world);
            AssertThat(task->engaged(), IsTrue());

            auto ambushed = std::make_shared<FightTask>(bystander->boardComputer(),
                std::vector<Handle<WorldObject>>{target->handle<WorldObject>()});
            ambushed->setEngagementRange(100.0f);
            bystander->character()->setTask(ambushed);
            advanceAi(world);
            AssertThat(ambushed->engaged(), IsFalse());
            Voxel* hull = bystander->voxelMap().begin()->second;
            hull->applyDamage(hull->hp() * 0.5f);
            advanceAi(world);
            AssertThat(ambushed->engaged(), IsTrue());
            AssertThrows(std::invalid_argument, ambushed->setEngagementRange(-1.0f));
        });

        it("prefers the nearest fighter and falls back when none exist", []() {
            World world(World::Mode::Server);
            std::unique_ptr<Ship> owner(
                WorldObjectBuilder("bolt", world).buildShip());
            std::vector<Handle<WorldObject>> targets;
            Ship* cruiser = buildTarget(
                world, "capital", glm::vec3(1200.0f, 0.0f, 0.0f));
            Ship* fartherFighter = buildTarget(
                world, "swift", glm::vec3(2100.0f, 0.0f, 0.0f));
            Ship* nearerFighter = buildTarget(
                world, "lance", glm::vec3(1700.0f, 0.0f, 0.0f));
            targets.push_back(cruiser->handle<WorldObject>());
            targets.push_back(fartherFighter->handle<WorldObject>());
            targets.push_back(nearerFighter->handle<WorldObject>());
            world.god().spawn();

            FightTask fighterTask(
                owner->boardComputer(), targets, AiArchetype::Fighter);
            advanceTasks(world, {&fighterTask}, 40);
            AssertThat(fighterTask.primaryTarget(), Equals(nearerFighter));

            FightTask cruiserTask(
                owner->boardComputer(), targets, AiArchetype::Cruiser);
            advanceTasks(world, {&cruiserTask}, 120);
            AssertThat(cruiserTask.primaryTarget(), Equals(cruiser));

            FightTask fallbackTask(
                owner->boardComputer(),
                {cruiser->handle<WorldObject>()},
                AiArchetype::Fighter);
            advanceTasks(world, {&fallbackTask}, 40);
            AssertThat(fallbackTask.primaryTarget(), Equals(cruiser));
        });

        it("shares the leader's primary target across squad members", []() {
            World world(World::Mode::Server);
            std::unique_ptr<Ship> leader(
                WorldObjectBuilder("bolt", world).buildShip());
            std::unique_ptr<Ship> follower(
                WorldObjectBuilder("bolt", world).buildShip());
            follower->transform().setPosition(glm::vec3(10.0f, 0.0f, 0.0f));
            const std::shared_ptr<Squad> squad = std::make_shared<Squad>();
            leader->squadLogic()->joinSquad(squad);
            follower->squadLogic()->joinSquad(squad);

            Ship* target = buildTarget(
                world, "bolt", glm::vec3(1200.0f, 0.0f, 0.0f));
            Ship* otherTarget = buildTarget(
                world, "bolt", glm::vec3(1700.0f, 0.0f, 0.0f));
            const std::vector<Handle<WorldObject>> targets{
                otherTarget->handle<WorldObject>(),
                target->handle<WorldObject>()};
            world.god().spawn();

            FightTask leaderTask(leader->boardComputer(), targets);
            FightTask followerTask(follower->boardComputer(), targets);
            advanceTasks(world, {&leaderTask, &followerTask}, 120);
            AssertThat(leaderTask.primaryTarget(), Equals(target));
            AssertThat(followerTask.primaryTarget(), Equals(target));
        });

        it("leads moving targets using inherited projectile velocity and rejects unreachable shots", []() {
            World world(World::Mode::Server);
            std::unique_ptr<Ship> owner(WorldObjectBuilder("bolt",world).buildShip());
            std::unique_ptr<Ship> target(WorldObjectBuilder("bolt",world).buildShip());
            target->transform().setPosition(glm::vec3(0,0,-300));
            const auto mount = owner->components().hardpoints().front();
            owner->physics().setSpeed(Speed(glm::vec3(100,0,0),glm::vec3(0)));
            target->physics().setSpeed(Speed(glm::vec3(100,0,0),glm::vec3(0)));
            HardpointAimHelper matched(mount.get(),target.get());
            AssertThat(matched.isHittable(),IsTrue());
            AssertThat(glm::distance(matched.point(),target->position()) < 0.001f,IsTrue());
            owner->physics().setSpeed(Speed());
            HardpointAimHelper crossing(mount.get(),target.get());
            AssertThat(crossing.isHittable(),IsTrue());
            AssertThat(crossing.point().x > 50,IsTrue());
            target->physics().setSpeed(Speed(glm::vec3(0,0,-1000),glm::vec3(0)));
            HardpointAimHelper escaping(mount.get(),target.get());
            AssertThat(escaping.isHittable(),IsFalse());
            target->physics().setSpeed(Speed());
            target->transform().setPosition(glm::vec3(0,0,-700));
            static_cast<Gun*>(mount->weapon().get())->setBulletSpeed(1000);
            HardpointAimHelper pastRange(mount.get(),target.get());
            AssertThat(pastRange.isHittable(),IsFalse());
        });

        it("converges manual fire at the nearest crosshair voxel or shortest gun range", []() {
            World world(World::Mode::Server);
            auto* shooter = buildTarget(world, "bolt", glm::vec3(0));
            auto* target = new WorldObject();
            target->setWorld(world);
            target->addVoxel(new Voxel(glm::ivec3(2, 0, 0), 0xffffff, 1, 100));
            target->transform().setPosition(glm::vec3(0, 0, -80));
            world.god().scheduleSpawn(target);
            world.god().spawn();
            auto& mounts = shooter->components().hardpoints();
            mounts.front()->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder("pulselaser").build()));
            mounts.back()->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder("kineticrailgun").build()));
            float range = std::numeric_limits<float>::infinity();
            for (const auto& mount : mounts) {
                const auto* gun = dynamic_cast<Gun*>(mount->weapon().get());
                if (!gun) continue;
                range = std::min(range, std::min(gun->bulletSpeed()*gun->bulletLifetime(),
                    gun->profile().range));
            }
            Aimer aimer(shooter);
            const Ray ray(glm::vec3(0), glm::vec3(0, 0, -1));
            AssertThat(aimer.aim(ray).hitVoxel, IsTrue());
            AssertThat(glm::distance(aimer.aim(ray).point, glm::vec3(0, 0, -80)) < 0.001f, IsTrue());
            auto* nearer = new WorldObject();
            nearer->setWorld(world);
            nearer->addVoxel(new Voxel(glm::ivec3(0), 0xffffff, 1, 100));
            nearer->transform().setPosition(glm::vec3(0, 0, -30));
            world.god().scheduleSpawn(nearer);
            world.god().spawn();
            AssertThat(glm::distance(aimer.aim(ray).point, glm::vec3(0, 0, -30)) < 0.001f, IsTrue());
            nearer->updateTransformAndGeode(glm::vec3(10, 0, -30), nearer->orientation());
            target->updateTransformAndGeode(glm::vec3(0, 0, -range - 20), target->orientation());
            AssertThat(aimer.aim(ray).hitVoxel, IsFalse());
            AssertThat(glm::distance(aimer.aim(ray).point, glm::vec3(0, 0, -range)) < 0.001f, IsTrue());
            target->updateTransformAndGeode(glm::vec3(10, 0, -80), target->orientation());
            AssertThat(glm::distance(aimer.aim(ray).point, glm::vec3(0, 0, -range)) < 0.001f, IsTrue());
        });

        it("intersects rotated and scaled voxel cubes in world-distance order", []() {
            const auto rotation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 1, 0));
            const glm::vec3 origin(0), direction(0, 0, -1), position(0, 0, -10);
            const auto hit = voxelRayInterval(origin, direction, position, rotation, 2.0f,
                glm::vec3(0), glm::ivec3(0), 20);
            AssertThat(hit.has_value(), IsTrue());
            AssertThat(std::abs(hit->x - 9.0f) < 0.001f, IsTrue());
            AssertThat(std::abs(hit->y - 11.0f) < 0.001f, IsTrue());
            AssertThat(voxelRayInterval(origin, direction, position, rotation, 2.0f,
                glm::vec3(0), glm::ivec3(0), 8).has_value(), IsFalse());
            AssertThat(voxelRayInterval(origin, direction, position, rotation, 2.0f,
                glm::vec3(0), glm::ivec3(0, 2, 0), 20).has_value(), IsFalse());
        });

        it("aims at a surviving voxel near the mass center of a hollow target", []() {
            World world(World::Mode::Server);
            std::unique_ptr<Ship> owner(WorldObjectBuilder("bolt", world).buildShip());
            WorldObject target;
            target.setWorld(world);
            target.addVoxel(new Voxel(glm::ivec3(0, 2, 0), 0xffffff, 1, 100));
            target.addVoxel(new Voxel(glm::ivec3(4, 2, 0), 0xffffff, 1, 100));
            target.transform().setPosition(glm::vec3(0, 0, -200));
            target.transform().setOrientation(glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 0, 1)));
            const auto mount = owner->components().hardpoints().front();
            HardpointAimHelper first(mount.get(), &target, true, true);
            AssertThat(first.isHittable(), IsTrue());
            AssertThat(glm::distance(first.point(),
                target.transform().applyTo(glm::vec3(0, 2, 0))) < 0.001f, IsTrue());

            target.removeVoxel(target.voxel(glm::ivec3(0, 2, 0)));
            HardpointAimHelper remaining(mount.get(), &target, true, true);
            AssertThat(remaining.isHittable(), IsTrue());
            AssertThat(glm::distance(remaining.point(),
                target.transform().applyTo(glm::vec3(4, 2, 0))) < 0.001f, IsTrue());
            target.removeVoxel(target.voxel(glm::ivec3(4, 2, 0)));
            HardpointAimHelper empty(mount.get(), &target, true, true);
            AssertThat(empty.isHittable(), IsFalse());
        });

        it("reconstructs the replicated mass center and rotating voxel positions after damage", []() {
            World world(World::Mode::Server);
            WorldObject target;
            target.setWorld(world);
            target.addVoxel(new Voxel(glm::ivec3(2, 1, 4), 0xffffff, 2, 100));
            target.addVoxel(new Voxel(glm::ivec3(8, 3, 5), 0xffffff, 1, 100));
            std::vector<voxellancer::protocol::EntityVoxelState> cells{
                {glm::ivec3(2, 1, 4), 0xffffff, 2, 100, 100},
                {glm::ivec3(8, 3, 5), 0xffffff, 1, 100, 100}};
            target.transform().setScale(2);
            target.transform().setPosition(glm::vec3(10, 20, -100));
            target.transform().setOrientation(glm::angleAxis(1.0f, glm::vec3(0, 1, 0)));
            Transform replica;
            replica.setPosition(target.position());
            replica.setOrientation(target.orientation());
            replica.setScale(target.transform().scale());
            replica.setCenter(remoteVoxelCenter(cells));
            AssertThat(glm::distance(replica.applyTo(glm::vec3(cells[0].cell)),
                target.transform().applyTo(glm::vec3(cells[0].cell))) < 0.001f, IsTrue());

            target.removeVoxel(target.voxel(cells[0].cell));
            cells.erase(cells.begin());
            replica.setPosition(target.position());
            replica.setCenter(remoteVoxelCenter(cells));
            AssertThat(glm::distance(replica.applyTo(glm::vec3(cells[0].cell)),
                target.transform().applyTo(glm::vec3(cells[0].cell))) < 0.001f, IsTrue());
        });

        it("limits AI engine inputs to the same unit vectors as player controls", []() {
            World world(World::Mode::Server);
            std::unique_ptr<Ship> ship(WorldObjectBuilder("bolt", world).buildShip());
            auto* computer = ship->boardComputer();
            computer->setEngineState(EngineState(glm::vec3(1, 1, 1), glm::vec3(-1, 1, 1)));
            computer->update(1.0f / 30.0f);
            AssertThat(glm::length(ship->components().engineState().directional()), EqualsWithDelta(1.0f, 0.00001f));
            AssertThat(glm::length(ship->components().engineState().angular()), EqualsWithDelta(1.0f, 0.00001f));
            computer->rotateTo(glm::vec3(100, 100, 100));
            computer->update(1.0f / 30.0f);
            AssertThat(glm::length(ship->components().engineState().angular()) <= 1.00001f, IsTrue());
        });

        it("turns the interceptor toward a directly rearward target and clears thrust after target loss", []() {
            World world(World::Mode::Server);
            auto* owner = buildTarget(world,"bolt",glm::vec3(0));
            auto* target = buildTarget(world,"bolt",glm::vec3(0,0,300));
            world.god().spawn();
            FightTask task(owner->boardComputer(),{target->handle<WorldObject>()},AiArchetype::Interceptor);
            task.update(1.0f/30);
            const auto angular = owner->boardComputer()->engineState().angular();
            AssertThat(std::isfinite(angular.x) && std::isfinite(angular.y) &&
                std::isfinite(angular.z),IsTrue());
            AssertThat(glm::length(angular) > 0.1f,IsTrue());
            world.god().scheduleRemoval(target);
            world.god().remove();
            task.update(1.0f/30);
            AssertThat(task.isFinished(),IsTrue());
            AssertThat(glm::length(owner->boardComputer()->engineState().directional()),Equals(0.0f));
            AssertThat(glm::length(owner->boardComputer()->engineState().angular()),Equals(0.0f));
        });

        it("brakes an interceptor on a high-closing-speed collision course instead of chasing through", []() {
            World world(World::Mode::Server);
            auto* owner = buildTarget(world,"bolt",glm::vec3(0));
            auto* target = buildTarget(world,"bolt",glm::vec3(0,0,-100));
            world.god().spawn();
            owner->physics().setSpeed(Speed(glm::vec3(0,0,-120),glm::vec3(0)));
            FightTask task(owner->boardComputer(),{target->handle<WorldObject>()},AiArchetype::Interceptor);
            task.update(1.0f/30);
            AssertThat(owner->boardComputer()->engineState().directional().z > 0,IsTrue());
            world.god().spawn();
        });

        it("recovers its reactor in bursts without letting an unaffordable mount starve usable guns", []() {
            World world(World::Mode::Server);
            auto* owner = buildTarget(world,"bolt",glm::vec3(0));
            auto* target = buildTarget(world,"bolt",glm::vec3(0,0,-250));
            world.god().spawn();
            auto& factions = world.factionMatrix();
            owner->character()->setFaction(factions.policeFaction());
            target->character()->setFaction(factions.pirateFaction());
            factions.getRelation(factions.policeFaction(),factions.pirateFaction()).setFriendliness(-100);
            auto& components = owner->components();
            components.configureWeaponEnergy(20,10,1);
            for (const auto& mount : components.hardpoints())
                mount->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder("kineticrailgun").build()));
            auto pulse = std::shared_ptr<Weapon>(WeaponBuilder("pulselaser").build());
            components.hardpoints().front()->setWeapon(pulse);
            FightTask task(owner->boardComputer(),{target->handle<WorldObject>()},AiArchetype::Interceptor);
            task.shooting().setSkill({1,1,1});
            task.update(1.0f/30);
            const float afterFirstShot = 20.0f - pulse->energyCost();
            AssertThat(components.weaponEnergy(),EqualsWithDelta(afterFirstShot,0.0001f));
            AssertThat(components.consumeWeaponEnergy(afterFirstShot),IsTrue());
            task.update(1.0f/30);
            components.update(1.5f);
            task.update(1.0f/30);
            AssertThat(components.weaponEnergy(),Equals(5.0f));
            components.update(0.7f);
            task.update(1.0f/30);
            AssertThat(components.weaponEnergy(),
                EqualsWithDelta(20.0f*0.6f - pulse->energyCost(),0.0001f));
            world.god().spawn();
        });

        it("sends a fighter that breaks off ahead of itself on every heading", []() {
            for (int step = 0; step < 8; ++step) {
                World world(World::Mode::Server);
                auto* owner = buildTarget(world, "bolt", glm::vec3(0));
                const auto heading = glm::angleAxis(glm::radians(45.0f * step), glm::vec3(0, 1, 0));
                owner->transform().setOrientation(heading);
                auto* target = buildTarget(world, "bolt", heading * glm::vec3(0, 0, -60));
                world.god().spawn();
                FightTask task(owner->boardComputer(), {target->handle<WorldObject>()}, AiArchetype::Fighter);
                advanceTasks(world, {&task}, 40);
                const auto thrust = glm::normalize(owner->boardComputer()->engineState().directional());
                AssertThat(thrust.z < -0.9f, IsTrue());
            }
        });

        it("isolates one experiment variable per duel and mirrors the inputs", []() {
            std::array<std::array<glm::vec3,2>,AiDuelScenario::DuelCount> positions;
            for (std::size_t index = 0; index < AiDuelScenario::DuelCount; ++index) {
                World world(World::Mode::Server);
                AiDuelScenario scenario(world,index);
                scenario.load();
                AssertThat(world.ships().size(),Equals(std::size_t(2)));
                auto duel = scenario.duel();
                AssertThat(duel.initialHull[0],Equals(duel.initialHull[1]));
                for (int side = 0; side < 2; ++side) {
                    auto* ship = static_cast<Ship*>(duel.ships[side].get());
                    auto task = std::dynamic_pointer_cast<FightTask>(ship->character()->task());
                    AssertThat(bool(task),IsTrue());
                    AssertThat(task->archetype(),Equals(duel.behaviours[side]));
                    const auto& skill = task->shooting().skill();
                    const auto& other = duel.skills[1-side];
                    const int differences = int(skill.lead != other.lead)+
                        int(skill.tracking != other.tracking)+int(skill.accuracy != other.accuracy);
                    AssertThat(differences,Equals(index < 4 ? 0 : 1));
                    if (index >= 4) {
                        AssertThat(duel.behaviours[0],Equals(duel.behaviours[1]));
                        AssertThat(skill.lead,Equals(duel.skills[side].lead));
                        AssertThat(skill.tracking,Equals(duel.skills[side].tracking));
                        AssertThat(skill.accuracy,Equals(duel.skills[side].accuracy));
                        const float value = side == 1 ? 1.0f : ((index-4)%4 < 2 ? 0.0f : 0.5f);
                        switch (duel.experiment) {
                        case AiDuelScenario::Experiment::Lead:
                            AssertThat(skill.lead,Equals(value)); break;
                        case AiDuelScenario::Experiment::Tracking:
                            AssertThat(skill.tracking,Equals(value)); break;
                        case AiDuelScenario::Experiment::Accuracy:
                            AssertThat(skill.accuracy,Equals(value)); break;
                        default: AssertThat(false,IsTrue());
                        }
                    }
                    AssertThat(task->targets().size(),Equals(std::size_t(1)));
                    AssertThat(task->targets()[0].get(),Equals(duel.ships[1-side].get()));
                    AssertThat(ship->info().invulnerable(),IsFalse());
                    positions[index][side] = ship->position();
                }
                const auto x = duel.ships[0].get()->position().x;
                AssertThat(duel.mirrored ? x > 0 : x < 0,IsTrue());
                if (index%2) {
                    for (int side = 0; side < 2; ++side)
                        AssertThat(glm::distance(positions[index][side],positions[index-1][1-side]) < 0.001f,IsTrue());
                }
            }
        });

        it("records a mutual loss", []() {
            World world(World::Mode::Server);
            AiDuelScenario scenario(world,0);
            scenario.load();
            for (auto* ship : world.ships()) world.god().scheduleRemoval(ship);
            world.god().remove();
            world.update(1.0f/30);
            AssertThat(scenario.resolved(),IsTrue());
            AssertThat(scenario.duel().result,Equals(AiDuelScenario::Result::MutualLoss));
        });

        it("keeps an unfinished duel active until exactly the comparison limit and freezes the timeout", []() {
            World world(World::Mode::Server);
            AiDuelScenario scenario(world,0);
            scenario.load();
            for (auto* ship : world.ships()) {
                ship->character()->setTask(nullptr);
                ship->physics().setSpeed(Speed());
            }
            const auto limit = AiDuelScenario::DurationSeconds*SimulationTickRunner::TickRate;
            for (int tick = 0; tick < limit-1; ++tick) world.update(1.0f/30);
            AssertThat(scenario.resolved(),IsFalse());
            world.update(1.0f/30);
            AssertThat(scenario.resolved(),IsTrue());
            AssertThat(scenario.duel().result,Equals(AiDuelScenario::Result::Timeout));
            AssertThat(scenario.duel().hull[0],Equals(1.0f));
            AssertThat(scenario.duel().hull[1],Equals(1.0f));
            world.update(1.0f/30);
            AssertThat(scenario.elapsedTicks(),Equals(static_cast<std::uint64_t>(limit)));
        });

        it("ends the combat on the first loss but lets in-flight return fire resolve before awarding a win", []() {
            World world(World::Mode::Server);
            AiDuelScenario scenario(world,0);
            scenario.load();
            for (auto* ship : world.ships()) {
                ship->character()->setTask(nullptr);
                ship->physics().setSpeed(Speed());
            }
            auto duel = scenario.duel();
            world.god().scheduleRemoval(duel.ships[0].get());
            world.god().remove();
            for (int tick = 0; tick < 2*SimulationTickRunner::TickRate; ++tick)
                world.update(1.0f/30);
            AssertThat(scenario.finished(),IsTrue());
            AssertThat(scenario.resolved(),IsFalse());
            world.update(1.0f/30);
            AssertThat(scenario.duel().result,Equals(AiDuelScenario::Result::SideBWin));
            world.god().scheduleRemoval(duel.ships[1].get());
            world.god().remove();
            world.update(1.0f/30);
            AssertThat(scenario.duel().result,Equals(AiDuelScenario::Result::SideBWin));
        });

        it("blends lead independently and rejects invalid skill changes without changing the configuration", []() {
            World world(World::Mode::Server);
            auto* owner = buildTarget(world,"bolt",glm::vec3(0));
            auto* target = buildTarget(world,"bolt",glm::vec3(0,0,-300));
            world.god().spawn();
            target->physics().setSpeed(Speed(glm::vec3(100,0,0),glm::vec3(0)));
            std::vector<Handle<WorldObject>> targets{target->handle<WorldObject>()};
            const auto mount = owner->components().hardpoints().front();
            HardpointAimHelper helper(mount.get(),target);
            AssertThat(helper.isHittable(),IsTrue());
            ShootingController shooting(owner->boardComputer(),{0,1,1});
            for (float lead : {0.0f,0.5f,1.0f}) {
                shooting.setSkill({lead,1,1});
                shooting.update(0.2f,targets,target,false);
                const auto point = shooting.aimPoint(mount.get());
                AssertThat(point.has_value(),IsTrue());
                AssertThat(glm::distance(*point,glm::mix(target->position(),helper.point(),lead)) < 0.001f,IsTrue());
            }
            for (const auto& invalid : {ShootingSkill{-0.01f,1,1},ShootingSkill{1,1.01f,1},
                    ShootingSkill{1,1,std::numeric_limits<float>::quiet_NaN()}}) {
                bool rejected = false;
                try { shooting.setSkill(invalid); }
                catch (const std::invalid_argument&) { rejected = true; }
                AssertThat(rejected,IsTrue());
                AssertThat(shooting.skill().lead,Equals(1.0f));
                AssertThat(shooting.skill().tracking,Equals(1.0f));
                AssertThat(shooting.skill().accuracy,Equals(1.0f));
            }
        });

        it("slews the crosshair slowly at zero tracking, retains it on target switches, and tracks instantly at one", []() {
            World world(World::Mode::Server);
            auto* owner = buildTarget(world,"bolt",glm::vec3(0));
            auto* target = buildTarget(world,"bolt",glm::vec3(40,0,-250));
            auto* other = buildTarget(world,"bolt",glm::vec3(-100,0,-250));
            world.god().spawn();
            const auto mount = owner->components().hardpoints().front();
            const auto origin = mount->voxel()->position();
            std::vector<Handle<WorldObject>> targets{target->handle<WorldObject>()};
            ShootingController shooting(owner->boardComputer(),{1,0,1});
            shooting.update(0.2f,targets,target,false);
            AssertThat(shooting.aimPoint(mount.get()).has_value(),IsTrue());
            auto direction = glm::normalize(*shooting.aimPoint(mount.get())-origin);
            const float firstAngle = glm::degrees(std::acos(glm::clamp(
                glm::dot(direction,owner->orientation()*mount->direction()),-1.0f,1.0f)));
            AssertThat(firstAngle,EqualsWithDelta(1.0f,0.005f));
            targets = {other->handle<WorldObject>()};
            shooting.update(0.2f,targets,other,false);
            AssertThat(shooting.aimPoint(mount.get()).has_value(),IsTrue());
            const auto next = glm::normalize(*shooting.aimPoint(mount.get())-origin);
            const float step = glm::degrees(std::acos(glm::clamp(glm::dot(direction,next),-1.0f,1.0f)));
            AssertThat(step,EqualsWithDelta(1.0f,0.005f));
            shooting.setSkill({1,1,1});
            other->physics().setSpeed(Speed(glm::vec3(-40,30,0),glm::vec3(0)));
            shooting.update(0.2f,targets,other,false);
            AssertThat(shooting.aimPoint(mount.get()).has_value(),IsTrue());
            HardpointAimHelper helper(mount.get(),other);
            AssertThat(helper.isHittable(),IsTrue());
            AssertThat(glm::distance(*shooting.aimPoint(mount.get()),helper.point()) < 0.001f,IsTrue());
            targets.clear();
            shooting.update(0.2f,targets,nullptr,false);
            AssertThat(shooting.aimPoint(mount.get()).has_value(),IsFalse());
        });

        it("keeps shooting skill and shooting randomness out of both flight controllers", []() {
            for (auto behaviour : {AiArchetype::Fighter,AiArchetype::Interceptor}) {
                World world(World::Mode::Server);
                auto* owner = buildTarget(world,"bolt",glm::vec3(0));
                auto* target = buildTarget(world,"bolt",glm::vec3(30,0,-250));
                target->info().setInvulnerable(true);
                world.god().spawn();
                FightTask task(owner->boardComputer(),{target->handle<WorldObject>()},behaviour,{1,1,1});
                advanceTasks(world,{&task},40);
                const auto before = owner->boardComputer()->engineState();
                AssertThat(glm::length(before.directional())+glm::length(before.angular()) > 0,IsTrue());
                owner->boardComputer()->seedRandom(7373);
                target->boardComputer()->seedRandom(7373);
                owner->components().update(0.5f);
                task.shooting().setSkill({0,0,0});
                task.update(1.0f/30);
                AssertThat(glm::distance(before.directional(),
                    owner->boardComputer()->engineState().directional()) < 0.001f,IsTrue());
                AssertThat(glm::distance(before.angular(),
                    owner->boardComputer()->engineState().angular()) < 0.001f,IsTrue());
                AssertThat(owner->boardComputer()->randomFloat(0,1),
                    Equals(target->boardComputer()->randomFloat(0,1)));
                world.god().spawn();
            }
        });

        it("calibrates accuracy with real pulse projectiles against stationary voxel and spherical targets", []() {
            for (const char* definition : {"bolt"}) {
                for (float accuracy : {0.0f,0.5f,1.0f}) {
                    World world(World::Mode::Server);
                    auto* owner = buildTarget(world,"bolt",glm::vec3(0));
                    auto* target = buildTarget(world,definition,glm::vec3(0,0,-300));
                    target->info().setInvulnerable(true);
                    for (const auto& mount : owner->components().hardpoints())
                        if (mount != owner->components().hardpoints().front()) mount->setWeapon(nullptr);
                    auto& factions = world.factionMatrix();
                    owner->character()->setFaction(factions.policeFaction());
                    target->character()->setFaction(factions.pirateFaction());
                    factions.getRelation(factions.policeFaction(),factions.pirateFaction()).setFriendliness(-100);
                    world.god().spawn();
                    std::vector<Handle<WorldObject>> targets{target->handle<WorldObject>()};
                    ShootingController shooting(owner->boardComputer(),{1,1,accuracy});
                    shooting.seed(8101);
                    const auto statistics = shooting.statistics();
                    const std::uint64_t samples = accuracy == 1 ? 200 : accuracy == 0 ? 2000 : 1000;
                    for (int tick = 0; tick < int(samples)*30 && statistics->shots < samples; ++tick) {
                        shooting.update(1.0f/30,targets,target);
                        world.update(1.0f/30);
                    }
                    AssertThat(statistics->shots,Equals(samples));
                    for (int tick = 0; tick < 60; ++tick) world.update(1.0f/30);
                    const double rate = double(statistics->hits)/statistics->shots;
                    std::cout << "AI_ACCURACY_REFERENCE target=" << definition <<
                        " accuracy=" << accuracy << " shots=" <<
                        statistics->shots << " hits=" << statistics->hits << " hit_rate=" << rate << std::endl;
                    if (accuracy == 1) {
                        // Perfect aim still carries the pulse repeater's small scatter cone.
                        AssertThat(rate >= 0.75,IsTrue());
                    } else if (accuracy == 0) {
                        AssertThat(std::abs(rate-0.1) < 0.02,IsTrue());
                    } else {
                        AssertThat(rate > 0.25 && rate < 0.8,IsTrue());
                    }
                }
            }
        });

        it("counts a scatter volley once even when several pellets hit its designated opponent", []() {
            World world(World::Mode::Server);
            auto* owner = buildTarget(world,"bolt",glm::vec3(0));
            auto* target = buildTarget(world,"bolt",glm::vec3(0,0,-100));
            target->info().setInvulnerable(true);
            for (const auto& mount : owner->components().hardpoints())
                mount->setWeapon(mount == owner->components().hardpoints().front() ?
                    std::shared_ptr<Weapon>(WeaponBuilder("scattercannon").build()) : nullptr);
            auto& factions = world.factionMatrix();
            owner->character()->setFaction(factions.policeFaction());
            target->character()->setFaction(factions.pirateFaction());
            factions.getRelation(factions.policeFaction(),factions.pirateFaction()).setFriendliness(-100);
            world.god().spawn();
            std::vector<Handle<WorldObject>> targets{target->handle<WorldObject>()};
            ShootingController shooting(owner->boardComputer(),{1,1,1});
            shooting.update(1.0f/30,targets,target);
            AssertThat(shooting.statistics()->shots,Equals(std::uint64_t(1)));
            for (int tick = 0; tick < 60; ++tick) world.update(1.0f/30);
            AssertThat(shooting.statistics()->hits,Equals(std::uint64_t(1)));
        });
    });
});
