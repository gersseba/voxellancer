#include <bandit/bandit.h>

#include <algorithm>
#include <random>
#include <set>
#include <string>

#include "ai/basictasks/doctrinefighttask.h"
#include "ai/basictasks/fighttask.h"
#include "ai/boardcomputer.h"
#include "ai/character.h"
#include "ai/doctrine.h"
#include "ai/fleetcommander.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "campaign/conquest/conquestcrew.h"
#include "campaign/conquest/conquestfleet.h"
#include "campaign/conquest/conquestloadout.h"
#include "combat/combatscenario.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "scenarios/aimatchscenario.h"
#include "voxel/specialvoxels/crewvoxel.h"
#include "world/world.h"
#include "world/worldlogic.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"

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

    // How each side of a match flew, averaged over a few seeds.
    std::array<AiMatch::Flight, 2> flown(const std::string& a, const std::string& b,
            FleetTactic tactic = FleetTactic::Independent) {
        constexpr int Seeds = 3;
        AiMatch match;
        match.teams = {AiMatch::parseTeam(a), AiMatch::parseTeam(b)};
        match.tactics[0] = tactic;
        std::array<AiMatch::Flight, 2> mean{};
        for (int seed = 1; seed <= Seeds; ++seed) {
            const auto result = match.play(seed, false);
            for (std::size_t team = 0; team < 2; ++team) {
                mean[team].range += result.flight[team].range / Seeds;
                mean[team].speed += result.flight[team].speed / Seeds;
                mean[team].nose += result.flight[team].nose / Seeds;
                mean[team].closing += result.flight[team].closing / Seeds;
                mean[team].leaving += result.flight[team].leaving / Seeds;
            }
        }
        return mean;
    }

    // A few stock ships of a side in a row; `z` is where they stand.
    void addShips(CombatSetup& setup, CombatSide side, float z, const std::vector<const char*>& hulls) {
        for (std::size_t i = 0; i < hulls.size(); ++i) {
            CombatShipSetup ship;
            ship.loadout = conquest::stockLoadout(hulls[i]);
            ship.side = side;
            ship.position = glm::vec3(150.0f * static_cast<float>(i), 0, z);
            ship.yaw = z < 0 ? glm::pi<float>() : 0.0f;
            ship.invulnerable = true;
            setup.ships.push_back(ship);
        }
    }

    const DoctrineFightTask* doctrineOf(Ship* ship) {
        const auto task = std::dynamic_pointer_cast<FightTask>(ship->character()->task());
        return task ? dynamic_cast<const DoctrineFightTask*>(&task->behavior()) : nullptr;
    }
}

