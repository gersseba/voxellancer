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
#include "resource/worldobjectbuilder.h"
#include "ui/hud/combatcontacts.h"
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

        it("places generators and guns of the target like a networked game", [&]() {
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
            AssertThat(count(Kind::EnergyGenerator), Equals(enemy->components().energyGenerators().size()));
            const auto snapshot = localCombatContacts(world)->hostiles[0].snapshot;
            for (const auto& slot : details->content->equipment) {
                if (slot.kind != Kind::Weapon) continue;
                const auto expected = enemy->transform().applyTo(glm::vec3(slot.cell));
                AssertThat(glm::distance(details->cellPosition(snapshot, slot.cell), expected) < 1e-3f, IsTrue());
            }
        });

        it("leads a moving target like the guns do, with tuned guns too", [&]() {
            auto& world = *World::instance();
            enemy->physics().setSpeed(Speed({8, 0, 0}, {0, 0, 0}));
            const auto lead = [&]() {
                const auto contacts = localCombatContacts(world);
                return combatLeadPoint(localCombatGuns(*own), contacts->own.snapshot,
                    contacts->hostiles[0].snapshot,
                    *localCombatShipDetails(world, contacts->hostiles[0].snapshot.id));
            };
            const auto expected = [&]() {
                for (const auto& mount : own->components().hardpoints()) {
                    if (!mount->weapon()) continue;
                    HardpointAimHelper helper(mount.get(), enemy, true, true);
                    if (helper.isHittable() && mount->inFieldOfAim(helper.point()))
                        return std::optional<glm::vec3>(helper.point());
                }
                return std::optional<glm::vec3>();
            };
            const auto before = lead();
            AssertThat(before.has_value(), IsTrue());
            AssertThat(before->x > enemy->position().x + 0.1f, IsTrue());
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
