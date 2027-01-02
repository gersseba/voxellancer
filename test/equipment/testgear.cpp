#include <bandit/bandit.h>

#include <set>

#include "equipment/gear.h"

namespace bandit {
go_bandit([]() {
    describe("Gear", []() {
        it("scales power by 18% and price by 2x per Mk", []() {
            AssertThat(gear::shieldPower(1), Equals(1.0f));
            AssertThat(gear::shieldPower(5) > 1.9f && gear::shieldPower(5) < 2.0f, IsTrue());
            AssertThat(gear::price(100, 1), Equals(100u));
            AssertThat(gear::price(100, 2), Equals(200u));
            AssertThat(gear::price(100, 4), Equals(800u));
            AssertThat(gear::gunEnergy(1), Equals(1.0f));
            AssertThat(gear::gunDamage(6) / gear::gunDamage(1) > gear::gunEnergy(6) / gear::gunEnergy(1), IsTrue());
            AssertThat(gear::rocketCost(6) / gear::rocketCost(1) > gear::rocketDamage(6) / gear::rocketDamage(1), IsTrue());
        });

        it("takes mods only from Mk III, rare ones from Mk V, and makes better tiers look bigger and brighter", []() {
            AssertThat(gear::modMinMk(gear::Mod::None), Equals(1u));
            AssertThat(gear::modMinMk(gear::Mod::HairTrigger), Equals(3u));
            AssertThat(gear::modMinMk(gear::Mod::Redline), Equals(5u));
            AssertThat(gear::modMinMk(gear::Mod::GamblersCore), Equals(5u));
            AssertThat(gear::tierSize(1), Equals(1.0f));
            AssertThat(gear::tierGlow(1), Equals(1.0f));
            for (unsigned mk = 2; mk <= gear::MaxMk; ++mk) {
                AssertThat(gear::tierSize(mk) > gear::tierSize(mk - 1), IsTrue());
                AssertThat(gear::tierGlow(mk) > gear::tierGlow(mk - 1), IsTrue());
            }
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

        it("scales thrusters gently and prices a kit by its voxels", []() {
            AssertThat(gear::thrusterPower(1), EqualsWithDelta(1.0f, 0.0001f));
            AssertThat(gear::thrusterPower(6) > 1.2f && gear::thrusterPower(6) < gear::shieldPower(6), IsTrue());
            AssertThat(gear::priceForVoxels(100, 3, 20), Equals(2 * gear::priceForVoxels(100, 3, 10)));
            AssertThat(gear::priceForVoxels(100, 3, 10) > gear::priceForVoxels(100, 2, 10), IsTrue());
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
