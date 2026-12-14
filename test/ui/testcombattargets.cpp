#include <bandit/bandit.h>

#include "ui/hud/combathud.h"
#include "ui/hud/combattargets.h"

using namespace bandit;
using voxellancer::protocol::EntityId;

go_bandit([]() {
    describe("Combat target selection", []() {
        const std::vector<TargetCandidate> candidates{
            {EntityId{1, 0}, 300.0f, 0.2f},
            {EntityId{2, 0}, 100.0f, 0.5f},
            {EntityId{3, 0}, 200.0f, 0.9f}};

        it("starts with the nearest enemy and cycles in distance order", [&]() {
            auto target = cycleTarget(candidates, std::nullopt, 1);
            AssertThat(target->index, Equals(2u));
            target = cycleTarget(candidates, target, 1);
            AssertThat(target->index, Equals(3u));
            target = cycleTarget(candidates, target, 1);
            AssertThat(target->index, Equals(1u));
            target = cycleTarget(candidates, target, 1);
            AssertThat(target->index, Equals(2u));
        });

        it("cycles backwards and recovers when the target is gone", [&]() {
            AssertThat(cycleTarget(candidates, EntityId{2, 0}, -1)->index, Equals(1u));
            AssertThat(cycleTarget(candidates, EntityId{9, 0}, 1)->index, Equals(2u));
        });

        it("picks the enemy closest to the crosshair", [&]() {
            AssertThat(targetNearestCrosshair(candidates)->index, Equals(3u));
            AssertThat(targetNearestCrosshair({}).has_value(), IsFalse());
            AssertThat(cycleTarget({}, std::nullopt, 1).has_value(), IsFalse());
        });
    });

    describe("Combat targeting marker clearance", []() {
        it("keeps central markers outside the player ship area", []() {
            const auto moved = CombatHud::clearOfOwnShip({0.5f, 0.62f});
            AssertThat(moved.x < 0.34f || moved.x > 0.66f ||
                moved.y < 0.42f || moved.y > 0.82f, IsTrue());
        });

        it("does not move markers that already clear the ship", []() {
            const glm::vec2 original{0.2f, 0.3f};
            const auto moved = CombatHud::clearOfOwnShip(original);
            AssertThat(moved.x, EqualsWithDelta(original.x, 0.0001f));
            AssertThat(moved.y, EqualsWithDelta(original.y, 0.0001f));
        });
    });
});
