#include <bandit/bandit.h>

#include <set>

#include "equipment/gear.h"

namespace bandit {
go_bandit([]() {
    describe("Gear", []() {
        it("scales power by 25% and price by 3x per Mk", []() {
            AssertThat(gear::power(1), Equals(1.0f));
            AssertThat(gear::power(5) > 2.4f && gear::power(5) < 2.5f, IsTrue());
            AssertThat(gear::price(100, 1), Equals(100u));
            AssertThat(gear::price(100, 2), Equals(300u));
            AssertThat(gear::price(100, 4), Equals(2700u));
            AssertThat(gear::gunEnergy(5) < 1.0f, IsTrue());
        });

        it("only lets Overcharge double the damage while the reactor is above half", []() {
            gear::ShotState state;
            state.energyFraction = 0.8f;
            AssertThat(gear::shotModifier(gear::Mod::Overcharge, state).damage, Equals(2.0f));
            AssertThat(gear::shotModifier(gear::Mod::Overcharge, state).energy, Equals(1.5f));
            state.energyFraction = 0.4f;
            AssertThat(gear::shotModifier(gear::Mod::Overcharge, state).damage, Equals(1.0f));
        });

        it("makes Hollow Point trade shield damage for hull damage and Breaker Round the opposite", []() {
            const auto hollow = gear::shotModifier(gear::Mod::HollowPoint, {});
            const auto breaker = gear::shotModifier(gear::Mod::BreakerRound, {});
            AssertThat(hollow.hull > 1.0f && hollow.shield < 0.2f, IsTrue());
            AssertThat(hollow.shield > 0.0f, IsTrue());   // the mover divides by the shield damage
            AssertThat(breaker.shield > 1.0f && breaker.hull < 1.0f, IsTrue());
        });

        it("gives Cold Start a bonus after a pause that fades during a long burst", []() {
            gear::ShotState state;
            AssertThat(gear::shotModifier(gear::Mod::ColdStart, state).damage, Equals(1.6f));
            state.secondsSinceShot = 0.1f;
            state.burstSeconds = 1.0f;
            AssertThat(gear::shotModifier(gear::Mod::ColdStart, state).damage, Equals(1.6f));
            state.burstSeconds = 5.0f;
            AssertThat(gear::shotModifier(gear::Mod::ColdStart, state).damage, Equals(0.8f));
        });

        it("rolls repeatable numbers in [0, 1)", []() {
            std::set<float> seen;
            for (std::uint32_t seed = 0; seed < 100; ++seed) {
                const float value = gear::roll(seed);
                AssertThat(value >= 0.0f && value < 1.0f, IsTrue());
                AssertThat(value, Equals(gear::roll(seed)));
                seen.insert(value);
            }
            AssertThat(seen.size() > 90u, IsTrue());
        });

        it("gives every mod a slot, a price and a drawback", []() {
            for (unsigned i = 1; i < gear::ModCount; ++i) {
                const auto& info = gear::modInfo(static_cast<gear::Mod>(i));
                AssertThat(info.price > 0u, IsTrue());
                AssertThat(std::string(info.drawback).empty(), IsFalse());
            }
            AssertThat(gear::validMod(gear::ModCount), IsFalse());
        });
    });
});
}
