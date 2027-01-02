#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <bandit/bandit.h>

#include "campaign/conquest/conquesteconomy.h"
#include "equipment/hardpoint.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "ui/hud/combathud.h"
#include "ui/shipmodel.h"
#include "ui/shippreview.h"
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
            for (std::uint8_t hull = 0; hull < conquest::hullCount(); ++hull) {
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

        it("names the crew a ship has lost", []() {
            const auto model = ShipModel::load(WorldObjectBuilder::clusterPath("capital"));
            std::vector<voxellancer::protocol::EntityVoxelState> states;
            bool gunner = false;
            for (const auto& voxel : model.voxels) states.push_back({voxel.cell});
            AssertThat(CombatHud::crewLosses(model, states), Equals(std::string()));
            states.clear();
            for (const auto& voxel : model.voxels) {
                const bool crew = voxel.part == ShipModel::Part::Crew;
                if (crew && voxel.role == CrewRole::Captain) continue;
                if (crew && voxel.role == CrewRole::Gunner && !gunner) {
                    gunner = true;
                    continue;
                }
                states.push_back({voxel.cell});
            }
            AssertThat(CombatHud::crewLosses(model, states), Equals(std::string("LOST: CAPTAIN  GUNNER 2/3")));
            // Stations nobody was sent to are no losses.
            std::uint32_t empty = 0;
            for (const auto& voxel : model.voxels)
                if (voxel.part == ShipModel::Part::Crew && std::none_of(states.begin(), states.end(),
                    [&](const auto& state) { return state.cell == voxel.cell; })) empty |= 1u << voxel.station;
            AssertThat(CombatHud::crewLosses(model, states, empty), Equals(std::string()));
        });

        it("places cells on the screen where the preview draws them", []() {
            ShipView view;
            view.area = {0.2f, 0.4f, 0.3f, 0.2f};
            view.center = glm::vec3(4, 5, 6);
            view.radius = 10;
            view.orientation = ShipView::turned(0, 0);
            const auto middle = view.project(view.center);
            AssertThat(middle.x, EqualsWithDelta(0.35f, 1e-4f));
            AssertThat(middle.y, EqualsWithDelta(0.5f, 1e-4f));
            // Up is up, starboard is right, and equal steps look equally long on the screen.
            const auto up = view.project(view.center + glm::vec3(0, 3, 0)) - middle;
            const auto right = view.project(view.center + glm::vec3(3, 0, 0)) - middle;
            AssertThat(up.y < 0 && right.x > 0, IsTrue());
            AssertThat(right.x * view.aspect, EqualsWithDelta(-up.y, 1e-4f));
            // Tipped towards the viewer, the near end of a deck is lower than the far end.
            view.orientation = ShipView::turned(0, 0.55f);
            AssertThat(view.project(view.center + glm::vec3(0, 0, 5)).y >
                view.project(view.center - glm::vec3(0, 0, 5)).y, IsTrue());
        });

        it("keeps the whole model inside wide and narrow areas", []() {
            for (const glm::vec4 area : {glm::vec4(0, 0, 1, 0.2f), glm::vec4(0.1f, 0.1f, 0.1f, 0.8f)}) {
                ShipView view;
                view.area = area;
                view.radius = 20;
                for (int i = 0; i < 100; ++i) {
                    const float a = i * 0.7f, b = i * 0.31f;
                    const auto point = view.project(19.9f *
                        glm::vec3(std::cos(a) * std::cos(b), std::sin(b), std::sin(a) * std::cos(b)));
                    AssertThat(point.x >= area.x && point.x <= area.x + area.z, IsTrue());
                    AssertThat(point.y >= area.y && point.y <= area.y + area.w, IsTrue());
                }
            }
        });

        it("dims damaged voxels and marks missing ones for the combat HUD", []() {
            ShipModel model;
            model.voxels = {{{0, 0, 0}, 0x111111, 0xC86432}, {{1, 0, 0}, 0x111111, 0xC86432}, {{2, 0, 0}, 0x111111, 0xC86432}};
            std::vector<voxellancer::protocol::EntityVoxelState> states(2);
            states[0].cell = {0, 0, 0}; states[0].hp = 10; states[0].maxHP = 10;
            states[1].cell = {1, 0, 0}; states[1].hp = 0; states[1].maxHP = 10;
            const auto cells = CombatHud::damageCells(model, states);
            AssertThat(cells.size(), Equals(std::size_t(3)));
            AssertThat(cells[0] == (ShipPreview::Cell{{0, 0, 0}, 0xC86432, false}), IsTrue());
            AssertThat(cells[1] == (ShipPreview::Cell{{1, 0, 0}, 0x5A2D16, false}), IsTrue());
            AssertThat(cells[2].ghost, IsTrue());
        });

        it("reports unreadable files", []() {
            AssertThrows(std::exception, ShipModel::load("data/no-such-model.vxl"));
        });
    });
});
