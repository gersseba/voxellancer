#include <algorithm>

#include <bandit/bandit.h>

#include "ai/character.h"
#include "equipment/hardpoint.h"
#include "equipment/weapons/gun.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "physics/physics.h"
#include "player.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "equipment/weapons/bullet.h"
#include "resource/worldobjectbuilder.h"
#include "ui/hud/combatcontacts.h"
#include "ui/hud/leadaim.h"
#include "utils/aimer.h"
#include "voxel/voxel.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/helper/hardpointaimhelper.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"

using namespace bandit;

namespace {
    Ship* spawn(const glm::vec3& position, Faction& faction) {
        auto& world = *World::instance();
        auto* ship = WorldObjectBuilder("lance", world).buildShip();
        ship->transform().setPosition(position);
        ship->character()->setFaction(faction);
        world.god().scheduleSpawn(ship);
        world.god().spawn();
        return ship;
    }
}

go_bandit([]() {
    describe("Combat contacts of a local world", []() {
        Ship* own;
        Ship* enemy;

        before_each([&]() {
            World::reset(false);
            PropertyManager::instance()->reset();
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment").read();
            auto& factions = World::instance()->factionMatrix();
            factions.getRelationToPlayer(factions.pirateFaction()).setFriendliness(-100);
            own = spawn({0, 0, 30}, factions.playerFaction());
            enemy = spawn({0, 0, -100}, factions.pirateFaction());
            spawn({50, 0, 0}, factions.playerFaction());
            World::instance()->player().setShip(own);
        });

        after_each([]() { World::reset(false); });

        it("lists only enemies, under the name of their ship type", [&]() {
            auto& world = *World::instance();
            const auto contacts = localCombatContacts(world);
            AssertThat(contacts.has_value(), IsTrue());
            AssertThat(contacts->own.snapshot.id == *world.entityId(own), IsTrue());
            AssertThat(contacts->hostiles.size(), Equals(1u));
            AssertThat(contacts->hostiles[0].snapshot.id == *world.entityId(enemy), IsTrue());
            AssertThat(contacts->hostiles[0].snapshot.hostile, IsTrue());
            AssertThat(contacts->hostiles[0].snapshot.hullFraction, EqualsWithDelta(1.0f, 1e-5f));
            AssertThat(combatContactName(contacts->hostiles[0].definitionKey), Equals(std::string("LANCE")));
            AssertThat(combatContactName(""), Equals(std::string("ENEMY")));
        });

        it("has nothing to show without a player ship", [&]() {
            auto& world = *World::instance();
            world.god().scheduleRemoval(own);
            world.god().remove();
            AssertThat(localCombatContacts(world).has_value(), IsFalse());
        });

        it("places the guns of the target like a networked game", [&]() {
            using Kind = voxellancer::protocol::EquipmentSlotKind;
            auto& world = *World::instance();
            const auto details = localCombatShipDetails(world, *world.entityId(enemy));
            AssertThat(details.has_value(), IsTrue());
            AssertThat(details->content->voxels.size(), Equals(enemy->voxelMap().size()));
            const auto count = [&](Kind kind) {
                return static_cast<std::size_t>(std::count_if(details->content->equipment.begin(),
                    details->content->equipment.end(), [&](const auto& slot) { return slot.kind == kind; }));
            };
            AssertThat(count(Kind::Weapon), Equals(enemy->components().hardpoints().size()));
            const auto snapshot = localCombatContacts(world)->hostiles[0].snapshot;
            for (const auto& slot : details->content->equipment) {
                if (slot.kind != Kind::Weapon) continue;
                const auto expected = enemy->transform().applyTo(glm::vec3(slot.cell));
                AssertThat(glm::distance(details->cellPosition(snapshot, slot.cell), expected) < 1e-3f, IsTrue());
            }
        });

        it("leads the enemy under the crosshair past bullets in flight, but not past other objects", [&]() {
            auto& world = *World::instance();
            const auto id = *world.entityId(enemy);
            const glm::vec3 eye(0, 0, 60);
            const glm::vec3 cell = enemy->transform().applyTo(glm::vec3(enemy->voxelMap().begin()->first));
            const Ray ray = Ray::fromTo(eye, cell);
            Aimer aimer(own);
            const LeadAim lead{id, enemy->voxelMap().begin()->first};
            const auto between = [&](WorldObject* object) {
                object->transform().setPosition(glm::mix(eye, cell, 0.7f));
                world.god().scheduleSpawn(object);
                world.god().spawn();
            };
            AssertThat(aimer.aim(ray).hitVoxel, IsTrue());
            AssertThat(aimer.aim(ray).object, Equals(id));
            AssertThat(lead.goesBefore(aimer.aim(ray)), IsTrue());
            between(WorldObjectBuilder("pulselaser_bullet", world).buildBullet());
            AssertThat(aimer.aim(ray).object, Equals(id));
            auto* rock = new WorldObject();
            rock->addVoxel(new Voxel(glm::ivec3(0), 0xffffff, 1, 100));
            between(rock);
            AssertThat(aimer.aim(ray).hitVoxel, IsTrue());
            AssertThat(aimer.aim(ray).object == id, IsFalse());
            AssertThat(lead.goesBefore(aimer.aim(ray)), IsFalse());
            AssertThat((LeadAim{id, {}, true}.goesBefore(aimer.aim(ray))), IsTrue());
        });

        it("leads a moving target like the guns do, with tuned guns too", [&]() {
            auto& world = *World::instance();
            enemy->physics().setSpeed(Speed({8, 0, 0}, {0, 0.5f, 0}));
            const glm::ivec3 cell = enemy->voxelMap().begin()->first;
            const auto lead = [&]() -> std::optional<glm::vec3> {
                const auto contacts = localCombatContacts(world);
                const auto& target = contacts->hostiles[0].snapshot;
                const auto hit = combatLead(localCombatGuns(*own), contacts->own.snapshot, target,
                    enemy->transform().applyTo(glm::vec3(cell)) - target.position);
                return hit ? std::optional<glm::vec3>(hit->point) : std::nullopt;
            };
            const auto expected = [&]() {
                for (const auto& mount : own->components().hardpoints()) {
                    if (!mount->weapon()) continue;
                    HardpointAimHelper helper(mount.get(), enemy, true, true, cell);
                    if (helper.isHittable() && mount->inFieldOfAim(helper.point()))
                        return std::optional<glm::vec3>(helper.point());
                }
                return std::optional<glm::vec3>();
            };
            const auto before = lead();
            AssertThat(before.has_value(), IsTrue());
            AssertThat(before->x > enemy->transform().applyTo(glm::vec3(cell)).x + 0.1f, IsTrue());
            AssertThat(glm::distance(*before, *expected()) < 1e-2f, IsTrue());
            for (const auto& mount : own->components().hardpoints()) {
                if (auto* gun = dynamic_cast<Gun*>(mount->weapon().get())) gun->setBulletSpeed(gun->bulletSpeed() * 2);
            }
            const auto after = lead();
            AssertThat(after.has_value(), IsTrue());
            AssertThat(after->x < before->x - 0.05f, IsTrue());
            AssertThat(glm::distance(*after, *expected()) < 1e-2f, IsTrue());
        });
    });
});
