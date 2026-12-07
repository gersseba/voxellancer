#include <bandit/bandit.h>
#include <memory>
#include <set>
#include <tuple>

#include "resource/clusterloader.h"
#include "resource/colorcoder.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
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

        it("loads simple csv", [&]() {

            std::vector<Voxel*> *vcsv = new std::vector<Voxel*>();
            ClusterLoader *l = new ClusterLoader();

            l->load("test/loader/loadertest.csv", vcsv);
            AssertThat(vcsv->size(), Equals(1));

//            vcsv->removeVoxel(cvec3(0, 0, 0));
//            AssertThat(vcsv->voxelMap().size(), Equals(0));
        });
        it("loads simple zox", [&]() {

            std::vector<Voxel*> *vzox = new std::vector<Voxel*>();
            ClusterLoader *l = new ClusterLoader();

            l->load("test/loader/loadertest.zox", vzox);
            AssertThat(vzox->size(), Equals(1));


//            vzox->removeVoxel(cvec3(0, 0, 0));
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

            std::unique_ptr<Voxel> legacy(coder.newCodedVoxel(Voxel(glm::ivec3(0), 0x000D02)));
            auto* legacyHardpoint = dynamic_cast<HardpointVoxel*>(legacy.get());
            AssertThat(legacyHardpoint != nullptr, IsTrue());
            AssertThat(legacyHardpoint->group(), Equals(2));
            AssertThat(legacyHardpoint->Voxel::visuals().color(), Equals(0xFFFF00u));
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

        it("builds original ship proposals with the reference module loadouts", []() {
            PropertyManager::instance()->reset();
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment/engines").read();
            PropertyDirectory("data/equipment/shields").read();
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/projectiles").read();

            const auto weapons = [](Ship& ship) {
                std::multiset<std::tuple<int, std::string, float, float, float, float>> result;
                for (const auto& slot : ship.components().hardpoints()) {
                    AssertThat(slot->weapon() != nullptr, IsTrue());
                    const auto& direction = slot->direction();
                    result.emplace(slot->group(), slot->weapon()->equipmentKey(),
                        slot->fieldOfAim(), direction.x, direction.y, direction.z);
                }
                return result;
            };
            const auto engines = [](Ship& ship) {
                std::multiset<std::pair<int, std::string>> result;
                for (const auto& slot : ship.components().engineSlots()) {
                    AssertThat(slot->engine() != nullptr, IsTrue());
                    result.emplace(slot->group(), slot->engine()->equipmentKey());
                }
                return result;
            };
            for (const auto& pair : {
                    std::make_pair("normandy", "lumen"), std::make_pair("bc304", "bastion"),
                    std::make_pair("f301", "kestrel"), std::make_pair("f302", "mistral")}) {
                World world(World::Mode::Server);
                std::unique_ptr<Ship> reference(WorldObjectBuilder(pair.first, world).buildShip());
                std::unique_ptr<Ship> proposal(WorldObjectBuilder(pair.second, world).buildShip());
                AssertThat(proposal->voxelCount(), Equals(reference->voxelCount()));
                AssertThat(proposal->cockpitVoxels().size(), Equals(reference->cockpitVoxels().size()));
                AssertThat(proposal->crucialVoxel() != nullptr, IsTrue());
                AssertThat(proposal->components().shieldGenerators().size(),
                    Equals(reference->components().shieldGenerators().size()));
                AssertThat(weapons(*proposal) == weapons(*reference), IsTrue());
                AssertThat(engines(*proposal) == engines(*reference), IsTrue());
                AssertThat(proposal->components().shieldSlots().size(),
                    Equals(reference->components().shieldSlots().size()));
                const auto& shield = proposal->components().shieldSlots().front()->shield();
                const auto& referenceShield = reference->components().shieldSlots().front()->shield();
                AssertThat(shield != nullptr, IsTrue());
                AssertThat(shield->equipmentKey(), Equals(referenceShield->equipmentKey()));
                AssertThat(shield->maxHP(), Equals(referenceShield->maxHP()));
            }
        it("builds every Confederation ship with a full default loadout", []() {
            PropertyManager::instance()->reset();
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment/engines").read();
            PropertyDirectory("data/equipment/shields").read();
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/projectiles").read();

            for (const char* name : {"confswift", "conflance", "confguardian", "confshuttle", "confwarden",
                    "confatlas", "confhelio", "confsentinel", "conframpart", "confcapital"}) {
                World world(World::Mode::Server);
                std::unique_ptr<Ship> ship(WorldObjectBuilder(name, world).buildShip());
                AssertThat(ship->cockpitVoxels().empty(), IsFalse());
                AssertThat(ship->crucialVoxel() != nullptr, IsTrue());
                AssertThat(ship->components().shieldGenerators().size() >= 3, IsTrue());
                AssertThat(ship->components().hardpoints().empty(), IsFalse());
                for (const auto& slot : ship->components().hardpoints()) AssertThat(slot->weapon() != nullptr, IsTrue());
                AssertThat(ship->components().engineSlots().empty(), IsFalse());
                for (const auto& slot : ship->components().engineSlots()) AssertThat(slot->engine() != nullptr, IsTrue());
                AssertThat(ship->components().shieldSlots().front()->shield() != nullptr, IsTrue());
            }
        });

//            AssertThat(vzox->voxelMap().size(), Equals(0));
        });
    });
});


