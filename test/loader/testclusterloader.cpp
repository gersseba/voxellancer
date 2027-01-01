#include <bandit/bandit.h>
#include <filesystem>
#include <memory>
#include <set>
#include <stdexcept>
#include <tuple>

#include "campaign/conquest/conquestbase.h"
#include "campaign/conquest/conquesteconomy.h"
#include "resource/clusterloader.h"
#include "resource/colorcoder.h"
#include "campaign/conquest/conquestcrew.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "resource/shiparchetype.h"
#include "resource/worldobjectbuilder.h"
#include "equipment/engine.h"
#include "equipment/engineslot.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapon.h"
#include "voxel/voxelcluster.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"

using namespace bandit;

go_bandit([]() {
    describe("ClusterLoader", []() {
        PropertyManager::instance()->reset();
        PropertyManager::instance()->load("data/config.ini");
        PropertyManager::instance()->load("data/voxels.ini", "voxels");

        it("rejects untyped and unknown model files instead of losing their modules", []() {
            std::vector<Voxel*> voxels;
            AssertThrows(std::runtime_error, ClusterLoader().load("test/loader/loadertest.csv", &voxels));
            AssertThrows(std::runtime_error, ClusterLoader().load("test/loader/testclusterloader.cpp", &voxels));
            AssertThat(voxels.empty(), IsTrue());
        });

        it("loads typed csv voxels with explicit type, group and visual color", [&]() {
            std::vector<Voxel*> voxels;
            ClusterLoader().load("test/loader/typedtest.csv", &voxels);
            AssertThat(voxels.size(), Equals(2u));

            ColorCoder coder;
            std::unique_ptr<Voxel> hull(coder.newCodedVoxel(*voxels[0]));
            AssertThat(dynamic_cast<SpecialVoxel*>(hull.get()) == nullptr, IsTrue());
            AssertThat(hull->visuals().color(), Equals(0x000D33u));

            std::unique_ptr<Voxel> mount(coder.newCodedVoxel(*voxels[1]));
            auto* hardpoint = dynamic_cast<HardpointVoxel*>(mount.get());
            AssertThat(hardpoint != nullptr, IsTrue());
            AssertThat(hardpoint->group(), Equals(3));
            AssertThat(hardpoint->Voxel::visuals().color(), Equals(0xAABBCCu));

            // A colour that used to mean "hardpoint" is just paint now.
            std::unique_ptr<Voxel> paint(coder.newCodedVoxel(Voxel(glm::ivec3(0), 0x000D02)));
            AssertThat(dynamic_cast<SpecialVoxel*>(paint.get()) == nullptr, IsTrue());
            AssertThat(paint->visuals().color(), Equals(0x000D02u));
            for (Voxel* voxel : voxels) delete voxel;
        });

        it("loads the run-length .vxl format identically to the typed csv", []() {
            std::vector<Voxel*> csv, packed;
            ClusterLoader().load("test/loader/typedtest.csv", &csv);
            ClusterLoader().load("test/loader/typedtest.vxl", &packed);
            AssertThat(packed.size(), Equals(csv.size()));
            for (size_t i = 0; i < csv.size(); ++i) {
                AssertThat(packed[i]->cell() == csv[i]->cell(), IsTrue());
                AssertThat(packed[i]->visuals().color(), Equals(csv[i]->visuals().color()));
                const auto* a = dynamic_cast<TypedVoxel*>(csv[i]);
                const auto* b = dynamic_cast<TypedVoxel*>(packed[i]);
                AssertThat(a != nullptr && b != nullptr, IsTrue());
                AssertThat(b->type(), Equals(a->type()));
                AssertThat(b->group(), Equals(a->group()));
            }
            for (Voxel* voxel : csv) delete voxel;
            for (Voxel* voxel : packed) delete voxel;
        });

        it("loads the layout of every conquest base", []() {
            using conquest::BaseType;
            for (const BaseType type : {BaseType::Hub, BaseType::Yard, BaseType::Military, BaseType::Outpost}) {
                std::vector<Voxel*> voxels;
                ClusterLoader().load(std::string("data/voxelcluster/bases/") + conquest::baseLayoutKey(type) + ".vxl", &voxels);
                AssertThat(voxels.empty(), IsFalse());
                for (Voxel* voxel : voxels) delete voxel;
            }
        });

        it("loads the voxel model of every projectile", []() {
            PropertyManager::instance()->reset();
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/equipment/projectiles").read();
            for (const auto& entry : std::filesystem::directory_iterator("data/equipment/projectiles")) {
                if (entry.path().extension() != ".ini") continue;
                std::vector<Voxel*> voxels;
                ClusterLoader().load(WorldObjectBuilder::clusterPath(entry.path().stem().string()), &voxels);
                AssertThat(voxels.empty(), IsFalse());
                for (Voxel* voxel : voxels) delete voxel;
            }
        });

        it("builds every Confederation, Alliance and Outlaws ship with a full default loadout", []() {
            PropertyManager::instance()->reset();
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment/engines").read();
            PropertyDirectory("data/equipment/shields").read();
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/projectiles").read();

            for (std::size_t hull = 0; hull < conquest::hullCount(); ++hull) {
                const std::string name = conquest::hullInfo(static_cast<std::uint8_t>(hull)).key;
                World world(World::Mode::Server);
                std::unique_ptr<Ship> ship(WorldObjectBuilder(name, world).buildShip());
                AssertThat(ship->cockpitVoxels().empty(), IsFalse());
                const auto crew = conquest::crewRequired(conquest::hullInfo(static_cast<std::uint8_t>(hull)).archetype);
                for (std::size_t role = 0; role < CrewRoleCount; ++role)
                    AssertThat(ship->components().crewPosts(static_cast<CrewRole>(role)), Equals(std::size_t(crew[role])));
                AssertThat(ship->components().shieldGenerators().size() >= 3, IsTrue());
                AssertThat(ship->components().hardpoints().empty(), IsFalse());
                for (const auto& slot : ship->components().hardpoints()) AssertThat(slot->weapon() != nullptr, IsTrue());
                AssertThat(ship->components().engineSlots().empty(), IsFalse());
                for (const auto& slot : ship->components().engineSlots()) AssertThat(slot->engine() != nullptr, IsTrue());
                AssertThat(ship->components().shieldSlots().front()->shield() != nullptr, IsTrue());
            }
        });

        it("gives every ship folder a known archetype", []() {
            PropertyManager::instance()->reset();
            PropertyDirectory("data/worldobjects").read();

            for (const auto& folder : std::filesystem::directory_iterator("data/worldobjects/ships")) {
                const std::string name = folder.path().filename().string();
                AssertThat(shiparchetype::valid(WorldObjectBuilder::archetype(name)), IsTrue());
            }
        });
    });
});


