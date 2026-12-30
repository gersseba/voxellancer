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

    describe("Combat target picking", []() {
        const auto contact = [](unsigned id, glm::vec2 screen, bool onScreen, float halfSize) {
            CombatHudContact result;
            result.id = EntityId{id, 0};
            result.screen = screen;
            result.onScreen = onScreen;
            result.halfSize = halfSize;
            return result;
        };

        it("picks the ship itself, its brackets or its edge arrow", [&]() {
            const std::vector<CombatHudContact> contacts{
                contact(1, {0.2f, 0.3f}, true, 0.1f), contact(2, {0.8f, 0.2f}, true, 0.001f),
                contact(3, {0.92f, 0.5f}, false, 0.2f)};
            AssertThat(CombatHud::contactAt(contacts, {0.24f, 0.38f}, 1.6f)->index, Equals(1u));
            AssertThat(CombatHud::contactAt(contacts, {0.81f, 0.21f}, 1.6f)->index, Equals(2u));
            AssertThat(CombatHud::contactAt(contacts, {0.92f, 0.51f}, 1.6f)->index, Equals(3u));
            // An off-screen ship is only its arrow, and empty space is nothing.
            AssertThat(CombatHud::contactAt(contacts, {0.92f, 0.6f}, 1.6f).has_value(), IsFalse());
            AssertThat(CombatHud::contactAt(contacts, {0.5f, 0.1f}, 1.6f).has_value(), IsFalse());
        });

        it("prefers the small ship in front of a big one", [&]() {
            const std::vector<CombatHudContact> contacts{
                contact(1, {0.2f, 0.2f}, true, 0.2f), contact(2, {0.25f, 0.25f}, true, 0.03f)};
            AssertThat(CombatHud::contactAt(contacts, {0.25f, 0.25f}, 1.6f)->index, Equals(2u));
            AssertThat(CombatHud::contactAt(contacts, {0.15f, 0.15f}, 1.6f)->index, Equals(1u));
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
