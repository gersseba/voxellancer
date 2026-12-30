#include <algorithm>
#include <string>
#include <vector>

#include <bandit/bandit.h>

#include "campaign/conquest/conquesteconomy.h"
#include "equipment/hardpoint.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "ui/shipmodel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"

using namespace bandit;

go_bandit([]() {
    describe("ShipModel", []() {
        before_each([]() {
            PropertyManager::instance()->reset();
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/equipment").read();
            PropertyDirectory("data/worldobjects").read();
        });

        it("finds the weapon mounts of every campaign hull in fitting order", []() {
            for (std::uint8_t hull = 0; hull < conquest::HullCount; ++hull) {
                const auto& info = conquest::hullInfo(hull);
                const auto model = ShipModel::load(WorldObjectBuilder::clusterPath(info.key));
                AssertThat(model.mounts.size(), Equals(static_cast<std::size_t>(info.hardpoints)));

                World world;
                std::unique_ptr<Ship> ship(WorldObjectBuilder(info.key, world).buildShip());
                AssertThat(model.voxels.size(), Equals(static_cast<std::size_t>(ship->voxelCount())));
                for (const auto& mount : ship->components().hardpoints()) {
                    const auto cell = mount->voxel()->cell();
                    AssertThat(std::count(model.mounts.begin(), model.mounts.end(), cell), Equals(1));
                }
                for (std::size_t i = 1; i < model.mounts.size(); ++i)
                    AssertThat(model.mounts[i - 1].x <= model.mounts[i].x, IsTrue());
            }
        });

        it("reports unreadable files", []() {
            AssertThrows(std::exception, ShipModel::load("data/no-such-model.vxl"));
        });
    });
});
