#include <bandit/bandit.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include <glm/glm.hpp>

#include "campaign/conquest/conquestcombatscenario.h"
#include "campaign/conquest/conquestloadout.h"
#include "combat/fightseed.h"
#include "property/property.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "scenarios/aimatchscenario.h"
#include "world/world.h"
#include "worldobject/ship.h"

using namespace bandit;

namespace {
    void loadData() {
        PropertyManager::instance()->load("data/config.ini");
        PropertyManager::instance()->load("data/voxels.ini", "voxels");
        PropertyDirectory("data/worldobjects").read();
        PropertyDirectory("data/equipment/engines").read();
        PropertyDirectory("data/equipment/shields").read();
        PropertyDirectory("data/equipment/weapons").read();
        PropertyDirectory("data/equipment/projectiles").read();
    }

    std::vector<CombatShipSetup> group(std::size_t count, CombatSide side, float z) {
        std::vector<CombatShipSetup> ships;
        for (std::size_t i = 0; i < count; ++i) {
            CombatShipSetup ship;
            ship.loadout = conquest::stockLoadout("bolt");
            ship.side = side;
            ship.position = glm::vec3(60.0f * float(i), 0.0f, z);
            ships.push_back(ship);
        }
        return ships;
    }

    // Where every ship of a four ship fight is after `ticks`.
    std::vector<glm::vec3> playedPositions(std::uint64_t seed, float jitter, int ticks) {
        CombatSetup setup;
        setup.seed = seed;
        setup.positionJitter = jitter;
        setup.yawJitter = jitter > 0 ? 0.1f : 0.0f;
        setup.ships = group(2, CombatSide::Hostile, -150.0f);
        for (auto& ship : group(2, CombatSide::Ally, 150.0f)) setup.ships.push_back(ship);
        World world(World::Mode::Server);
        CombatScenario scenario(world, setup);
        scenario.load();
        for (int tick = 0; tick < ticks; ++tick) world.update(1.0f / 30.0f);
        std::vector<glm::vec3> positions;
        for (std::size_t i = 0; i < 4; ++i)
            positions.push_back(scenario.ship(i) ? scenario.ship(i)->position() : glm::vec3(1e6f));
        return positions;
    }

    float difference(const std::vector<glm::vec3>& a, const std::vector<glm::vec3>& b) {
        float largest = 0;
        for (std::size_t i = 0; i < a.size(); ++i) largest = std::max(largest, glm::distance(a[i], b[i]));
        return largest;
    }
}

go_bandit([]() {
    describe("Fight seed", []() {
        before_each([]() { loadData(); World::reset(false); });

        it("gives every ship and purpose a stream of its own", []() {
            using combat::SeedStream;
            const auto seed = combat::streamSeed(7, SeedStream::Flight, 0);
            AssertThat(combat::streamSeed(7, SeedStream::Flight, 0), Equals(seed));
            AssertThat(combat::streamSeed(8, SeedStream::Flight, 0) != seed, IsTrue());
            AssertThat(combat::streamSeed(7, SeedStream::Shooting, 0) != seed, IsTrue());
            AssertThat(combat::streamSeed(7, SeedStream::Flight, 1) != seed, IsTrue());
        });

        it("repeats a fight with the same seed and varies it with another", []() {
            const auto first = playedPositions(11, 40.0f, 900);
            AssertThat(difference(first, playedPositions(11, 40.0f, 900)), Equals(0.0f));
            AssertThat(difference(first, playedPositions(12, 40.0f, 900)) > 1.0f, IsTrue());
        });

        it("varies the pilots' choices even from identical starts", []() {
            AssertThat(difference(playedPositions(11, 0.0f, 0), playedPositions(12, 0.0f, 0)), Equals(0.0f));
            AssertThat(difference(playedPositions(11, 0.0f, 900), playedPositions(12, 0.0f, 900)) > 1.0f, IsTrue());
        });

        it("moves the starting places within their limit without crowding the ships", []() {
            bool moved = false;
            for (std::uint64_t seed = 0; seed < 20; ++seed) {
                CombatSetup setup;
                setup.seed = seed;
                setup.positionJitter = 40.0f;
                setup.ships = group(5, CombatSide::Hostile, 0.0f);
                setup.ships.back().side = CombatSide::Player;
                World world(World::Mode::Server);
                CombatScenario scenario(world, setup);
                scenario.load();
                for (std::size_t i = 0; i < 5; ++i) {
                    const auto position = scenario.ship(i)->position();
                    const float distance = glm::distance(position, setup.ships[i].position);
                    AssertThat(distance <= (i == 4 ? 0.0f : 40.001f), IsTrue());
                    AssertThat(position.y, Equals(0.0f));
                    moved = moved || distance > 5.0f;
                    for (std::size_t j = 0; j < i; ++j)
                        AssertThat(glm::distance(position, scenario.ship(j)->position()) > 50.0f, IsTrue());
                }
            }
            AssertThat(moved, IsTrue());
        });

        it("starts a campaign fight differently each time unless its seed is set", []() {
            const auto start = [](std::optional<std::uint64_t> seed) {
                auto plan = ConquestCombatScenario::skirmish();
                plan.seed = seed;
                World world(World::Mode::Server);
                ConquestCombatScenario scenario(world, plan);
                scenario.load();
                AssertThat(!seed || scenario.seed() == *seed, IsTrue());
                AssertThat(glm::length(scenario.playerShip()->position()), Equals(0.0f));
                return scenario.ship(5)->position();
            };
            AssertThat(glm::distance(start(3), start(3)), Equals(0.0f));
            AssertThat(glm::distance(start(3), start(4)) > 0.1f, IsTrue());
        });
    });

    describe("AiMatch", []() {
        before_each([]() { loadData(); World::reset(false); });

        it("reads teams and rejects unknown ships and behaviours", []() {
            const auto team = AiMatch::parseTeam("bolt:interceptor*2,guardian");
            AssertThat(team.size(), Equals(std::size_t(3)));
            AssertThat(team[1].hull, Equals("bolt"));
            AssertThat(*team[1].behaviour == AiArchetype::Interceptor, IsTrue());
            AssertThat(team[2].behaviour.has_value(), IsFalse());
            AssertThrows(std::invalid_argument, AiMatch::parseTeam(""));
            AssertThrows(std::invalid_argument, AiMatch::parseTeam("bolt:unknown"));
            AssertThrows(std::invalid_argument, AiMatch::parseTeam("bolt*0"));
            AssertThrows(std::exception, AiMatch::parseTeam("nosuchship"));
        });

        it("plays a seed to the same result twice", []() {
            AiMatch match;
            match.teams = {AiMatch::parseTeam("bolt*2"), AiMatch::parseTeam("bolt")};
            const auto first = match.play(5, true), second = match.play(5, true);
            AssertThat(first.ticks, Equals(second.ticks));
            AssertThat(first.winner == second.winner, IsTrue());
            AssertThat(first.hull[0], Equals(second.hull[0]));
            AssertThat(first.hull[1], Equals(second.hull[1]));
        });
    });
});
