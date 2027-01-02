#include <bandit/bandit.h>

#include <limits>
#include <stdexcept>

#include "campaign/conquest/conquestarenaplan.h"
#include "campaign/conquest/conquestcommand.h"

using namespace bandit;
using namespace conquest;

go_bandit([]() {
    describe("Conquest commands", []() {
        it("round-trips typed commands through the wire form", []() {
            const auto buy = cmd::decode(cmd::encode(cmd::Buy{Good::Fuel, 7}));
            AssertThat(buy.has_value(), IsTrue());
            const auto& b = std::get<cmd::Buy>(*buy);
            AssertThat(b.good == Good::Fuel, IsTrue());
            AssertThat(b.amount, Equals(7u));

            const auto fit = std::get<cmd::FitGear>(*cmd::decode(cmd::encode(cmd::FitGear{2, 3, 4})));
            AssertThat(fit.ship, Equals(2u));
            AssertThat(fit.slot, Equals(3));
            AssertThat(fit.inventoryIndex, Equals(4u));

            const auto join = std::get<cmd::JoinEngagement>(*cmd::decode(cmd::encode(cmd::JoinEngagement{9, false})));
            AssertThat(join.engagement, Equals(9u));
            AssertThat(join.firstSide, IsFalse());

            const auto options = std::get<cmd::Options>(*cmd::decode(cmd::encode(cmd::Options{true, false})));
            AssertThat(options.invulnerable, IsTrue());
            AssertThat(options.unlimitedFunds, IsFalse());

            const auto scan = std::get<cmd::Demand>(*cmd::decode(cmd::encode(cmd::Demand{cmd::Demand::Kind::Scan})));
            AssertThat(scan.kind == cmd::Demand::Kind::Scan, IsTrue());

            AssertThat(std::get<cmd::AbandonJob>(*cmd::decode(cmd::encode(cmd::AbandonJob{12}))).job, Equals(12u));
            AssertThat(std::get<cmd::FlyShip>(*cmd::decode(cmd::encode(cmd::FlyShip{3}))).ship, Equals(3u));
            const auto modSlot = std::get<cmd::BuyModSlot>(*cmd::decode(cmd::encode(cmd::BuyModSlot{2, 102})));
            AssertThat(modSlot.ship, Equals(2u));
            AssertThat(modSlot.slot, Equals(102));
            AssertThat(std::get<cmd::SetPace>(*cmd::decode(cmd::encode(cmd::SetPace{6}))).pace, Equals(6u));
        });

        it("rejects malformed commands", []() {
            AssertThat(cmd::decode({CommandKind::Buy, static_cast<int>(GoodCount), 1}).has_value(), IsFalse());
            AssertThat(cmd::decode({CommandKind::Buy, -1, 1}).has_value(), IsFalse());
            AssertThat(cmd::decode({CommandKind::BuyShip, static_cast<int>(hullCount())}).has_value(), IsFalse());
            AssertThat(cmd::decode({CommandKind::TravelTo, 0, 0, 0, std::numeric_limits<float>::quiet_NaN(), 0}).has_value(), IsFalse());
            AssertThat(cmd::decode({CommandKind::Intercept, 0}).has_value(), IsFalse());
            AssertThat(cmd::decode({CommandKind::SellRocket, 0, 0, 0}).has_value(), IsFalse());
            AssertThat(cmd::decode({CommandKind::JoinEngagement, 1, 2}).has_value(), IsFalse());
            AssertThat(cmd::decode({static_cast<CommandKind>(200)}).has_value(), IsFalse());
        });

        it("clamps negative counts instead of wrapping", []() {
            const auto sell = std::get<cmd::SellShip>(*cmd::decode({CommandKind::SellShip, -5}));
            AssertThat(sell.ship, Equals(0u));
        });
    });

    describe("Conquest arena plan", []() {
        it("survives the byte form so a separate combat process can play it", []() {
            ConquestCombatScenario::Plan plan;
            plan.hostiles = 3;
            plan.invulnerable = true;
            plan.engagementRange = 450.0f;
            plan.fleet = {newShip(0), newShip(1)};
            plan.hostileShips = {newShip(2)};
            plan.fleetAi = {CombatAi(), CombatAi()};
            plan.hostileAi.resize(1);
            plan.hostileAi[0].archetype = AiArchetype::Cruiser;
            plan.hostileAi[0].skill.accuracy = 0.25f;
            plan.hostileAi[0].engagementRange = 900.0f;
            plan.hostileAi[0].passive = true;
            plan.seed = 0x1234567890ull;
            plan.hostileAi[0].pilot = PilotRank::Ace;
            plan.hostileAi[0].stations = {{true, {0.1f, 0.2f, 0.3f}}, {false, {}}};
            plan.hostileStyle = {FleetTactic::Swarm, 0.85f, 1.25f};
            plan.environment.cover.layout = procedural::CoverLayout::AsteroidField;
            plan.environment.seed = 77;

            const auto copy = decodePlan(encodePlan(plan));
            AssertThat(copy.hostiles, Equals(3u));
            AssertThat(copy.environment.cover.layout == procedural::CoverLayout::AsteroidField, IsTrue());
            AssertThat(copy.environment.seed, Equals(77u));
            AssertThat(copy.invulnerable, IsTrue());
            AssertThat(copy.engagementRange, Equals(450.0f));
            AssertThat(copy.fleet.size(), Equals(2u));
            AssertThat(copy.fleet[1].hull, Equals(plan.fleet[1].hull));
            AssertThat(copy.hostileShips.size(), Equals(1u));
            AssertThat(copy.hostileShips[0].playerOwned, IsFalse());
            AssertThat(copy.fleetAi.size(), Equals(2u));
            AssertThat(copy.hostileAi[0].archetype.has_value(), IsTrue());
            AssertThat(*copy.hostileAi[0].archetype == AiArchetype::Cruiser, IsTrue());
            AssertThat(copy.hostileAi[0].skill.accuracy, Equals(0.25f));
            AssertThat(*copy.hostileAi[0].engagementRange, Equals(900.0f));
            AssertThat(copy.hostileAi[0].passive, IsTrue());
            AssertThat(*copy.seed, Equals(0x1234567890ull));
            AssertThat(copy.hostileAi[0].pilot == PilotRank::Ace, IsTrue());
            AssertThat(copy.hostileAi[0].stations.size(), Equals(2u));
            AssertThat(copy.hostileAi[0].stations[0].manned, IsTrue());
            AssertThat(copy.hostileAi[0].stations[0].skill.tracking, Equals(0.2f));
            AssertThat(copy.hostileAi[0].stations[1].manned, IsFalse());
            AssertThat(copy.hostileStyle.tactic == FleetTactic::Swarm, IsTrue());
            AssertThat(copy.hostileStyle.range, Equals(0.85f));
            AssertThat(copy.hostileStyle.breakOff, Equals(1.25f));
            plan.seed.reset();
            AssertThat(decodePlan(encodePlan(plan)).seed.has_value(), IsFalse());
        });

        it("rejects truncated or unknown data", []() {
            auto bytes = encodePlan(ConquestCombatScenario::Plan());
            auto cut = bytes;
            cut.resize(cut.size() / 2);
            AssertThrows(std::runtime_error, decodePlan(cut));
            bytes[0] = 99;
            AssertThrows(std::runtime_error, decodePlan(bytes));
        });
    });
});
