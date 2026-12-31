#include <bandit/bandit.h>

#include "equipment/gear.h"
#include "equipment/rocketbay.h"
#include "equipment/rockettuning.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapons/bullet.h"
#include "property/property.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "voxel/voxel.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/worldobject.h"
#include "equipment/weapons/rocket.h"
#include "physics/physics.h"
#include "geometry/speed.h"

namespace bandit {
go_bandit([]() {
    describe("Rocket warhead", []() {
        // Hull HP lost by a slab of 50 HP voxels hit by a rocket of the given warhead and speed.
        const auto hullLost = [](float warhead, float speed) {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment/engines").read();
            PropertyDirectory("data/equipment/projectiles").read();
            World world(World::Mode::Server);
            auto* target = new WorldObject();
            target->setWorld(world);
            std::vector<Voxel*> voxels;
            for (int x = 8; x <= 12; ++x) for (int y = 8; y <= 12; ++y) for (int z = 14; z <= 20; ++z) {
                voxels.push_back(new Voxel(glm::ivec3(x, y, z), 0x778899, 1, 50));
                target->addVoxel(voxels.back());
            }
            world.god().scheduleSpawn(target);
            world.god().spawn();
            auto* rocket = WorldObjectBuilder("rocket_dart", world).buildRocket();
            rocket->setWarheadDamage(warhead);
            rocket->setSplashRadius(1.0f);
            rocket->transform().setPosition(glm::vec3(10, 10, 40));
            rocket->physics().setSpeed(Speed(glm::vec3(0, 0, -speed), glm::vec3(0)));
            world.god().scheduleSpawn(rocket);
            for (int i = 0; i < 40; ++i) world.update(0.02f);
            float lost = 0;
            for (const auto& entry : target->voxelMap()) lost += 50.0f - entry.second->hp();
            const float intact = 5 * 5 * 7 * 50.0f;
            float remaining = 0;
            for (const auto& entry : target->voxelMap()) remaining += entry.second->hp();
            World::reset(false);
            return intact - remaining;
        };

        it("deals its fixed damage whatever its speed", [&]() {
            const float slow = hullLost(650, 100), fast = hullLost(650, 300);
            AssertThat(slow > 0.0f, IsTrue());
            AssertThat(fast, EqualsWithDelta(slow, slow * 0.1f));
            AssertThat(hullLost(1300, 180) > 1.5f * slow, IsTrue());
        });

        it("shares the warhead of a split rocket over its children", []() {
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/shields").read();
            for (const char* key : {"hydra", "torpedo"}) {
                World world(World::Mode::Server);
                auto* shooter = WorldObjectBuilder("bolt", world).buildShip();
                auto* target = WorldObjectBuilder("bulwark", world).buildShip();
                target->transform().setPosition(glm::vec3(0, 0, -160));
                for (const auto& slot : target->components().shieldSlots()) slot->setShield(nullptr);
                world.god().scheduleSpawn(shooter);
                world.god().scheduleSpawn(target);
                world.god().spawn();
                const auto hull = [target]() {
                    float hp = 0;
                    for (const auto& entry : target->voxelMap()) hp += entry.second->hp();
                    return hp;
                };
                const float before = hull();
                const auto id = rockets::idOf(key);
                auto& components = shooter->components();
                components.rocketBay() = rockets::Bay(rockets::MaxTier, 10);
                components.rocketBay().add(id, 1);
                AssertThat(components.launchRocket(target), IsTrue());
                const int children = Property<int>(rockets::type(id).projectile + ".special.childrenCount");
                float shared = 0;
                for (int tick = 0; tick < 60 * 6; ++tick) {
                    world.update(1.0f / 60);
                    if (shared > 0) continue;
                    int count = 0;
                    float total = 0;
                    for (auto* object : world.worldObjects()) {
                        auto* bullet = dynamic_cast<Bullet*>(object);
                        if (!bullet && object->objectType() != WorldObjectType::Rocket) continue;
                        ++count;
                        total += bullet ? bullet->profile.normal : object->warheadDamage();
                    }
                    if (count == children) shared = total;
                }
                const float warhead = rockets::type(id).damage * gear::rocketDamage(rockets::MaxTier);
                AssertThat(shared, EqualsWithDelta(warhead, warhead * 0.001f));
                AssertThat(hull() < before - 500.0f, IsTrue());
            }
        });

        it("tunes and resets the catalog", []() {
            const auto id = rockets::idOf("dart");
            auto tuned = rockets::defaults(id);
            tuned.damage *= 2;
            rockets::tune(id, tuned);
            AssertThat(rockets::type(id).damage, Equals(tuned.damage));
            rockets::resetTuning();
            AssertThat(rockets::type(id).damage, Equals(rockets::defaults(id).damage));
        });
    });

    describe("Rocket bay", []() {
        it("fires in inventory order and skips rockets above the launcher Mk", []() {
            rockets::Bay bay(2, 20);
            bay.add(rockets::idOf("seeker"), 2);    // tier III, not fired by a Mk II launcher
            bay.add(rockets::idOf("dart"), 2);
            bay.add(rockets::idOf("stinger"), 1);
            AssertThat(rockets::type(bay.launch()).key, Equals(std::string("dart")));
            bay.update(10);
            AssertThat(rockets::type(bay.launch()).key, Equals(std::string("dart")));
            bay.update(10);
            AssertThat(rockets::type(bay.launch()).key, Equals(std::string("stinger")));
            bay.update(10);
            AssertThat(bay.launch(), Equals(rockets::TypeCount));
            AssertThat(bay.total(), Equals(2u));
        });

        it("respects capacity by rocket size and the reorder", []() {
            rockets::Bay bay(4, 6);
            AssertThat(bay.add(rockets::idOf("torpedo"), 3), Equals(1u));
            AssertThat(bay.add(rockets::idOf("dart"), 5), Equals(1u));
            AssertThat(bay.used(), Equals(6u));
            AssertThat(bay.move(0, 1), IsTrue());
            AssertThat(bay.launch(), Equals(rockets::idOf("dart")));
            AssertThat(bay.move(0, -1), IsFalse());
        });

        it("applies the launcher cooldown scale and blocks launches until ready", []() {
            rockets::Bay bay(5, 10);
            bay.add(rockets::idOf("barrage"), 3);
            bay.launch();
            AssertThat(bay.launch(), Equals(rockets::TypeCount));
            AssertThat(bay.cooldownLength(), EqualsWithDelta(0.2f * 0.7f, 0.001f));
            bay.update(0.2f);
            AssertThat(bay.launch(), Equals(rockets::idOf("barrage")));
        });

        it("gives every launcher the same capacity", []() {
            AssertThat(rockets::capacity("Fighter", 1), Equals(50u));
            AssertThat(rockets::capacity("Battleship", 5), Equals(50u));
            AssertThat(rockets::capacity("Freighter", 1), Equals(50u));
        });

        it("lets the AI judge homing range, cone and accuracy", []() {
            const auto& dart = rockets::type(rockets::idOf("dart"));
            const auto& torpedo = rockets::type(rockets::idOf("torpedo"));
            const auto& barrage = rockets::type(rockets::idOf("barrage"));
            rockets::Situation s;
            s.distance = 300; s.angle = 10; s.targetRadius = 5;
            AssertThat(rockets::worthFiring(dart, s, 1.0f, 1.0f), IsTrue());
            s.angle = 40;
            AssertThat(rockets::worthFiring(dart, s, 1.0f, 0.0f), IsFalse());
            s.angle = 28;   // a poor shot misjudges the angle
            AssertThat(rockets::worthFiring(dart, s, 1.0f, 0.0f), IsTrue());
            AssertThat(rockets::worthFiring(dart, s, 0.0f, -1.0f), IsTrue());
            AssertThat(rockets::worthFiring(dart, s, 0.0f, 1.0f), IsFalse());
            s.angle = 5;
            AssertThat(rockets::worthFiring(torpedo, s, 1.0f, 0.0f), IsFalse());   // small target
            s.targetRadius = 20;
            AssertThat(rockets::worthFiring(torpedo, s, 1.0f, 0.0f), IsTrue());
            s.distance = 480;
            AssertThat(rockets::worthFiring(barrage, s, 1.0f, 0.0f), IsFalse());   // unguided: too far
            s.allyInBlast = true;
            AssertThat(rockets::worthFiring(dart, s, 1.0f, 0.0f), IsFalse());
        });
    });
});
}
