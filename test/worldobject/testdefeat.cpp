#include <bandit/bandit.h>

#include <memory>
#include <vector>

#include "campaign/conquest/conquestloadout.h"
#include "combat/shipbuilder.h"
#include "equipment/engineslot.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/weaponbuilder.h"
#include "equipment/weapon.h"
#include "voxel/specialvoxels/crewvoxel.h"
#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/voxel.h"
#include "world/god.h"
#include "world/world.h"
#include "world/worldlogic.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"

using namespace bandit;

namespace {
    std::unique_ptr<Ship> build(World& world, const std::string& hull) {
        return combat::buildShip(world, conquest::stockLoadout(hull), hull, glm::vec3(0));
    }

    void kill(Ship& ship, CrewRole role) {
        ship.removeVoxel(ship.components().crewStations(role).front());
    }

    void destroy(Ship& ship, const std::vector<Voxel*>& voxels) {
        for (Voxel* voxel : std::vector<Voxel*>(voxels)) ship.removeVoxel(voxel);
    }

    bool moves(Ship& ship) {
        ship.components().setEngineState(EngineState(glm::vec3(0, 0, -1), glm::vec3(0, 1, 0)));
        const auto acceleration = ship.components().currentAcceleration();
        return glm::length(acceleration.directional()) > 0 || glm::length(acceleration.angular()) > 0;
    }
}

