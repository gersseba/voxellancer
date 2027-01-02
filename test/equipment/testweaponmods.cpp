#include <bandit/bandit.h>

#include <cmath>
#include <memory>

#include "equipment/gear.h"
#include "equipment/engineslot.h"
#include "equipment/hardpoint.h"
#include "equipment/rocketbay.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapon.h"
#include "equipment/weapons/bullet.h"
#include "equipment/weapons/rocket.h"
#include "geometry/speed.h"
#include "physics/physics.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/voxel.h"
#include "world/god.h"
#include "world/handler/mover.h"
#include "world/handler/splash.h"
#include "world/world.h"
#include "world/worldlogic.h"
#include "worldobject/ship.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

namespace bandit {

namespace {
    void loadData() {
        PropertyManager::instance()->load("data/config.ini");
        PropertyManager::instance()->load("data/voxels.ini", "voxels");
        for (const char* path : {"data/worldobjects", "data/equipment/engines", "data/equipment/projectiles",
                "data/equipment/weapons", "data/equipment/shields"})
            PropertyDirectory(path).read();
    }

    // A wall of 5000 HP voxels, 7 x 7 wide and facing +z at z = 20.
    WorldObject* wall(World& world, int depth = 1) {
        auto* target = new WorldObject();
        target->setWorld(world);
        for (int x = 7; x <= 13; ++x) for (int y = 7; y <= 13; ++y) for (int z = 21 - depth; z <= 20; ++z)
            target->addVoxel(new Voxel(glm::ivec3(x, y, z), 0x778899, 1, 5000));
        world.god().scheduleSpawn(target);
        world.god().spawn();
        return target;
    }

    void shoot(World& world, WorldObject& target, gear::Mod mod, float damage, float radius = 0, float flown = 0) {
        auto* bullet = WorldObjectBuilder("pulselaser_bullet", world).buildBullet();
        bullet->mod = mod;
        bullet->profile.range = 100;
        bullet->profile.normal = bullet->profile.armor = damage;
        bullet->profile.radius = radius;
        bullet->profile.isBlast = radius > 0;
        bullet->distanceTraveled = flown;
        bullet->transform().setPosition(target.transform().applyTo(glm::vec3(10, 10, 22)));
        bullet->physics().setSpeed(Speed(glm::vec3(0, 0, -50), glm::vec3(0)));
        world.god().scheduleSpawn(bullet);
        world.god().spawn();
        Mover(world).moveProfiledProjectiles(0.1f);
        world.god().remove();
    }

    float lost(WorldObject& target, glm::ivec3 cell) { return 5000.0f - target.voxel(cell)->hp(); }

