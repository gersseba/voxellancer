#include <bandit/bandit.h>

#include <algorithm>
#include <cmath>

#include "client/predictedmotion.h"
#include "utils/inertiafollower.h"

using namespace bandit;
using namespace voxellancer::protocol;

namespace {
    // Frames of uneven length, as a busy display delivers them.
    float frameTime(int frame) { return (frame % 3 == 0 ? 0.011f : frame % 3 == 1 ? 0.0165f : 0.008f); }

    EntitySnapshot flying(double tick, float speed) {
        EntitySnapshot ship;
        ship.kind = EntitySnapshot::Kind::Ship;
        ship.directionalVelocity = glm::vec3(0, 0, -speed);
        ship.position = ship.directionalVelocity * static_cast<float>(tick / 30.0);
        return ship;
    }
}

go_bandit([]() {
    describe("motion of the own ship between snapshots", []() {
        it("moves evenly although snapshots come in steps", []() {
            PredictedMotion motion;
            const float speed = 60.0f;
            double time = 0;
            glm::vec3 last(0);
            for (int frame = 0; frame < 400; ++frame) {
                const float dt = frameTime(frame);
                time += dt;
                // Every other tick, and some of them late.
                const auto tick = static_cast<std::uint64_t>(std::max(0.0, time - (frame % 7 == 0 ? 0.012 : 0.0)) * 15.0) * 2;
                const auto shown = motion.advance(tick, dt, [&](std::uint64_t target) {
                    return std::optional<EntitySnapshot>(flying(static_cast<double>(target), speed));
                });
                AssertThat(shown.has_value(), IsTrue());
                if (frame > 30)
                    AssertThat(glm::length(shown->position - last) / dt, IsGreaterThan(speed * 0.85f) && IsLessThan(speed * 1.15f));
                last = shown->position;
            }
            AssertThat(std::abs(-last.z / speed - time), IsLessThan(0.1));
        });

        it("blends out a correction instead of jumping", []() {
            PredictedMotion motion;
            float offset = 0;
            const auto predict = [&](std::uint64_t) {
                EntitySnapshot ship;
                ship.position.y = offset;
                return std::optional<EntitySnapshot>(ship);
            };
            motion.advance(10, 0.016f, predict);
            offset = 1.0f;
            const auto first = motion.advance(12, 0.016f, predict);
            AssertThat(first->position.y, IsLessThan(0.2f));
            auto shown = first;
            for (int i = 0; i < 60; ++i) shown = motion.advance(12, 0.016f, predict);
            AssertThat(shown->position.y, IsGreaterThan(0.98f));
            // Far away is another place.
            offset = 500.0f;
            AssertThat(motion.advance(14, 0.016f, predict)->position.y, Equals(500.0f));
        });
    });

    describe("inertia follower", []() {
        it("keeps the same distance to a moving target whatever the frame time", []() {
            InertiaFollower follower(80.0f, 80.0f);
            follower.setPosition(glm::vec3(0));
            follower.setOrientation(glm::quat(1, 0, 0, 0));
            const glm::vec3 velocity(0, 0, -60);
            float time = 0;
            for (int frame = 0; frame < 300; ++frame) {
                const float dt = frameTime(frame);
                time += dt;
                const auto turned = glm::angleAxis(time * 0.5f, glm::vec3(0, 1, 0));
                follower.follow(velocity * time, turned, dt);
                if (frame < 100) continue;
                AssertThat(glm::length(velocity * time - follower.position()), EqualsWithDelta(3.0f, 0.02f));
                AssertThat(glm::angle(turned * glm::inverse(follower.orientation())), EqualsWithDelta(0.025f, 0.002f));
            }
        });
    });
});
