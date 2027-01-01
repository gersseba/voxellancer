#include <algorithm>

#include <bandit/bandit.h>
#include <glm/gtc/constants.hpp>

#include "property/property.h"
#include "property/propertymanager.h"
#include "ui/hud/leadaim.h"
#include "voxel/voxel.h"
#include "voxel/voxelcluster.h"

using namespace bandit;

namespace {
    void add(VoxelCluster& hull, const glm::ivec3& cell) {
        hull.addVoxel(new Voxel(cell, 0xffffff, 1, 100));
    }
}

go_bandit([]() {
    describe("Lead aim", []() {
        it("follows the aim mode while the game runs", []() {
            PropertyManager::instance()->reset();
            AssertThat(aimMode() == AimMode::Ghost, IsTrue());
            PropertyManager::instance()->load("data/config.ini");
            AssertThat(aimMode() == AimMode::Ghost, IsTrue());
            Property<std::string>("gameplay.aimMode").set("DIRECT"); // As the settings menu does.
            AssertThat(aimMode() == AimMode::Direct, IsTrue());
            PropertyManager::instance()->reset();
        });

        it("picks the voxel under the crosshair on a turned and scaled hull", []() {
            VoxelCluster hull(1.0f);
            for (int x = 0; x < 9; ++x) for (int z = 0; z < 3; ++z) add(hull, {x, 0, z});
            HullPose pose;
            pose.position = {10, 5, -200};
            pose.orientation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 0, 1));
            pose.scale = 2;
            pose.center = {4, 0, 1};
            const glm::vec3 origin(0);
            for (const glm::ivec3 cell : {glm::ivec3(0, 0, 2), glm::ivec3(4, 0, 2), glm::ivec3(8, 0, 2)}) {
                const auto point = pose.toWorld(glm::vec3(cell));
                const auto pick = pickHullVoxel(hull, pose, origin, glm::normalize(point - origin), 0);
                AssertThat(pick.has_value(), IsTrue());
                AssertThat(pick->exact, IsTrue());
                AssertThat(pick->cell, Equals(cell));
                AssertThat(std::abs(pick->distance - glm::distance(point, origin)) < 2.0f, IsTrue());
            }
        });

        it("takes the closest voxel within the margin only", []() {
            VoxelCluster hull(1.0f);
            for (int x = 0; x < 9; ++x) add(hull, {x, 0, 0});
            HullPose pose;
            pose.position = {0, 0, -100};
            const glm::vec3 beside = glm::normalize(glm::vec3(9.4f, 0, -100));
            AssertThat(pickHullVoxel(hull, pose, glm::vec3(0), beside, 0).has_value(), IsFalse());
            AssertThat(pickHullVoxel(hull, pose, glm::vec3(0), beside, glm::radians(0.2f)).has_value(), IsFalse());
            const auto pick = pickHullVoxel(hull, pose, glm::vec3(0), beside, glm::radians(1.0f));
            AssertThat(pick.has_value(), IsTrue());
            AssertThat(pick->exact, IsFalse());
            AssertThat(pick->cell, Equals(glm::ivec3(8, 0, 0)));
            AssertThat(pickHullVoxel(hull, pose, glm::vec3(0), glm::vec3(0, 0, 1), 1).has_value(), IsFalse());
        });

        it("outlines only the rim of a hull and follows its damage", []() {
            VoxelCluster hull(1.0f);
            // A plate with a block in the middle that stands out towards the viewer.
            for (int x = 0; x < 5; ++x) for (int y = 0; y < 5; ++y) add(hull, {x, y, 0});
            add(hull, {2, 2, 1});
            HullPose pose;
            pose.center = {2, 2, 0};
            HullOutline outline;
            outline.update(hull, 0);
            const glm::vec3 eye(0.1f, 0.2f, 100);
            const auto rim = outline.lines(pose, eye);
            AssertThat(rim.size(), Equals(std::size_t(2 * 20)));
            AssertThat(std::all_of(rim.begin(), rim.end(), [](const glm::vec3& point) {
                return std::abs(std::max(std::abs(point.x), std::abs(point.y)) - 2.5f) < 1e-4f;
            }), IsTrue());

            Voxel* corner = hull.voxel({0, 0, 0});
            hull.removeVoxel(corner);
            outline.update(hull, 1);
            // The rim steps inwards around the missing corner.
            const auto damaged = outline.lines(pose, eye);
            AssertThat(std::none_of(damaged.begin(), damaged.end(), [](const glm::vec3& point) {
                return point.x < -2.4f && point.y < -2.4f;
            }), IsTrue());
            AssertThat(damaged.size(), Equals(std::size_t(2 * 20)));
        });
    });
});