    Ship* spawnShip(World& world, const char* hull, glm::vec3 position = glm::vec3(0)) {
        auto* ship = WorldObjectBuilder(hull, world).buildShip();
        ship->transform().setPosition(position);
        world.god().scheduleSpawn(ship);
        world.god().spawn();
        return ship;
    }
}

go_bandit([]() {
    describe("Weapon mods", []() {
        before_each([]() { loadData(); });

        it("scales the damage of Long Burn and Flash Burn with the distance, in opposite ways", []() {
            World world(World::Mode::Server);
            auto* target = wall(world);
            const glm::ivec3 cell(10, 10, 20);
            const auto hit = [&](gear::Mod mod, float flown) {
                const float before = lost(*target, cell);
                shoot(world, *target, mod, 100, 0, flown);
                return lost(*target, cell) - before;
            };
            AssertThat(hit(gear::Mod::None, 90), EqualsWithDelta(100.0f, 0.5f));
            AssertThat(hit(gear::Mod::LongBurn, 0) < 65.0f, IsTrue());
            AssertThat(hit(gear::Mod::LongBurn, 90) > 138.0f, IsTrue());
            AssertThat(hit(gear::Mod::FlashBurn, 0) > 145.0f, IsTrue());
            AssertThat(hit(gear::Mod::FlashBurn, 90) < 72.0f, IsTrue());
        });

        it("lets Painter guns hit every voxel harder that a splash marked, until the marks fade", []() {
            World world(World::Mode::Server);
            auto* target = wall(world);
            const glm::ivec3 centre(10, 10, 20), side(11, 10, 20), untouched(13, 13, 20);
            const float damage = 100 * splash::normalization(2, 360);
            shoot(world, *target, gear::Mod::Painter, damage, 2);
            const float first = lost(*target, centre), firstSide = lost(*target, side);
            AssertThat(first > 0.0f && firstSide > 0.0f, IsTrue());
            shoot(world, *target, gear::Mod::Painter, damage, 2);
            AssertThat(lost(*target, centre) - first, EqualsWithDelta(first * gear::PaintBonus, 1.0f));
            AssertThat(lost(*target, side) - firstSide, EqualsWithDelta(firstSide * gear::PaintBonus, 1.0f));
            auto& afflictions = world.worldLogic().afflictions();
            AssertThat(afflictions.painted(*target, centre), IsTrue());
            AssertThat(afflictions.painted(*target, untouched), IsFalse());
            // A gun without the mod gets nothing out of the marks.
            const float before = lost(*target, centre);
            shoot(world, *target, gear::Mod::None, damage, 2);
            AssertThat(lost(*target, centre) - before, EqualsWithDelta(first, 1.0f));
            afflictions.update(gear::PaintSeconds + 1);
            AssertThat(afflictions.painted(*target, centre), IsFalse());
        });

        it("eats at corroded voxels for a while and can destroy them", []() {
            World world(World::Mode::Server);
            auto* target = wall(world);
            const glm::ivec3 cell(10, 10, 20);
            shoot(world, *target, gear::Mod::Corrosive, 1000);
            AssertThat(lost(*target, cell), EqualsWithDelta(1000.0f, 1.0f));
            for (int i = 0; i < 60; ++i) world.update(0.05f);
            const float midway = lost(*target, cell);
            AssertThat(midway > 1200.0f && midway < 1599.0f, IsTrue());
            for (int i = 0; i < 100; ++i) world.update(0.05f);
            AssertThat(lost(*target, cell), EqualsWithDelta(1600.0f, 2.0f));
            shoot(world, *target, gear::Mod::Corrosive, 3000);
            for (int i = 0; i < 120; ++i) world.update(0.05f);
            AssertThat(target->voxel(cell) == nullptr, IsTrue());
        });

        it("fires from the shield with a Field Shunt when the reactor is empty", []() {
            World world(World::Mode::Server);
            auto* ship = spawnShip(world, "bolt");
            auto& components = ship->components();
            components.configureWeaponEnergy(100, 1, 0);
            AssertThat(components.shieldSlots().empty(), IsFalse());
            auto shield = components.shieldSlots().front()->shield();
            AssertThat(shield != nullptr, IsTrue());
            shield->refill();
            std::shared_ptr<Weapon> gun;
            for (const auto& mount : components.hardpoints()) if (!gun && mount->weapon()) gun = mount->weapon();
            AssertThat(gun != nullptr, IsTrue());
            gun->setEnergyCost(10);
            components.consumeWeaponEnergy(100);
            AssertThat(gun->canFire(), IsFalse());
            gun->setGear(1, gear::Mod::FieldShunt);
            AssertThat(gun->canFire(), IsTrue());
            const float before = shield->hp();
            gun->onFired();
            AssertThat(before - shield->hp(), EqualsWithDelta(10 * gear::ShuntShieldPerEnergy, 0.01f));
            gun->update(10);
            shield->setHP(0);
            AssertThat(gun->canFire(), IsFalse());
        });

        it("moves the blast of a Burrow Fuse into the hull", []() {
            World world(World::Mode::Server);
            auto* target = wall(world, 7);
            splash::Params blast;
            blast.hitCell = glm::ivec3(10, 10, 20);
            blast.point = target->voxel(blast.hitCell)->position();
            blast.direction = glm::vec3(0, 0, -1);
            splash::burrow(*target, blast, gear::BurrowDepth);
            AssertThat(blast.hitCell.z, Equals(16));
            // A thin hull: it stops at the last voxel instead of flying out on the other side.
            blast.hitCell = glm::ivec3(10, 10, 15);
            splash::burrow(*target, blast, gear::BurrowDepth);
            AssertThat(blast.hitCell.z, Equals(14));
        });

        // Fires one dart at a big ship and returns that ship some time later.
        const auto strike = [](World& world, gear::Mod mod, bool shielded, auto&& check) {
            auto* shooter = spawnShip(world, "bolt");
            auto* target = spawnShip(world, "bulwark", glm::vec3(0, 0, -160));
            if (!shielded) for (const auto& slot : target->components().shieldSlots()) slot->setShield(nullptr);
            else for (const auto& slot : target->components().shieldSlots()) if (slot->shield()) slot->shield()->refill();
            target->components().configureWeaponEnergy(1000, 0.001f, 0);
            shooter->components().rocketBay() = rockets::Bay(3, 10);
            shooter->components().rocketBay().setMod(mod);
            shooter->components().rocketBay().add(rockets::idOf("dart"), 1);
            AssertThat(shooter->components().launchRocket(target), IsTrue());
            bool scrambled = false;
            for (int tick = 0; tick < 60 * 4; ++tick) {
                world.update(1.0f / 60);
                scrambled = scrambled || target->components().enginesScrambled();
            }
            check(*target, scrambled);
        };
        const auto hullOf = [](Ship& ship) {
            float hp = 0;
            for (const auto& entry : ship.voxelMap()) hp += entry.second->hp();
            return hp;
        };
        const auto fullHull = [](Ship& ship) {
            float hp = 0;
            for (const auto& entry : ship.voxelMap()) hp += entry.second->maxHP();
            return hp;
        };

        it("drains energy with an Ion Warhead and leaves the hull alone", [&]() {
            World world(World::Mode::Server);
            strike(world, gear::Mod::IonWarhead, false, [&](Ship& target, bool scrambled) {
                const float drained = gear::disruption(rockets::type(rockets::idOf("dart")).damage * gear::rocketDamage(3));
                AssertThat(1000 - target.components().weaponEnergy(), EqualsWithDelta(drained, 2.0f));
                AssertThat(hullOf(target), EqualsWithDelta(fullHull(target), 0.1f));
                AssertThat(scrambled, IsFalse());
            });
        });

        it("cuts the engines with a Drive Scrambler for a moment and not twice in a row", [&]() {
            World world(World::Mode::Server);
            strike(world, gear::Mod::DriveScrambler, false, [&](Ship& target, bool scrambled) {
                auto& components = target.components();
                AssertThat(scrambled, IsTrue());
                AssertThat(components.weaponEnergy() > 999.0f, IsTrue());
                AssertThat(hullOf(target), EqualsWithDelta(fullHull(target), 0.1f));
                while (components.enginesScrambled()) components.update(0.1f);
                components.scrambleEngines(1000);
                AssertThat(components.enginesScrambled(), IsFalse());
                components.update(gear::ScrambleImmunity + 1);
                components.scrambleEngines(1000);
                AssertThat(components.enginesScrambled(), IsTrue());
                components.setEngineState(EngineState(glm::vec3(0, 0, -1), glm::vec3(0)));
                AssertThat(glm::length(components.engineState().directional()), Equals(0.0f));
            });
        });

        it("stops a Burrow Fuse rocket at a shield without hurting it", [&]() {
            World world(World::Mode::Server);
            strike(world, gear::Mod::BurrowFuse, true, [&](Ship& target, bool) {
                const auto shield = target.components().shieldSlots().front()->shield();
                AssertThat(shield->hp(), Equals(shield->maxHP()));
                AssertThat(hullOf(target), EqualsWithDelta(fullHull(target), 0.1f));
            });
        });

        it("finds the nearest module of the kind a seeker looks for", []() {
            World world(World::Mode::Server);
            auto* ship = spawnShip(world, "bulwark");
            auto& components = ship->components();
            const glm::vec3 from(0, 0, 200);
            const auto isGun = [&](glm::ivec3 cell) {
                for (const auto& mount : components.hardpoints()) if (mount->voxel()->cell() == cell) return true;
                return false;
            };
            const auto isDrive = [&](glm::ivec3 cell) {
                for (const auto& slot : components.engineSlots()) if (slot->voxel()->cell() == cell) return true;
                return false;
            };
            const auto gun = components.nearestModule(gear::Mod::GunSeeker, from);
            const auto drive = components.nearestModule(gear::Mod::DriveSeeker, from);
            AssertThat(gun && isGun(*gun), IsTrue());
            AssertThat(drive && isDrive(*drive), IsTrue());
            AssertThat(components.nearestModule(gear::Mod::ReactorSeeker, from).has_value(),
                Equals(!components.energyGenerators().empty()));
            AssertThat(components.nearestModule(gear::Mod::ShieldSeeker, from).has_value(),
                Equals(!components.shieldGenerators().empty()));
            AssertThat(components.nearestModule(gear::Mod::None, from).has_value(), IsFalse());
        });
    });
});
}