go_bandit([]() {
    describe("Crew stations and defeat", []() {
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

        it("beats a small ship with its captain", []() {
            World world(World::Mode::Server);
            for (const char* hull : {"bolt", "atlas"}) {
                const auto ship = build(world, hull);
                AssertThat(ship->defeat() == DefeatCause::None, IsTrue());
                AssertThat(moves(*ship), IsTrue());
                kill(*ship, CrewRole::Captain);
                AssertThat(ship->defeat() == DefeatCause::Captain, IsTrue());
            }
        });

        it("lets a battleship without its captain fire but not move", []() {
            World world(World::Mode::Server);
            const auto ship = build(world, "capital");
            AssertThat(moves(*ship), IsTrue());
            kill(*ship, CrewRole::Captain);
            AssertThat(glm::length(ship->components().currentAcceleration().directional()), Equals(0.0f));
            AssertThat(moves(*ship), IsFalse());
            AssertThat(ship->components().gunTargetLimit(), Equals(std::size_t(3)));
            AssertThat(ship->defeat() == DefeatCause::None, IsTrue());
        });

        it("beats any ship a player flies with its captain", []() {
            World world(World::Mode::Server);
            const auto ship = build(world, "capital");
            ship->setPlayerControlled(true);
            AssertThat(ship->defeat() == DefeatCause::None, IsTrue());
            kill(*ship, CrewRole::Captain);
            AssertThat(ship->defeat() == DefeatCause::Captain, IsTrue());
        });

        it("takes one target from a battleship per gunner and beats it with the last", []() {
            World world(World::Mode::Server);
            const auto ship = build(world, "capital");
            for (std::size_t left = 3; left-- > 0;) {
                AssertThat(ship->defeat() == DefeatCause::None, IsTrue());
                kill(*ship, CrewRole::Gunner);
                AssertThat(ship->components().gunTargetLimit(), Equals(left));
            }
            AssertThat(ship->defeat() == DefeatCause::Gunners, IsTrue());
        });

        it("stops regenerating without engineers and turns slowly without a navigator", []() {
            World world(World::Mode::Server);
            const auto ship = build(world, "capital");
            auto& components = ship->components();
            const auto shield = components.shieldSlots().front()->shield();
            const float shieldRate = shield->regeneration(), energyRate = components.weaponEnergyRegeneration();
            kill(*ship, CrewRole::Engineer);
            AssertThat(shield->regeneration(), EqualsWithDelta(0.5f * shieldRate, 0.001f * shieldRate));
            AssertThat(components.weaponEnergyRegeneration(), EqualsWithDelta(0.75f * energyRate, 0.001f * energyRate));
            kill(*ship, CrewRole::Engineer);
            AssertThat(shield->regeneration(), Equals(0.0f));
            AssertThat(components.weaponEnergyRegeneration(), EqualsWithDelta(0.5f * energyRate, 0.001f * energyRate));
            const float turn = components.enginePower().angular().y;
            kill(*ship, CrewRole::Navigator);
            AssertThat(components.enginePower().angular().y, EqualsWithDelta(0.6f * turn, 0.01f * turn));
            AssertThat(ship->defeat() == DefeatCause::None, IsTrue());
        });

        it("beats a ship without guns or energy, but not one without engines", []() {
            World world(World::Mode::Server);
            for (const char* hull : {"bolt", "capital"}) {
                auto ship = build(world, hull);
                std::vector<Voxel*> parts;
                for (const auto& mount : ship->components().hardpoints()) parts.push_back(mount->voxel());
                Voxel* last = parts.back();
                parts.pop_back();
                destroy(*ship, parts);
                AssertThat(ship->defeat() == DefeatCause::None, IsTrue());
                ship->removeVoxel(last);
                AssertThat(ship->defeat() == DefeatCause::Guns, IsTrue());

                ship = build(world, hull);
                destroy(*ship, ship->components().energyGenerators());
                AssertThat(ship->defeat() == DefeatCause::Energy, IsTrue());

                ship = build(world, hull);
                parts.clear();
                for (const auto& slot : ship->components().engineSlots()) parts.push_back(ship->voxel(slot->voxel()->cell()));
                destroy(*ship, parts);
                AssertThat(ship->defeat() == DefeatCause::None, IsTrue());
            }
        });

        it("beats a ship that lost 70% of its voxels", []() {
            World world(World::Mode::Server);
            const auto ship = build(world, "capital");
            const std::size_t total = ship->voxelCount();
            std::vector<Voxel*> plain;
            for (const auto& entry : ship->voxelMap())
                if (!dynamic_cast<SpecialVoxel*>(entry.second)) plain.push_back(entry.second);
            std::size_t lost = 0;
            for (; lost < total * 69 / 100; ++lost) ship->removeVoxel(plain[lost]);
            AssertThat(ship->defeat() == DefeatCause::None, IsTrue());
            for (; lost < total * 70 / 100 + 1; ++lost) ship->removeVoxel(plain[lost]);
            AssertThat(ship->defeat() == DefeatCause::Hull, IsTrue());
        });

        it("turns a beaten ship into a wreck, also when its guns broke off with a part", []() {
            World world(World::Mode::Server);
            auto* ship = new Ship(world);
            // The captain's half and the gun's half hang together by one voxel.
            for (int x = 0; x < 9; ++x) ship->addVoxel(new Voxel(glm::ivec3(x, 0, 0)));
            (new CrewVoxel(glm::ivec3(0, 1, 0), 0))->addToObject(ship);
            auto* mount = new HardpointVoxel(glm::ivec3(8, 1, 0), 0);
            mount->addToObject(ship);
            ship->components().hardpoints().front()->setMountable("pulselaser", true);
            ship->components().hardpoints().front()->setWeapon(
                std::shared_ptr<Weapon>(WeaponBuilder("pulselaser").build()));
            world.god().scheduleSpawn(ship);
            world.god().spawn();
            const auto id = world.entityId(ship).value();
            world.update(1.0f / 30.0f);
            AssertThat(world.worldObject(id) == ship, IsTrue());
            world.worldLogic().queueVoxelDestruction(ship, glm::ivec3(6, 0, 0));
            for (int tick = 0; tick < 30; ++tick) world.update(1.0f / 30.0f);
            AssertThat(world.worldObject(id) == nullptr, IsTrue());
            // The wreck and the part.
            AssertThat(world.worldObjects().size(), Equals(std::size_t(2)));
        });
    });
});