go_bandit([]() {
    describe("Combat doctrine", []() {
        before_each([]() { loadData(); World::reset(false); });

        it("has a doctrine for every class and a profile for every rank", []() {
            std::set<FlightStyle> styles;
            for (std::size_t i = 0; i < ShipClassCount; ++i)
                styles.insert(Doctrine::of(static_cast<ShipClass>(i)).style);
            // Freighters and miners share one.
            AssertThat(styles.size(), Equals(ShipClassCount - 1));
            for (std::size_t i = 1; i < PilotRankCount; ++i) {
                const auto &lower = PilotProfile::of(static_cast<PilotRank>(i - 1)), &higher = PilotProfile::of(static_cast<PilotRank>(i));
                AssertThat(higher.reaction < lower.reaction, IsTrue());
                AssertThat(higher.judgement > lower.judgement, IsTrue());
                ShootingSkill{higher.lead, higher.tracking, higher.accuracy}.validate();
            }
        });

        it("flies a battleship, a brawler and a corvette in clearly different ways", []() {
            const auto battleship = flown("capital", "capital")[0];
            const auto brawler = flown("lance", "lance")[0];
            const auto corvette = flown("warden", "warden")[0];
            AssertThat(battleship.speed < 0.2f, IsTrue());
            AssertThat(battleship.nose > 0.9f, IsTrue());
            AssertThat(brawler.speed > 0.5f, IsTrue());
            AssertThat(brawler.leaving > 0.15f, IsTrue());
            AssertThat(corvette.nose > 0.9f, IsTrue());
            AssertThat(corvette.leaving < 0.1f, IsTrue());
        });

        it("lets a courier run from a fighter but not from the fight", []() {
            const auto flight = flown("shuttle", "swift");
            AssertThat(flight[0].leaving > 2 * flight[0].closing, IsTrue());
            AssertThat(flight[0].range < 1200.0f, IsTrue());
        });

        it("gives a battleship one target per living gunner and a fighter one", []() {
            CombatSetup setup;
            setup.seed = 4;
            addShips(setup, CombatSide::Hostile, -250, {"capital"});
            addShips(setup, CombatSide::Ally, 50, {"bolt", "bolt", "bolt", "bolt", "bolt", "bolt"});
            World world(World::Mode::Server);
            CombatScenario scenario(world, setup);
            scenario.load();
            for (int tick = 0; tick < 90; ++tick) world.update(1.0f / 30.0f);
            auto* large = const_cast<DoctrineFightTask*>(doctrineOf(scenario.ship(0)));
            auto* small = const_cast<DoctrineFightTask*>(doctrineOf(scenario.ship(1)));
            AssertThat(large->gunTargets()->size(), Equals(std::size_t(3)));
            AssertThat(large->gunTargets()->front().get() == large->primaryTarget(), IsTrue());
            AssertThat(large->splitsFire(), IsTrue());
            AssertThat(small->gunTargets()->size(), Equals(std::size_t(1)));
            auto& battleship = *scenario.ship(0);
            battleship.removeVoxel(battleship.components().crewStations(CrewRole::Gunner).front());
            for (int tick = 0; tick < 60; ++tick) world.update(1.0f / 30.0f);
            AssertThat(large->gunTargets()->size(), Equals(std::size_t(2)));
        });

        it("lets every gunner shoot with their own skill, the best at the primary target", []() {
            CombatSetup setup;
            setup.seed = 4;
            addShips(setup, CombatSide::Hostile, -250, {"capital"});
            addShips(setup, CombatSide::Ally, 50, {"bolt", "bolt", "bolt", "bolt"});
            const ShootingSkill poor{0.1f, 0.1f, 0.1f}, fair{0.5f, 0.5f, 0.5f}, good{0.9f, 0.9f, 0.9f};
            // Captain, then the three gunners; the rest keeps the defaults.
            setup.ships[0].ai.stations = {{true, {}}, {true, poor}, {true, good}, {true, fair}};
            World world(World::Mode::Server);
            CombatScenario scenario(world, setup);
            scenario.load();
            auto& ship = *scenario.ship(0);
            const auto task = std::dynamic_pointer_cast<FightTask>(ship.character()->task());
            const auto run = [&]() { for (int tick = 0; tick < 12; ++tick) world.update(1.0f / 30.0f); };
            const auto accuracies = [&]() {
                std::vector<float> result;
                for (const auto& skill : task->shooting().gunners()) result.push_back(skill.accuracy);
                return result;
            };
            run();
            AssertThat(accuracies() == std::vector<float>({0.9f, 0.5f, 0.1f}), IsTrue());
            AssertThat(scenario.groupStationsLost(1).front(), Equals(0u));
            // The ace dies: one target less, and only the skill of the others is left.
            for (auto* station : ship.components().crewStations(CrewRole::Gunner))
                if (station->station() == 2) { ship.removeVoxel(station); break; }
            run();
            AssertThat(accuracies() == std::vector<float>({0.5f, 0.1f}), IsTrue());
            AssertThat(scenario.groupStationsLost(1).front(), Equals(1u << 2));
        });

        it("fights on without the player's ship and reports what it had lost when it was defeated", []() {
            CombatSetup setup;
            setup.seed = 4;
            addShips(setup, CombatSide::Player, 50, {"capital"});
            setup.ships[0].invulnerable = false;
            addShips(setup, CombatSide::Ally, 150, {"bolt"});
            addShips(setup, CombatSide::Hostile, -2000, {"bolt"});
            World world(World::Mode::Server);
            CombatScenario scenario(world, setup);
            scenario.load();
            auto& ship = *scenario.playerShip();
            ship.setPlayerControlled(true);
            for (const auto& slot : ship.components().shieldSlots()) slot->setShield(nullptr);
            const auto* gunner = ship.components().crewStations(CrewRole::Gunner).front();
            const auto gunnerBit = 1u << gunner->station();
            world.worldLogic().queueVoxelDestruction(&ship, gunner->cell());
            for (int tick = 0; tick < 3; ++tick) world.update(1.0f / 30.0f);
            AssertThat(scenario.groupStationsLost(0).front(), Equals(gunnerBit));
            world.worldLogic().queueVoxelDestruction(&ship, ship.components().crewStations(CrewRole::Captain).front()->cell());
            for (int tick = 0; tick < 3; ++tick) world.update(1.0f / 30.0f);
            AssertThat(scenario.groupAlive(0) == std::vector<bool>({false, true}), IsTrue());
            AssertThat(scenario.finished(), IsFalse());
            AssertThat(scenario.groupStationsLost(0).front(), Equals(gunnerBit | 1u));
        });

        it("starts without the stations nobody serves at and does not report them as lost", []() {
            CombatSetup setup;
            setup.seed = 4;
            addShips(setup, CombatSide::Hostile, -250, {"capital"});
            addShips(setup, CombatSide::Ally, 50, {"bolt", "bolt"});
            setup.ships[0].ai.stations.resize(8);
            for (std::size_t station : {1, 2, 3}) setup.ships[0].ai.stations[station].manned = false;
            World world(World::Mode::Server);
            CombatScenario scenario(world, setup);
            scenario.load();
            auto& ship = *scenario.ship(0);
            AssertThat(ship.components().crew(CrewRole::Gunner), Equals(std::size_t(0)));
            // The captain fires the guns, at one target, until their own station goes.
            AssertThat(ship.components().gunTargetLimit(), Equals(std::size_t(1)));
            AssertThat(ship.defeat() == DefeatCause::None, IsTrue());
            AssertThat(scenario.groupStationsLost(1).front(), Equals(0u));
            ship.removeVoxel(ship.components().crewStations(CrewRole::Captain).front());
            AssertThat(ship.defeat() == DefeatCause::Captain, IsTrue());
        });

        it("keeps friends from ramming each other", []() {
            AiMatch match;
            match.teams = {AiMatch::parseTeam("bolt*4"), AiMatch::parseTeam("capital")};
            unsigned calls = 0;
            for (int seed = 1; seed <= 3; ++seed) calls += match.play(seed, false).closeCalls[0];
            AssertThat(calls <= 3u, IsTrue());
        });
    });

    describe("Fleet commander", []() {
        before_each([]() { loadData(); World::reset(false); });

        const auto fight = [](World& world, FleetTactic tactic, const std::vector<const char*>& fleet, auto check) {
            CombatSetup setup;
            setup.seed = 9;
            setup.hostileStyle.tactic = tactic;
            addShips(setup, CombatSide::Hostile, -250, fleet);
            addShips(setup, CombatSide::Ally, 250, {"bolt", "bolt", "bolt"});
            CombatScenario scenario(world, setup);
            scenario.load();
            FleetCommander commander(world, setup.hostileStyle, 1);
            std::vector<Handle<WorldObject>> enemies;
            for (std::size_t i = 0; i < fleet.size(); ++i) commander.add(*scenario.ship(i), i == 1 ? PilotRank::Veteran : PilotRank::Regular);
            for (std::size_t i = 0; i < 3; ++i) enemies.push_back(scenario.ship(fleet.size() + i)->handle<WorldObject>());
            commander.update(enemies);
            check(scenario, commander, enemies);
        };

        it("sends a swarm at one target from all sides", [&]() {
            World world(World::Mode::Server);
            fight(world, FleetTactic::Swarm, {"drone", "drone", "drone"}, [](auto& scenario, auto& commander, auto&) {
                const auto &first = commander.orderFor(*scenario.ship(0)), &second = commander.orderFor(*scenario.ship(1));
                AssertThat(first.target.valid(), IsTrue());
                AssertThat(first.target.get() == second.target.get(), IsTrue());
                AssertThat(first.side != second.side, IsTrue());
            });
        });

        it("puts the armed ships of a convoy beside the cargo", [&]() {
            World world(World::Mode::Server);
            fight(world, FleetTactic::WingPairs, {"atlas", "bolt"}, [](auto& scenario, auto& commander, auto&) {
                AssertThat(commander.tactic() == FleetTactic::Convoy, IsTrue());
                AssertThat(commander.orderFor(*scenario.ship(1)).ward.get() == scenario.ship(0), IsTrue());
                AssertThat(commander.orderFor(*scenario.ship(0)).target.valid(), IsFalse());
            });
        });

        it("falls back to wing pairs without the ships of its tactic", [&]() {
            World world(World::Mode::Server);
            fight(world, FleetTactic::BattleLine, {"bolt", "bolt"}, [](auto& scenario, auto& commander, auto&) {
                AssertThat(commander.tactic() == FleetTactic::WingPairs, IsTrue());
                AssertThat(commander.orderFor(*scenario.ship(1)).ward.get() == scenario.ship(0), IsTrue());
            });
        });

        it("is led by its best pilot and confused for a few seconds without them", [&]() {
            World world(World::Mode::Server);
            fight(world, FleetTactic::FocusFire, {"bolt", "bolt", "bolt"}, [&](auto& scenario, auto& commander, auto& enemies) {
                AssertThat(commander.leader() == scenario.ship(1), IsTrue());
                AssertThat(commander.orderFor(*scenario.ship(0)).target.valid(), IsTrue());
                world.god().scheduleRemoval(scenario.ship(1));
                for (int tick = 0; tick < 31; ++tick) world.update(1.0f / 30.0f);
                commander.update(enemies);
                AssertThat(commander.confused(), IsTrue());
                AssertThat(commander.orderFor(*scenario.ship(0)).target.valid(), IsFalse());
                for (int tick = 0; tick < 180; ++tick) world.update(1.0f / 30.0f);
                commander.update(enemies);
                AssertThat(commander.confused(), IsFalse());
                AssertThat(commander.orderFor(*scenario.ship(0)).target.valid(), IsTrue());
            });
        });

        it("follows somebody else when the leader loses its captain, at once if a tactician is left", [&]() {
            for (const bool tactician : {true, false}) {
                World world(World::Mode::Server);
                fight(world, FleetTactic::FocusFire, {"capital", "capital"}, [&](auto& scenario, auto& commander, auto& enemies) {
                    auto& leader = *scenario.ship(1);
                    AssertThat(commander.leader() == &leader, IsTrue());
                    if (!tactician)
                        for (std::size_t i = 0; i < 2; ++i) {
                            auto& ship = *scenario.ship(i);
                            ship.removeVoxel(ship.components().crewStations(CrewRole::Tactician).front());
                        }
                    leader.removeVoxel(leader.components().crewStations(CrewRole::Captain).front());
                    for (int tick = 0; tick < 31; ++tick) world.update(1.0f / 30.0f);
                    commander.update(enemies);
                    AssertThat(commander.leader() == scenario.ship(0), IsTrue());
                    AssertThat(commander.confused(), Equals(!tactician));
                });
            }
        });

        it("plays every tactic to the same result with the same seed", []() {
            AiMatch match;
            match.teams = {AiMatch::parseTeam("guardian,bolt*2,charge"), AiMatch::parseTeam("lance*2")};
            for (std::size_t i = 0; i < FleetTacticNames.size(); ++i) {
                match.tactics[0] = static_cast<FleetTactic>(i);
                const auto first = match.play(2, false), second = match.play(2, false);
                AssertThat(first.ticks, Equals(second.ticks));
                AssertThat(first.hull[0], Equals(second.hull[0]));
                AssertThat(first.flight[1].range, Equals(second.flight[1].range));
            }
        });
    });

    describe("Pilot ranks in the campaign", []() {
        before_each([]() { loadData(); World::reset(false); });

        it("keeps the pilot beside the loadout and reads older saves as Regular", []() {
            for (const auto rank : {PilotRank::Rookie, PilotRank::Regular, PilotRank::Veteran, PilotRank::Ace}) {
                conquest::FleetShip ship, copy;
                ship.loadout = 5;
                ship.pilot = rank;
                conquest::unpackFit(conquest::packFit(ship), copy);
                AssertThat(copy.loadout, Equals(ship.loadout));
                AssertThat(copy.pilot == rank, IsTrue());
            }
            conquest::FleetShip old;
            conquest::unpackFit(3, old);
            AssertThat(old.loadout == 3 && old.pilot == PilotRank::Regular, IsTrue());
            for (std::size_t hull = 0; hull < conquest::hullCount(); ++hull)
                AssertThat(conquest::loadouts(static_cast<std::uint8_t>(hull)).size() <= 64, IsTrue());
        });

        it("crews fleets to fit their faction and gives each a style", []() {
            std::mt19937 random(3);
            const auto hunters = conquest::composeFleet(conquest::faction::HunterFleet, 8.0f, random);
            AssertThat(hunters.front().pilot == PilotRank::Ace, IsTrue());
            for (const auto& ship : conquest::composeFleet(conquest::faction::AshenSwarm, 8.0f, random))
                AssertThat(ship.pilot == PilotRank::Regular, IsTrue());
            std::set<FleetTactic> tactics;
            for (std::uint32_t encounter = 0; encounter < 40; ++encounter) {
                AssertThat(conquest::fleetStyle(conquest::faction::AshenSwarm, encounter).tactic == FleetTactic::Swarm, IsTrue());
                const auto style = conquest::fleetStyle(conquest::faction::AllianceNavy, encounter);
                style.validate();
                tactics.insert(style.tactic);
            }
            AssertThat(tactics.size(), Equals(std::size_t(2)));
        });

        it("flies a wingman as well as its captain can", []() {
            std::set<PilotRank> ranks;
            for (std::uint32_t seed = 1; seed < 200; ++seed) ranks.insert(conquest::startingRank(seed));
            AssertThat(ranks.size(), Equals(std::size_t(3)));
            AssertThat(ranks.count(PilotRank::Ace), Equals(std::size_t(0)));

            ConquestCombatScenario::Plan plan;
            plan.seed = 1;
            auto wingman = conquest::newShip(0);
            wingman.playerOwned = true;
            std::uint32_t seed = 1;
            while (conquest::startingRank(seed) != PilotRank::Veteran) ++seed;
            conquest::board(wingman, conquest::recruit(CrewRole::Captain, seed), 0);
            plan.fleet.push_back(wingman);
            const auto enemy = conquest::crewedShip({1, 0, 1.0f, PilotRank::Rookie}, 1);
            plan.hostileShips = {enemy};
            World world(World::Mode::Server);
            ConquestCombatScenario scenario(world, plan);
            scenario.load();
            AssertThat(int(scenario.playerShip()->pilotMarks()), Equals(0));
            AssertThat(int(scenario.ship(1)->pilotMarks()), Equals(3));
            AssertThat(int(scenario.ship(2)->pilotMarks()), Equals(1));
            const auto task = std::dynamic_pointer_cast<FightTask>(scenario.ship(1)->character()->task());
            AssertThat(task->shooting().skill().accuracy, Equals(PilotProfile::of(PilotRank::Veteran).accuracy));
        });
    });
});
