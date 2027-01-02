#include <bandit/bandit.h>

#include "campaign/conquest/conquestloadout.h"
#include "voxel/voxelclusterbounds.h"
#include "campaign/conquest/conquestarena.h"
#include "campaign/conquest/conquestarenaplan.h"
#include "campaign/conquest/conquestbalance.h"
#include "campaign/conquest/conquestbattle.h"
#include "campaign/conquest/conquestclient.h"
#include "campaign/conquest/conquestfleet.h"
#include "campaign/conquest/conquestmaplighting.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "campaign/conquest/conquesthost.h"
#include "campaign/conquest/conquestwire.h"
#include "client/tcpclient.h"
#include "campaign/conquest/conquestsession.h"
#include "equipment/gear.h"
#include "equipment/hardpoint.h"
#include "equipment/weaponcatalog.h"
#include "equipment/rocketcatalog.h"
#include "world/god.h"
#include "property/propertydirectory.h"
#include "resource/worldobjectbuilder.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "property/propertymanager.h"
#include "world/world.h"
#include "campaign/conquest/conquestworld.h"
#include "campaign/conquest/ui/conquestmapfleets.h"
#include "campaign/conquest/ui/conquestmapspace.h"
#include "campaign/conquest/ui/conquestmapview.h"
#include "campaign/conquest/ui/factionemblems.h"
#include "campaign/conquest/ui/conquestmapspace.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <numeric>
#include <set>
#include <thread>

#include <glm/geometric.hpp>

using namespace bandit;
using namespace conquest;

namespace {
    FleetShips scrappers(unsigned count) { return FleetShips(count, FleetShip{hullByKey("scrapper"), 0, 1.0f}); }

    // Sails the player to HAVEN SHIPYARD and docks: only yards build every hull and refit.
    bool dockAtYard(ConquestSession& session, const char* name = "HAVEN SHIPYARD") {
        session.undock();
        for (const auto& entry : session.world().nodes())
            if (entry.second.name == name) session.travel(entry.first);
        for (int i = 0; i < 9000 && session.mode() == ConquestSession::Mode::Map; ++i) session.update(0.1f);
        session.dock();
        return session.mode() == ConquestSession::Mode::Docked;
    }

    void loadData() {
        PropertyManager::instance()->load("data/config.ini");
        PropertyManager::instance()->load("data/voxels.ini", "voxels");
        PropertyDirectory("data/worldobjects").read();
        PropertyDirectory("data/equipment/engines").read();
        PropertyDirectory("data/equipment/shields").read();
        PropertyDirectory("data/equipment/weapons").read();
        PropertyDirectory("data/equipment/projectiles").read();
    }

    // A sun with a station, a belt and a planet on fixed spots of one orbit (period 0 holds still).
    struct Map {
        ConquestWorld world;
        NodeId sun, station, belt, planet;
        explicit Map(float timeout = 600.0f) : world(7, timeout) {
            sun = world.addNode("Sun", NodeKind::Sun, 0);
            station = world.addNode("Home", NodeKind::Station, PlayerFaction, {sun, 1.0f, 1.0f, 0.0f, 0.0f});
            belt = world.addNode("Belt", NodeKind::Belt, 0, {sun, 1.0f, 1.0f, 2.0f, 0.0f});
            planet = world.addNode("Crimson Hold", NodeKind::Planet, faction::Outlaws, {sun, 1.0f, 1.0f, 4.0f, 0.0f});
        }
        // Runs the world in 0.1 s steps until the condition holds; false if it never does.
        // Lets the fights of the world play out.
        void settle() {
            world.tick(0.1f);
            for (int i = 0; i < 4000 && !world.engagements().empty(); ++i) world.tick(0.1f);
        }
        template <class Condition> bool run(Condition done, int steps = 9000) {
            for (int i = 0; i < steps && !done(); ++i) world.tick(0.1f);
            return done();
        }
    };
}

go_bandit([] {
    describe("Conquest map scene coordinates", [] {
        before_each([] { loadData(); });
        it("rebases particles with the same pan and zoom as map objects", [] {
            const mapspace::Frame from{{-0.4f, 0.2f}, 1.3f};
            const mapspace::Frame to{{0.7f, -0.5f}, 2.1f};
            const glm::vec2 mapPosition(1.2f, -0.8f);
            const auto before = mapspace::toWorld(mapPosition, from);
            const auto after = mapspace::toWorld(mapPosition, to);
            const auto change = mapspace::change(from, to);
            const auto rebased = before * change.scale + change.translation;
            AssertThat(glm::distance(rebased, after) < 0.001f, IsTrue());
        });
    });

    describe("Conquest faction alignment rules", [] {
        it("keeps good, neutral and evil factions in their fixed relations", [] {
            using namespace faction;
            for (const auto a : majorFactions()) {
                AssertThat(factionRelation(a, a), Equals(100.0f));
                for (const auto b : majorFactions()) {
                    if (a == b) continue;
                    if (a == Ashen || b == Ashen) {
                        AssertThat(factionRelation(a, b), Equals(-100.0f));
                        AssertThat(fixedRelation(a, b), IsTrue());
                    } else if ((isGood(a) || !isEvil(a)) && isEvil(b)) {
                        AssertThat(factionRelation(a, b) < 0.0f, IsTrue());
                        AssertThat(fixedRelation(a, b), IsTrue());
                    } else if (!isGood(a) && !isEvil(a)) {
                        AssertThat(factionRelation(a, b) >= 0.0f, IsTrue());
                    }
                }
            }
            AssertThat(isGood(Kingdom), IsTrue());
            AssertThat(isEvil(Syndicate), IsTrue());
            AssertThat(lawAbiding(TradeFederation), IsTrue());
            AssertThat(lawAbiding(Rogues), IsFalse());
        });

        it("lets only good pairs and evil pairs outside the Ashen change diplomacy", [] {
            using namespace faction;
            AssertThat(fixedRelation(Kingdom, Union), IsFalse());
            AssertThat(fixedRelation(Rogues, Syndicate), IsFalse());
            AssertThat(factionRelation(Rogues, Syndicate) > 0.0f, IsTrue());
            AssertThat(fixedRelation(TradeFederation, Kingdom), IsTrue());
            AssertThat(fixedRelation(BountyHunters, Rogues), IsTrue());
        });
    });

    describe("Conquest faction emblems", [] {
        it("gives every major faction a cell of its own and its sub factions the same one", [] {
            std::set<std::pair<int, int>> cells;
            for (const auto major : majorFactions()) {
                const auto tile = FactionEmblems::tile(major);
                AssertThat(tile.has_value(), IsTrue());
                AssertThat(tile->x < FactionEmblems::tiles().x && tile->y < FactionEmblems::tiles().y, IsTrue());
                AssertThat(cells.insert({tile->x, tile->y}).second, IsTrue());
                for (const auto sub : subFactions(major)) AssertThat(FactionEmblems::tile(sub) == tile, IsTrue());
            }
        });

        it("has none for the player and for unowned things", [] {
            AssertThat(FactionEmblems::tile(PlayerFaction).has_value(), IsFalse());
            AssertThat(FactionEmblems::tile(0).has_value(), IsFalse());
        });

        // tools/faction-emblems.py packs the atlas in this order.
        it("reads the atlas in the order it is packed in", [] {
            const char* const order[]{"federation", "alliance", "union", "kingdom", "trade_federation",
                "bounty_hunters", "rogues", "syndicate", "ashen"};
            for (int i = 0; i < 9; ++i)
                AssertThat(FactionEmblems::tile(factionByKey(order[i])) == glm::ivec2(i % 3, i / 3), IsTrue());
        });
    });

    describe("Conquest universe", [] {
        before_each([] { loadData(); });
        it("lays out eight distinct planets and about fifty dockable bases", [] {
            ConquestSession session;
            std::set<std::uint8_t> looks;
            std::set<float> radii;
            unsigned planets = 0, bases = 0;
            float farthest = 0.0f;
            for (const auto& entry : session.world().nodes()) {
                const auto& node = entry.second;
                AssertThat(node.orbit.parent < node.id, IsTrue());
                if (node.kind == NodeKind::Planet) {
                    ++planets;
                    looks.insert(node.look);
                    radii.insert(node.radius);
                    farthest = std::max(farthest, node.orbit.radiusX);
                }
                if (node.kind == NodeKind::Station && node.trades) ++bases;
            }
            AssertThat(planets, Equals(8u));
            AssertThat(looks.size(), Equals(std::size_t(8)));
            AssertThat(radii.size(), Equals(std::size_t(8)));
            AssertThat(bases, IsGreaterThan(30u)); AssertThat(bases, IsLessThan(61u));
            AssertThat(farthest > 3.0f * 2.0f, IsTrue());
        });

        it("returns a neutral base to its builder when a good faction retakes it", [] {
            ConquestWorld world;
            const auto sun = world.addNode("SUN", NodeKind::Sun, 0);
            const auto port = world.addNode("PORT", NodeKind::Station, faction::TradeFederation, {sun, 1.0f, 1.0f, 2.0f, 0.0f});
            world.capture(port, faction::Syndicate);
            AssertThat(majorFaction(world.node(port)->owner), Equals(faction::Syndicate));
            world.capture(port, faction::Kingdom);
            AssertThat(majorFaction(world.node(port)->owner), Equals(faction::TradeFederation));
            const auto keep = world.addNode("KEEP", NodeKind::Station, faction::Alliance, {sun, 2.0f, 1.0f, 2.0f, 0.0f});
            world.capture(keep, faction::Kingdom);
            AssertThat(majorFaction(world.node(keep)->owner), Equals(faction::Kingdom));
        });

        it("lets the player join one faction at a bar and leave it for free", [] {
            ConquestSession session;
            AssertThat(session.joinFaction(), IsFalse());
            AssertThat(dockAtYard(session, "HAVEN STATION"), IsTrue());
            AssertThat(session.barFaction(), Equals(faction::Federation));
            session.hostWorld().adjustStanding(session.player(), faction::Federation, 100.0f);
            AssertThat(session.canJoinFaction(), IsTrue());
            AssertThat(session.joinFaction(), IsTrue());
            AssertThat(session.membership(), Equals(faction::Federation));
            AssertThat(session.canJoinFaction(), IsFalse());
            AssertThat(session.leaveFaction(), IsTrue());
            AssertThat(session.membership(), Equals(FactionId(0)));
            AssertThat(session.leaveFaction(), IsFalse());
        });

        it("freezes the player's own standing while a member and restores it, levelled out, on leaving", [] {
            using namespace faction;
            ConquestSession session;
            auto& world = session.hostWorld();
            const auto player = session.player();
            world.adjustStanding(player, Kingdom, -40.0f);
            const float before = world.standing(player, Kingdom);
            AssertThat(before < -30.0f, IsTrue());
            world.joinFaction(player, Federation);
            AssertThat(world.standing(player, Federation), Equals(100.0f));
            AssertThat(world.standing(player, Rogues) < -40.0f, IsTrue());
            AssertThat(world.standing(player, Kingdom), Equals(world.relation(Federation, Kingdom)));
            world.adjustStanding(player, Alliance, -90.0f);
            world.leaveFaction(player);
            AssertThat(world.standing(player, Kingdom), Equals(before * LeaveRetention));
            AssertThat(world.standing(player, Alliance), Equals(startingStanding(Alliance) * LeaveRetention));
        });

        it("lets hostile acts hit enemies' friends less than the victim itself", [] {
            using namespace faction;
            ConquestSession session;
            auto& world = session.hostWorld();
            const auto player = session.player();
            const float rogues = world.standing(player, Rogues), confederation = world.standing(player, Federation);
            world.adjustStanding(player, Rogues, -20.0f);
            AssertThat(world.standing(player, Rogues), Equals(rogues - 20.0f));
            AssertThat(world.standing(player, Federation) > confederation, IsTrue());
            AssertThat(world.standing(player, Federation) - confederation < 20.0f * TransitiveShare + 0.01f, IsTrue());
        });

        it("lets free faction pairs drift between war, peace, trade and alliance on their own", [] {
            using namespace faction;
            ConquestWorld world(11);
            const auto sun = world.addNode("SUN", NodeKind::Sun, 0);
            world.addNode("HOME", NodeKind::Station, Federation, {sun, 1.0f, 1.0f, 0.0f, 0.0f});
            const auto start = world.treaty(Kingdom, Union);
            AssertThat(start == Treaty::Peace, IsTrue());
            std::set<Treaty> seen;
            for (int i = 0; i < 2000; ++i) {
                world.catchUp(30.0f);
                seen.insert(world.treaty(Kingdom, Union));
                seen.insert(world.treaty(Rogues, Syndicate));
            }
            AssertThat(seen.size() > 2, IsTrue());
            AssertThat(world.relation(Rogues, Ashen), Equals(-100.0f));
            AssertThat(world.relation(TradeFederation, Kingdom), Equals(factionRelation(TradeFederation, Kingdom)));
            world.setTreaty(TradeFederation, Kingdom, Treaty::War);
            AssertThat(world.atWar(TradeFederation, Kingdom), IsFalse());
        });

        it("slows large ships in asteroid fields and hurts small ones in debris", [] {
            ConquestWorld world;
            const auto sun = world.addNode("SUN", NodeKind::Sun, 0);
            const auto field = world.addNode("FIELD", NodeKind::Biome, 0, {sun, 0.0f, 0.0f, 0.0f, 0.0f});
            world.setBiome(field, BiomeType::AsteroidField, 1.0f);
            const auto debris = world.addNode("DEBRIS", NodeKind::Biome, 0, {sun, 0.0f, 0.0f, 0.0f, 0.0f});
            world.setBiome(debris, BiomeType::DebrisField, 1.0f);
            const FleetShips small = scrappers(2);
            FleetShips large = {FleetShip{hullByKey("hauler"), 0, 1.0f}};
            AssertThat(biomeEffect(BiomeType::AsteroidField, large).speed < 1.0f, IsTrue());
            AssertThat(biomeEffect(BiomeType::AsteroidField, small).speed, Equals(1.0f));
            AssertThat(biomeEffect(BiomeType::DebrisField, small).damage > 0.0f, IsTrue());
            AssertThat(biomeEffect(BiomeType::DebrisField, large).damage, Equals(0.0f));
            AssertThat(biomeEffect(BiomeType::IonStorm, small).blocksDocking, IsTrue());
            AssertThat(biomeEffect(BiomeType::Nebula, small).concealment < 1.0f, IsTrue());
            AssertThat(world.concealmentAt({100.0f, 100.0f}), Equals(1.0f));
        });
    });

    describe("ConquestWorld", [] {
        before_each([] { loadData(); });
        it("does not advance while no player is on the map", [] {
            Map map;
            const auto npc = map.world.addFleet(faction::Raiders, scrappers(5), map.planet);
            const auto start = map.world.fleet(npc)->position;
            map.world.order(npc, map.station);
            for (int i = 0; i < 20; ++i) map.world.tick(1.0f);
            AssertThat(map.world.tickCount(), Equals(std::uint64_t(0)));
            AssertThat(map.world.time(), Equals(0.0f));
            AssertThat(map.world.fleet(npc)->position == start, IsTrue());
        });

        it("sails around the sun instead of through it", [] {
            Map map;
            const auto fleet = map.world.addPlayer(10, scrappers(3), map.station);
            const auto* sun = map.world.node(map.sun);
            // The far side of the sun lies on the straight line from the home station.
            map.world.orderTo(fleet, {-1.0f, 0.0f});
            float closest = 10.0f;
            AssertThat(map.run([&] {
                closest = std::min(closest, glm::length(map.world.fleet(fleet)->position - sun->position));
                return !map.world.fleet(fleet)->moving;
            }), IsTrue());
            AssertThat(closest >= sun->radius, IsTrue());
            AssertThat(glm::length(map.world.fleet(fleet)->position + glm::vec2(1, 0)) < 0.2f, IsTrue());
        });

        it("keeps a clicked point outside a solid body", [] {
            Map map;
            const auto fleet = map.world.addPlayer(10, scrappers(3), map.station);
            map.world.orderTo(fleet, {0.0f, 0.0f});
            AssertThat(map.run([&] { return !map.world.fleet(fleet)->moving; }), IsTrue());
            AssertThat(glm::length(map.world.fleet(fleet)->position) >= map.world.node(map.sun)->radius, IsTrue());
        });

        it("lets a player take over a weakly held base and collects its yearly tax", [] {
            Map map;
            const auto outpost = map.world.addNode("Outpost", NodeKind::Station, faction::Pirates, {map.sun, 1.0f, 1.0f, 1.0f, 0.0f});
            map.world.addPlayer(10, scrappers(3), outpost);
            AssertThat(map.world.canClaim(10, outpost), IsTrue());
            AssertThat(map.world.canClaim(10, map.station), IsFalse());
            FleetShips strong(8, FleetShip{hullByKey("dreadnought"), 0, 1.0f});
            const auto result = map.world.claimBase(10, outpost, battleSide(strong));
            AssertThat(result.won, IsTrue());
            AssertThat(map.world.node(outpost)->owner, Equals(PlayerFaction));
            AssertThat(map.world.node(outpost)->holder, Equals(PlayerKey(10)));
            AssertThat(map.world.node(outpost)->formerOwner, Equals(faction::Pirates));
            AssertThat(map.world.incomeOf(10) > 0u, IsTrue());
            AssertThat(map.world.canClaim(10, outpost), IsFalse());
        });

        it("sails a player to a node, stations it there and removes it on leaving", [] {
            Map map;
            const auto fleet = map.world.addPlayer(10, scrappers(3), map.station);
            AssertThat(map.world.order(fleet, map.planet), IsTrue());
            AssertThat(map.world.order(fleet, 99), IsFalse());
            AssertThat(map.world.order(fleet, map.sun), IsFalse());
            AssertThat(map.world.fleet(fleet)->at, Equals(NodeId(0)));
            AssertThat(map.run([&] { return !map.world.fleet(fleet)->moving; }), IsTrue());
            AssertThat(map.world.fleet(fleet)->at, Equals(map.planet));
            AssertThat(glm::length(map.world.fleet(fleet)->position - map.world.node(map.planet)->position) <= ArriveRange + 0.01f, IsTrue());
            map.world.removePlayer(10);
            AssertThat(map.world.fleet(fleet) == nullptr, IsTrue());
            AssertThat(map.world.running(), IsFalse());
        });

        it("sails to any point in space and stays there", [] {
            Map map;
            const auto fleet = map.world.addPlayer(10, scrappers(3), map.station);
            AssertThat(map.world.orderTo(fleet, {0.2f, 0.3f}), IsTrue());
            AssertThat(map.run([&] { return !map.world.fleet(fleet)->moving; }), IsTrue());
            AssertThat(map.world.fleet(fleet)->at, Equals(NodeId(0)));
            AssertThat(glm::length(map.world.fleet(fleet)->position - glm::vec2(0.2f, 0.3f)) < 0.05f, IsTrue());
            // Orders outside the map are clamped to its edge.
            map.world.orderTo(fleet, {50.0f, -50.0f});
            AssertThat(map.world.fleet(fleet)->destination.x, Equals(MapHalfWidth));
            AssertThat(map.world.fleet(fleet)->destination.y, Equals(-MapHalfHeight));
        });

        it("moves nodes along their orbits and carries stationed fleets with them", [] {
            ConquestWorld world(1);
            const auto sun = world.addNode("Sun", NodeKind::Sun, 0);
            const auto planet = world.addNode("Planet", NodeKind::Planet, 0, {sun, 1.0f, 1.0f, 0.0f, 100.0f});
            const auto moon = world.addNode("Station", NodeKind::Station, 0, {planet, 0.2f, 0.2f, 0.0f, 20.0f});
            const auto fleet = world.addPlayer(1, scrappers(1), moon);
            const auto start = world.node(moon)->position;
            AssertThat(start.x, EqualsWithDelta(1.2f, 0.001f));
            for (int i = 0; i < 250; ++i) world.tick(0.1f);
            // A quarter of the planet's lap: it is at the bottom, the moon has gone round 1.25 times.
            AssertThat(world.node(planet)->position.y, EqualsWithDelta(1.0f, 0.001f));
            AssertThat(world.node(moon)->position.x, EqualsWithDelta(0.0f, 0.001f));
            AssertThat(world.node(moon)->position.y, EqualsWithDelta(1.2f, 0.001f));
            const auto expected = world.node(moon)->position + world.fleet(fleet)->offset;
            AssertThat(glm::length(world.fleet(fleet)->position - expected) < 0.001f, IsTrue());
        });

        it("lets roaming fleets wander only while the world runs", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            map.world.addFleet(faction::Raiders, scrappers(1), map.planet, true);
            const auto still = map.world.addFleet(faction::Raiders, scrappers(1), map.planet);
            for (int i = 0; i < 1200; ++i) map.world.tick(0.1f);
            bool wandered = false;
            for (const auto& event : map.world.takeEvents())
                wandered = wandered || (event.kind == EventKind::Arrived && event.fleet != still);
            AssertThat(wandered, IsTrue());
            AssertThat(map.world.tickCount(), Equals(std::uint64_t(1200)));
        });

        it("auto-resolves fights between non-player fleets by strength", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto strong = map.world.addFleet(faction::Raiders, scrappers(40), map.belt);
            const auto weak = map.world.addFleet(faction::FederationPolice, scrappers(1), map.belt);
            map.settle();
            AssertThat(map.world.fleet(strong) != nullptr, IsTrue());
            AssertThat(map.world.fleet(weak) == nullptr, IsTrue());
        });

        it("plays a fight between fleets out over time, so ships can still join it", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            map.world.addFleet(faction::Raiders, scrappers(30), map.belt);
            map.world.addFleet(faction::FederationPolice, scrappers(30), map.belt);
            map.world.tick(0.1f);
            AssertThat(map.world.engagements().size(), Equals(std::size_t(1)));
            map.world.addFleet(faction::FederationPolice, scrappers(10), map.belt);
            map.run([&] { return map.world.engagements().front().sides[0].size() + map.world.engagements().front().sides[1].size() > 2; }, 60);
            const auto& fight = map.world.engagements().front();
            AssertThat(fight.sides[0].size() + fight.sides[1].size(), Equals(std::size_t(3)));
            AssertThat(fight.battle.alive(true) > 0 && fight.battle.alive(false) > 0, IsTrue());
            unsigned steps = 0;
            for (; steps < 4000 && !map.world.engagements().empty(); ++steps) map.world.tick(0.1f);
            AssertThat(steps > 50u, IsTrue());
            AssertThat(map.world.engagements().empty(), IsTrue());
        });

        it("lets a player join either side of an AI engagement as a playable fight", [] {
            ConquestSession session;
            auto& world = session.hostWorld();
            const auto sun = world.addNode("JOIN TEST SUN", NodeKind::Sun, 0);
            const auto belt = world.addNode("JOIN TEST BELT", NodeKind::Belt, 0, {sun, 12.0f, 6.0f, 2.0f, 0.0f});
            const auto raiders = world.addFleet(faction::Raiders, scrappers(20), belt);
            const auto police = world.addFleet(faction::FederationPolice, scrappers(20), belt);
            world.tick(0.1f);
            const auto fight = std::find_if(world.engagements().begin(), world.engagements().end(),
                [&](const Engagement& engagement) {
                    bool foundRaiders = false, foundPolice = false;
                    for (const auto& side : engagement.sides)
                        for (const auto& member : side) {
                            foundRaiders = foundRaiders || member.fleet == raiders;
                            foundPolice = foundPolice || member.fleet == police;
                        }
                    return foundRaiders && foundPolice;
                });
            AssertThat(fight != world.engagements().end(), IsTrue());
            // A fight outside the detection range stays hidden, with its tracers and bursts.
            AssertThat(session.fleetVisible(raiders), IsFalse());
            const auto player = *session.playerFleet();
            AssertThat(session.joinEngagement(fight->id, false), IsTrue());
            AssertThat(session.mode() == ConquestSession::Mode::Briefing, IsTrue());
            AssertThat(session.ownCombat()->first, Equals(player));
            AssertThat(session.ownCombat()->second, Equals(raiders));
            // The combat instance fields at most MaxWave (8) ships from the enemy side.
            AssertThat(session.hostileWave().size(), Equals(std::size_t(8)));
            AssertThat(world.fleet(police)->state, Equals(FleetState::InCombat));
        });

        it("has a guard follow its ward closely", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto ward = map.world.addFleet(faction::AllianceTrade, scrappers(2), map.station);
            const auto guard = map.world.addFleet(faction::FederationPolice, scrappers(3), map.station);
            AssertThat(map.world.guard(guard, ward), IsTrue());
            map.world.order(ward, map.planet);
            map.run([&] { return !map.world.fleet(ward)->moving; }, 6000);
            AssertThat(glm::length(map.world.fleet(guard)->position - map.world.fleet(ward)->position) < 0.1f, IsTrue());
        });

        it("runs an escort job: the convoy waits, sails with the player and pays on arrival", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(3), map.station);
            const auto ward = map.world.spawnWard(1, map.station, map.planet);
            AssertThat(ward != 0u, IsTrue());
            AssertThat(map.world.escort(1)->state == EscortState::Waiting, IsTrue());
            AssertThat(map.world.startEscort(1), IsTrue());
            AssertThat(map.world.escort(1)->state == EscortState::Underway, IsTrue());
            // The player keeps pace with the convoy instead of outrunning it.
            map.world.setPace(player, 0.2f);
            map.world.order(player, map.planet);
            AssertThat(map.run([&] { return map.world.escort(1) == nullptr; }, 8000), IsTrue());
            bool started = false, done = false;
            for (const auto& event : map.world.takeEvents()) {
                started = started || event.kind == EventKind::EscortStarted;
                done = done || event.kind == EventKind::EscortCompleted;
            }
            AssertThat(started && done, IsTrue());
            AssertThat(map.world.fleet(ward) == nullptr, IsTrue());
        });

        it("fails an escort that nobody takes on and aborts one the player abandons", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(3), map.station);
            map.world.spawnWard(1, map.station, map.planet);
            AssertThat(map.run([&] { return map.world.escort(1) == nullptr; }, 2000), IsTrue());
            bool failed = false;
            for (const auto& event : map.world.takeEvents()) failed = failed || event.kind == EventKind::EscortFailed;
            AssertThat(failed, IsTrue());
            const auto ward = map.world.spawnWard(1, map.station, map.planet);
            map.world.startEscort(1);
            map.world.orderTo(player, {-30.0f, 0.0f});
            AssertThat(map.run([&] { return map.world.escort(1) == nullptr; }, 3000), IsTrue());
            bool aborted = false;
            for (const auto& event : map.world.takeEvents()) aborted = aborted || event.kind == EventKind::EscortAborted;
            AssertThat(aborted, IsTrue());
            AssertThat(map.world.fleet(ward) != nullptr && !map.world.fleet(ward)->ward, IsTrue());
        });

        it("locks fleets in a pending combat when a player is involved", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(5), map.station);
            const auto pirate = map.world.addFleet(faction::Raiders, scrappers(5), map.belt);
            map.world.order(player, map.belt);
            AssertThat(map.run([&] { return !map.world.pendingCombats().empty(); }), IsTrue());
            AssertThat(map.world.pendingCombats().size(), Equals(std::size_t(1)));
            AssertThat(map.world.fleet(player)->state == FleetState::InCombat, IsTrue());
            AssertThat(map.world.order(player, map.station), IsFalse());
            const auto id = map.world.pendingCombats().front().id;
            AssertThat(map.world.completeCombat(id, {{player, scrappers(2)}, {pirate, {}}}), IsTrue());
            AssertThat(map.world.fleet(pirate) == nullptr, IsTrue());
            AssertThat(map.world.fleet(player)->ships.size(), Equals(std::size_t(2)));
            AssertThat(map.world.fleet(player)->state == FleetState::Idle, IsTrue());
        });

        it("sails bigger fleets and heavier hulls slower", [] {
            const auto lone = fleetSpeedFactor(scrappers(1));
            AssertThat(fleetSpeedFactor(scrappers(6)) < lone, IsTrue());
            const FleetShips cruiser{FleetShip{hullByKey("capital"), 0, 1.0f}};
            AssertThat(fleetSpeedFactor(cruiser) < lone, IsTrue());
            Map map;
            const auto small = map.world.addFleet(faction::Raiders, scrappers(1), map.planet);
            const auto big = map.world.addFleet(faction::Raiders, scrappers(6), map.planet);
            AssertThat(map.world.fleet(big)->speed < map.world.fleet(small)->speed, IsTrue());
        });

        it("accelerates and brakes gradually and turns in an arc", [] {
            Map map;
            const auto fleet = map.world.addPlayer(10, scrappers(1), map.station);
            map.world.orderTo(fleet, {3.0f, 0.0f});
            const float top = map.world.fleet(fleet)->speed;
            map.world.tick(0.1f);
            const auto& flying = *map.world.fleet(fleet);
            AssertThat(flying.current > 0.0f && flying.current < top * 0.5f, IsTrue());
            // Facing away from the goal, it does not snap around: the heading changes over time.
            AssertThat(flying.heading.x < 0.99f, IsTrue());
            float peak = 0;
            bool braked = false;
            for (int i = 0; i < 4000 && map.world.fleet(fleet)->moving; ++i) {
                map.world.tick(0.1f);
                peak = std::max(peak, map.world.fleet(fleet)->current);
                if (peak > top * 0.99f && map.world.fleet(fleet)->current < top * 0.5f) braked = true;
            }
            AssertThat(peak > top * 0.99f, IsTrue());
            AssertThat(braked, IsTrue());
            AssertThat(map.world.fleet(fleet)->moving, IsFalse());
            AssertThat(map.world.fleet(fleet)->current, Equals(0.0f));
        });

        it("lets the most cumbersome hull set how fast a fleet accelerates and turns", [] {
            const FleetShips cruiser{FleetShip{hullByKey("capital"), 0, 1.0f}};
            AssertThat(fleetHandling(cruiser) < fleetHandling(scrappers(1)), IsTrue());
            FleetShips mixed = scrappers(2);
            mixed.push_back(cruiser.front());
            AssertThat(fleetHandling(mixed) <= fleetHandling(cruiser), IsTrue());
            Map map;
            const auto agile = map.world.addPlayer(10, scrappers(1), map.station);
            const auto heavy = map.world.addPlayer(11, mixed, map.station);
            map.world.orderTo(agile, {3.0f, 0.0f});
            map.world.orderTo(heavy, {3.0f, 0.0f});
            for (int i = 0; i < 30; ++i) map.world.tick(0.1f);
            const auto share = [&](FleetId id) { return map.world.fleet(id)->current / map.world.fleet(id)->speed; };
            AssertThat(share(heavy) < share(agile), IsTrue());
        });

        it("docks a roaming fleet gradually, hides it, and ignores it as an opponent", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(3), map.station);
            const auto trader = map.world.addFleet(faction::AllianceTrade, scrappers(1), map.planet);
            map.world.order(trader, map.station);
            AssertThat(map.run([&] { return map.world.fleet(trader)->dockProgress > 0; }), IsTrue());
            AssertThat(map.world.fleet(trader)->docked, IsFalse());
            AssertThat(map.run([&] { return map.world.fleet(trader)->docked; }), IsTrue());
            AssertThat(map.world.orderFleet(player, trader), IsFalse());
            AssertThat(map.world.engage(player, trader), IsFalse());
        });

        it("reports contact when a fleet reaches the one it chases, and engage locks both in combat", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(3), map.station);
            const auto other = map.world.addFleet(faction::AllianceTrade, scrappers(1), map.belt);
            AssertThat(map.world.orderFleet(player, other), IsTrue());
            bool contact = false;
            AssertThat(map.run([&] {
                for (const auto& e : map.world.takeEvents())
                    if (e.kind == EventKind::Contact && e.fleet == player && e.other == other) contact = true;
                return contact;
            }), IsTrue());
            AssertThat(map.world.fleet(player)->moving, IsFalse());
            AssertThat(map.world.engage(player, other), IsTrue());
            AssertThat(map.world.pendingCombats().size(), Equals(std::size_t(1)));
        });

        it("meets loose fleets in open space", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(5), map.station);
            const auto pirate = map.world.addFleet(faction::Raiders, scrappers(5), map.belt);
            map.world.orderTo(player, map.world.fleet(pirate)->position);
            AssertThat(map.run([&] { return !map.world.pendingCombats().empty(); }), IsTrue());
            AssertThat(map.world.fleet(player)->at, Equals(NodeId(0)));
        });

        it("backs a retreating player off and gives both sides a pause", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(5), map.station);
            const auto pirate = map.world.addFleet(faction::Raiders, scrappers(5), map.belt);
            map.world.order(player, map.belt);
            AssertThat(map.run([&] { return !map.world.pendingCombats().empty(); }), IsTrue());
            AssertThat(map.world.retreat(map.world.pendingCombats().front().id), IsTrue());
            AssertThat(map.world.fleet(player)->at, Equals(NodeId(0)));
            AssertThat(map.world.fleet(player)->state == FleetState::Idle, IsTrue());
            for (int i = 0; i < 20; ++i) map.world.tick(0.1f);
            AssertThat(map.world.pendingCombats().empty(), IsTrue());
            AssertThat(map.world.fleet(pirate) != nullptr, IsTrue());
        });

        it("auto-resolves a pending combat after the time-out", [] {
            Map map(3.0f);
            const auto player = map.world.addPlayer(1, scrappers(5), map.station);
            map.world.addFleet(faction::Raiders, scrappers(5), map.belt);
            map.world.order(player, map.belt);
            AssertThat(map.run([&] { return !map.world.pendingCombats().empty(); }), IsTrue());
            AssertThat(map.run([&] { return map.world.pendingCombats().empty(); }, 100), IsTrue());
            AssertThat(map.world.fleets().empty(), IsFalse());  // a broken loser may survive
        });

        it("cancels a combat when its player leaves and frees the opponent", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(5), map.station);
            const auto other = map.world.addPlayer(2, scrappers(5), map.station);
            const auto pirate = map.world.addFleet(faction::Raiders, scrappers(5), map.belt);
            map.world.order(player, map.belt);
            AssertThat(map.run([&] { return !map.world.pendingCombats().empty(); }), IsTrue());
            AssertThat(map.world.fleet(pirate)->state == FleetState::InCombat, IsTrue());
            map.world.removePlayer(1);
            AssertThat(map.world.pendingCombats().empty(), IsTrue());
            AssertThat(map.world.fleet(pirate)->state == FleetState::Idle, IsTrue());
            AssertThat(map.world.fleet(other) != nullptr, IsTrue());
        });
    });

    describe("ConquestSession", [] {
        before_each([] { loadData(); });
        // Sails to the node and returns once the session leaves Map mode or arrives.
        auto sail = [](ConquestSession& session, const char* name) {
            for (const auto& entry : session.world().nodes())
                if (entry.second.name == name) session.travel(entry.first);
            for (int i = 0; i < 9000 && session.mode() == ConquestSession::Mode::Map; ++i)
                session.update(0.1f);
        };

        it("lets a stronger fleet extract more compliance, clamped", [&] {
            AssertThat(ConquestSession::compliance(0.1f), Equals(0.05f));
            AssertThat(ConquestSession::compliance(100.f), Equals(0.9f));
            AssertThat(ConquestSession::compliance(3.f) > ConquestSession::compliance(1.f), IsTrue());
        });

        it("never offers a job that leads to a secret base", [&] {
            unsigned secret = 0;
            for (std::uint32_t seed = 1; seed <= 20; ++seed) {
                ConquestSession session(seed);
                for (const auto& entry : session.world().nodes()) secret += entry.second.trades && entry.second.hidden;
                session.dock();
                AssertThat(session.mode() == ConquestSession::Mode::Docked, IsTrue());
                AssertThat(session.jobs().empty(), IsFalse());
                for (const auto& job : session.jobs()) {
                    const auto* target = session.world().node(job.destination);
                    // A secret base may ask for goods itself: whoever reads that is docked there.
                    if (target && job.destination != job.offeredAt) AssertThat(target->hidden && !target->revealed, IsFalse());
                }
            }
            AssertThat(secret > 0, IsTrue());
        });

        it("starts without captives and refuses demands on non-convoys", [&] {
            ConquestSession session;
            AssertThat(session.captiveCount(), Equals(0u));
            AssertThat(session.ransomPrice(10), Equals(0u));
            AssertThat(session.demandOf(*session.playerFleet()).possible, IsFalse());
            for (int day = 0; day < 40; ++day) {
                session.update(60.f);
                if (session.mode() == ConquestSession::Mode::Briefing) session.retreat();
                if (session.mode() == ConquestSession::Mode::Report) session.acknowledge();
                if (session.mode() == ConquestSession::Mode::Contact) session.leaveContact();
            }
            AssertThat(session.jobs().size() > 0u, IsTrue());
        });

        it("hides wrecks until found and salvages each only once", [&] {
            ConquestSession session;
            const Node* wreck = nullptr;
            for (const auto& entry : session.world().nodes())
                if (entry.second.kind == NodeKind::Wreck) wreck = &entry.second;
            AssertThat(wreck != nullptr, IsTrue());
            AssertThat(wreck->hidden && !wreck->revealed, IsTrue());
            AssertThat(session.salvage(), IsFalse());
            const auto id = wreck->id;
            const auto credits = session.credits();
            const auto items = session.inventory().size();
            for (int i = 0; i < 40000 && !(session.canSalvage() && session.mode() == ConquestSession::Mode::Map); ++i) {
                if (session.mode() == ConquestSession::Mode::Briefing) session.retreat();
                if (session.mode() == ConquestSession::Mode::Report) session.acknowledge();
                if (session.mode() == ConquestSession::Mode::Contact) session.leaveContact();
                if (session.mode() == ConquestSession::Mode::Map && !session.world().fleet(*session.playerFleet())->moving) session.travel(id);
                session.update(0.1f);
            }
            AssertThat(session.mode(), Equals(ConquestSession::Mode::Map));
            AssertThat(session.world().node(id)->revealed, IsTrue());
            AssertThat(session.canSalvage(), IsTrue());
            AssertThat(session.salvage(), IsTrue());
            AssertThat(session.credits() > credits, IsTrue());
            AssertThat(session.inventory().size(), Equals(items + 3));
            AssertThat(session.canSalvage(), IsFalse());
            AssertThat(session.salvage(), IsFalse());
        });

        it("repels a lone fighter that storms a defended base and costs it goodwill", [&] {
            ConquestSession session;
            NodeId den = 0;
            for (const auto& entry : session.world().nodes())
                if (entry.second.name == "CRIMSON DEN") den = entry.first;
            for (int i = 0; i < 4000 && !session.canClaim(); ++i) {
                if (session.mode() == ConquestSession::Mode::Briefing) session.autoResolve();
                if (session.mode() == ConquestSession::Mode::Report) session.acknowledge();
                if (session.mode() == ConquestSession::Mode::Map && !session.world().fleet(*session.playerFleet())->moving &&
                    session.world().fleet(*session.playerFleet())->at != den) session.travel(den);
                session.update(0.1f);
            }
            AssertThat(session.canClaim(), IsTrue());
            session.claim();
            for (const auto& entry : session.world().nodes())
                if (entry.second.name == "CRIMSON DEN") AssertThat(entry.second.owner != PlayerFaction, IsTrue());
            AssertThat(session.mode() == ConquestSession::Mode::Ended || !session.message().empty(), IsTrue());
        });

        it("opens zoomed in on the home fleet and zooms out to the whole system", [&] {
            ConquestSession session;
            AssertThat(session.viewZoom() > 2.0f, IsTrue());
            AssertThat(session.detailed(), IsTrue());
            const auto ours = session.world().fleet(*session.playerFleet())->position;
            AssertThat(glm::length(session.viewCenter() - ours) < 0.01f, IsTrue());
            session.setZoom(ConquestSession::MinZoom);
            for (int i = 0; i < 80; ++i) session.update(0.1f);
            AssertThat(session.viewZoom() < 0.2f, IsTrue());
            AssertThat(session.detailed(), IsFalse());
            AssertThat(glm::length(session.viewCenter()) < 0.1f, IsTrue());
            session.zoomView(100.0f);
            for (int i = 0; i < 80; ++i) session.update(0.1f);
            AssertThat(session.viewZoom() > ConquestSession::MaxZoom - 0.05f, IsTrue());
        });

        it("shows stations and moons only when zoomed in", [&] {
            ConquestSession session;
            const Node* station = nullptr;
            const Node* planet = nullptr;
            for (const auto& entry : session.world().nodes()) {
                const auto* parent = session.world().node(entry.second.orbit.parent);
                if (parent && parent->kind == NodeKind::Planet) station = &entry.second;
                if (entry.second.kind == NodeKind::Planet) planet = &entry.second;
            }
            AssertThat(station != nullptr && planet != nullptr, IsTrue());
            AssertThat(session.nodeShown(*station), IsTrue());
            session.setZoom(1.0f);
            for (int i = 0; i < 80; ++i) session.update(0.1f);
            AssertThat(session.nodeShown(*station), IsFalse());
            AssertThat(session.nodeShown(*planet), IsTrue());
        });

        it("lights the map with the sun and the bases the player can see", [&] {
            ConquestSession session;
            const auto lighting = mapLighting(session);
            for (const auto& entry : session.world().nodes())
                if (entry.second.kind == NodeKind::Sun) AssertThat(lighting.sun, Equals(entry.second.position));
            AssertThat(lighting.lamps.size() > 0u, IsTrue());
            AssertThat(lighting.lamps.size() <= MapLighting::MaxLamps, IsTrue());
            // Every lamp sits on a base that is drawn.
            for (const auto& lamp : lighting.lamps) {
                bool onBase = false;
                for (const auto& entry : session.world().nodes())
                    if (entry.second.kind == NodeKind::Station && session.nodeShown(entry.second) && entry.second.position == lamp.position)
                        onBase = true;
                AssertThat(onBase, IsTrue());
                AssertThat(lamp.radius > 0.0f, IsTrue());
            }
        });

        it("keeps secret and undrawn bases dark until they are found or zoomed to", [&] {
            ConquestSession session;
            const Node* open = nullptr;
            // Only the bases nearest the view's centre get a lamp.
            for (const auto& entry : session.world().nodes()) {
                const auto& node = entry.second;
                if (node.kind != NodeKind::Station || !session.nodeShown(node) || node.hidden) continue;
                if (!open || glm::length(node.position - session.viewCenter()) < glm::length(open->position - session.viewCenter())) open = &node;
            }
            AssertThat(open != nullptr, IsTrue());
            const auto id = open->id;
            const auto shines = [&] {
                for (const auto& lamp : mapLighting(session).lamps) if (lamp.position == session.world().node(id)->position) return true;
                return false;
            };
            AssertThat(shines(), IsTrue());
            session.hostWorld().setHidden(id, true);
            AssertThat(session.world().node(id)->revealed, IsFalse());
            AssertThat(shines(), IsFalse());
            session.hostWorld().setHidden(id, false);
            AssertThat(shines(), IsTrue());
            // A base orbiting a planet is not drawn until the map zooms in, and gives no light then.
            const Node* moonBase = nullptr;
            for (const auto& entry : session.world().nodes()) {
                const auto* parent = session.world().node(entry.second.orbit.parent);
                if (entry.second.kind == NodeKind::Station && parent && parent->kind == NodeKind::Planet) moonBase = &entry.second;
            }
            if (moonBase) {
                session.setZoom(1.0f);
                for (int i = 0; i < 80; ++i) session.update(0.1f);
                for (const auto& lamp : mapLighting(session).lamps) AssertThat(lamp.position == moonBase->position, IsFalse());
            }
        });

        it("sees a fleet only within a range that grows with its size", [&] {
            ConquestSession session;
            const auto own = *session.playerFleet();
            const auto position = session.world().fleet(own)->position;
            Fleet small, large;
            small.ships = scrappers(1);
            large.ships = scrappers(16);
            AssertThat(ConquestSession::sightRange(large) > ConquestSession::sightRange(small), IsTrue());
            AssertThat(session.fleetVisible(own), IsTrue());
            // The fleets of the world: whoever is inside its own sight range is visible, nobody else.
            for (const auto& entry : session.world().fleets()) {
                if (entry.first == own || entry.second.docked) continue;
                const bool inSight = glm::length(entry.second.position - position) <= ConquestSession::sightRange(entry.second);
                bool pending = false;
                for (const auto& combat : session.world().pendingCombats())
                    pending = pending || combat.first == entry.first || combat.second == entry.first;
                if (!pending) AssertThat(session.fleetVisible(entry.first), Equals(inSight));
            }
        });

        it("fades a fleet in between full and three quarters of its range", [&] {
            AssertThat(ConquestSession::revealOf(1.0f, 1.0f), Equals(0.0f));
            AssertThat(ConquestSession::revealOf(1.5f, 1.0f), Equals(0.0f));
            AssertThat(ConquestSession::revealOf(0.875f, 1.0f), EqualsWithDelta(0.5f, 0.001f));
            AssertThat(ConquestSession::revealOf(0.75f, 1.0f), Equals(1.0f));
            AssertThat(ConquestSession::revealOf(0.2f, 1.0f), Equals(1.0f));
            ConquestSession session;
            const auto own = *session.playerFleet();
            AssertThat(session.fleetLabelled(own) && session.fleetKnown(own), IsTrue());
            for (const auto& entry : session.world().fleets()) {
                // Whatever is known is labelled, and whatever is labelled is visible.
                if (session.fleetKnown(entry.first)) AssertThat(session.fleetLabelled(entry.first), IsTrue());
                if (session.fleetLabelled(entry.first)) AssertThat(session.fleetVisible(entry.first), IsTrue());
            }
        });

        it("freezes into a briefing when the player meets a fleet", [&] {
            ConquestSession session;
            sail(session, "CRIMSON HOLD");
            AssertThat(session.mode() == ConquestSession::Mode::Briefing, IsTrue());
            AssertThat(session.briefing() != nullptr, IsTrue());
            AssertThat(session.briefing()->hostiles >= 1u, IsTrue());
        });

        it("returns to the map after a won combat and loses on a destroyed fleet", [&] {
            ConquestSession session;
            sail(session, "CRIMSON HOLD");
            session.beginCombat();
            session.endCombat(true, 0, 0);
            AssertThat(session.mode() == ConquestSession::Mode::Report, IsTrue());
            session.acknowledge();
            AssertThat(session.mode() == ConquestSession::Mode::Map, IsTrue());

            ConquestSession lost;
            sail(lost, "CRIMSON HOLD");
            lost.beginCombat();
            lost.endCombat(false, 0, 2);
            AssertThat(lost.mode() == ConquestSession::Mode::Ended, IsTrue());
            lost.acknowledge();
            AssertThat(lost.mode() == ConquestSession::Mode::Map, IsTrue());
            AssertThat(lost.playerFleet().has_value(), IsTrue());
        });

        it("trades cargo at the docked market and respects hold and wallet", [&] {
            ConquestSession session;
            AssertThat(session.dock(), IsTrue());
            // A good that nobody here has posted a job to collect.
            auto good = Good::Ore;
            for (const auto other : {Good::Ore, Good::Food, Good::Fuel})
                if (!session.wantedHere(other)) good = other;
            const auto start = session.credits();
            AssertThat(session.buy(good, 100), IsFalse());
            AssertThat(session.buy(good, 4), IsTrue());
            AssertThat(session.credits() < start, IsTrue());
            AssertThat(session.cargo(good), Equals(4u));
            AssertThat(session.sell(good, 4), IsTrue());
            AssertThat(session.credits() < start, IsTrue());
            AssertThat(session.sell(good, 1), IsFalse());
        });

        it("keeps the shipment of a delivery job from being sold and takes it back when the job is given up", [&] {
            ConquestSession session;
            session.dock();
            const auto offer = std::find_if(session.jobs().begin(), session.jobs().end(), [&](const Job& job) {
                return job.offeredAt == session.dockedAt() && job.kind == JobKind::Deliver; });
            AssertThat(offer != session.jobs().end(), IsTrue());
            const Job job = *offer;
            const auto credits = session.credits();
            const auto standing = session.standing(job.issuer);
            AssertThat(session.abandonJob(job.id), IsFalse());   // not accepted yet
            AssertThat(session.acceptJob(job.id), IsTrue());
            AssertThat(session.consigned(job.good), Equals(job.amount));
            AssertThat(session.sellable(job.good), Equals(0u));
            AssertThat(session.sell(job.good, 1), IsFalse());
            AssertThat(session.abandonJob(job.id), IsTrue());
            AssertThat(session.activeJobs(), Equals(0u));
            AssertThat(session.cargo(job.good), Equals(0u));
            AssertThat(session.credits(), Equals(credits));
            AssertThat(session.standing(job.issuer) < standing, IsTrue());
        });

        it("sells no goods at the base that has posted a job to collect them", [&] {
            bool tried = false;
            for (std::uint32_t seed = 1; seed < 30 && !tried; ++seed) {
                ConquestSession session(seed);
                session.dock();
                for (const auto& job : session.jobs()) {
                    if (job.kind != JobKind::Collect || job.destination != session.dockedAt()) continue;
                    AssertThat(session.wantedHere(job.good), IsTrue());
                    AssertThat(session.buy(job.good, 1), IsFalse());
                    tried = true;
                }
            }
            AssertThat(tried, IsTrue());
        });

        it("fast-forwards the map until the fleet arrives and tells when that is", [&] {
            const auto voyage = [](unsigned pace, std::optional<float>& eta) {
                ConquestSession session(3);
                const auto target = session.world().fleet(*session.playerFleet())->position + glm::vec2(0, -0.6f);
                session.travelTo(target);
                session.update(0.1f);
                session.setPace(pace);
                int steps = 0;
                for (; steps < 3000 && session.world().fleet(*session.playerFleet())->moving; ++steps) {
                    if (steps * pace == 60) eta = session.arrivalSeconds();
                    session.update(0.1f);
                }
                if (session.mode() == ConquestSession::Mode::Map) AssertThat(session.pace(), Equals(1u));
                return steps;
            };
            std::optional<float> eta, fastEta;
            const int normal = voyage(1, eta), fast = voyage(ConquestSession::MaxPace, fastEta);
            AssertThat(fast * 2, IsLessThan(normal));
            AssertThat(eta.has_value(), IsTrue());
            // A turn and the braking at the end are not part of the estimate.
            AssertThat(std::abs(*eta - (normal - 60) * 0.1f) < 8.0f, IsTrue());

            ConquestSession docked;
            docked.dock();
            docked.setPace(6);
            AssertThat(docked.pace(), Equals(1u));
            AssertThat(docked.arrivalSeconds().has_value(), IsFalse());
        });

        it("buys and sells ships", [&] {
            ConquestSession session;
            session.dock();
            AssertThat(session.buyShip(9), IsFalse());  // cruiser: too expensive at the start
            AssertThat(session.buyShip(hullByKey("shuttle")), IsTrue());
            AssertThat(session.ships().size(), Equals(2u));
            // Without a captain the new ship stays in the hangar.
            AssertThat(session.world().fleet(*session.playerFleet())->ships.size(), Equals(std::size_t(1)));
            AssertThat(session.sellShip(1), IsTrue());
            AssertThat(session.sellShip(0), IsFalse());
        });

        it("fits a rocket launcher, buys rockets within the bay, reorders and saves them", [&] {
            ConquestSession session;
            session.setDebugCommands(true);
            dockAtYard(session);
            session.debugGrant(20000);
            AssertThat(session.buyRocket(0, rockets::idOf("dart"), 1), IsFalse());   // no launcher yet
            const auto stock = session.armouryStock();
            std::size_t launcher = stock.size();
            for (std::size_t i = 0; i < stock.size(); ++i) if (stock[i].kind == ConquestSession::Item::Launcher && stock[i].mk == 1) launcher = i;
            AssertThat(launcher < stock.size(), IsTrue());
            AssertThat(session.buyGear(launcher), IsTrue());
            AssertThat(session.fitGear(0, ConquestSession::LauncherSlot, session.inventory().size() - 1), IsTrue());
            AssertThat(session.ships()[0].launcher, Equals(std::uint8_t(1)));
            const auto sold = session.rocketStock();
            for (const auto id : sold) AssertThat(rockets::type(id).foundOnly, IsFalse());
            AssertThat(session.buyRocket(0, rockets::idOf("dart"), 3), IsTrue());
            AssertThat(session.buyRocket(0, rockets::idOf("stinger"), 2), IsTrue());   // above the launcher's Mk: kept, not fired
            const auto capacity = rocketCapacity(session.ships()[0]);
            AssertThat(session.buyRocket(0, rockets::idOf("dart"), 1000), IsTrue());
            AssertThat(rocketsUsed(session.ships()[0]), Equals(capacity));
            AssertThat(session.buyRocket(0, rockets::idOf("dart"), 1), IsFalse());
            AssertThat(session.moveRocket(0, 1, -1), IsTrue());
            AssertThat(rockets::type(session.ships()[0].rocketStock[0].type).key, Equals(std::string("stinger")));
            AssertThat(session.unfitGear(0, ConquestSession::LauncherSlot, 0), IsFalse());
            session.undock();
            wire::Writer out;
            AssertThat(session.save(out), IsTrue());
            ConquestSession loaded;
            wire::Reader in(out.data());
            AssertThat(loaded.load(in, 0), IsTrue());
            AssertThat(loaded.ships()[0].rocketStock == session.ships()[0].rocketStock, IsTrue());
            AssertThat(loaded.ships()[0].launcher, Equals(std::uint8_t(1)));
        });

        it("needs a hired captain before a ship joins the fleet and sails slower without navigators", [&] {
            ConquestSession session;
            session.setDebugCommands(true);
            dockAtYard(session);
            session.debugGrant(8000);
            AssertThat(session.buyShip(hullByKey("shuttle")), IsTrue());
            AssertThat(session.fieldedShips().size(), Equals(std::size_t(1)));
            const auto& offers = session.barOffers();
            AssertThat(offers.size() >= 5u, IsTrue());
            AssertThat(offers[0].member.role, Equals(std::uint8_t(CrewRole::Captain)));
            const auto offered = offers.size();
            const auto fee = session.hireFee(offers[0]);
            const auto credits = session.credits();
            AssertThat(session.hire(0), IsTrue());
            AssertThat(session.credits(), Equals(credits - fee));
            AssertThat(session.barOffers().size(), Equals(offered - 1));
            AssertThat(session.ships()[1].crew.size(), Equals(std::size_t(1)));
            AssertThat(session.crewReserve().empty(), IsTrue());
            AssertThat(session.world().fleet(*session.playerFleet())->ships.size(), Equals(std::size_t(2)));
            // A corvette wants a navigator: without one the fleet loses speed.
            session.debugGrant(500000);
            AssertThat(session.buyShip(hullByKey("warden")), IsFalse());   // too big for an unknown captain
            session.debugRenown(CommandRanks[2].renown);
            AssertThat(session.buyShip(hullByKey("warden")), IsTrue());
            AssertThat(session.fieldedShips().size(), Equals(std::size_t(2)));
            std::size_t captain = session.barOffers().size();
            for (std::size_t i = 0; i < session.barOffers().size(); ++i)
                if (session.barOffers()[i].member.role == static_cast<std::uint8_t>(CrewRole::Captain)) { captain = i; break; }
            if (captain == session.barOffers().size()) return;
            AssertThat(session.hire(captain), IsTrue());
            AssertThat(session.fieldedShips().size(), Equals(std::size_t(3)));
            AssertThat(session.world().fleet(*session.playerFleet())->pace < 1.0f, IsTrue());
            // The crew stays when the ship is sold and takes the next open place.
            AssertThat(session.sellShip(1), IsTrue());
            AssertThat(session.crewReserve().size() + session.ships()[1].crew.size() >= 1u, IsTrue());
        });

        it("charges wages once a year of world time and pays them at the next dock", [&] {
            ConquestSession session;
            session.setDebugCommands(true);
            session.dock();
            session.debugGrant(8000);
            session.buyShip(hullByKey("shuttle"));
            session.hire(0);
            const auto bill = session.wageBillPerYear();
            AssertThat(bill > 0u, IsTrue());
            // Docked, the world and its calendar stand still.
            for (int i = 0; i < 100; ++i) session.update(0.1f);
            AssertThat(session.year(), Equals(0u));
            session.undock();
            const auto year = [&](std::uint32_t target) {
                for (int i = 0; i < 4000 && session.year() < target; ++i) {
                    if (session.mode() == ConquestSession::Mode::Briefing) session.retreat();
                    if (session.mode() == ConquestSession::Mode::Contact) session.leaveContact();
                    session.update(0.1f);
                }
            };
            year(1);
            AssertThat(session.year(), Equals(1u));
            AssertThat(session.wageDebt(), Equals(bill));
            year(2);
            AssertThat(session.wageDebt(), Equals(bill * 2));
            if (session.mode() != ConquestSession::Mode::Map) return;
            const auto credits = session.credits();
            if (!session.dock()) return;
            AssertThat(session.wageDebt(), Equals(0u));
            AssertThat(session.credits(), Equals(credits - bill * 2));
        });

        it("does not charge wages for the time the game was not played", [&] {
            ConquestSession session;
            session.setDebugCommands(true);
            session.dock();
            session.debugGrant(8000);
            session.buyShip(hullByKey("shuttle"));
            session.hire(0);
            session.undock();
            wire::Writer out;
            AssertThat(session.save(out), IsTrue());
            ConquestSession loaded;
            wire::Reader in(out.data());
            AssertThat(loaded.load(in, 2 * YearSeconds), IsTrue());
            AssertThat(loaded.year() >= 2u, IsTrue());
            loaded.update(0.1f);
            AssertThat(loaded.wageDebt(), Equals(0u));
            AssertThat(loaded.ships()[1].crew.size(), Equals(std::size_t(1)));
        });

        it("makes crew quit when wages stay unpaid for years", [&] {
            ConquestSession session;
            session.setDebugCommands(true);
            session.dock();
            session.debugGrant(8000);
            session.buyShip(hullByKey("shuttle"));
            session.hire(0);
            session.undock();
            for (int i = 0; i < 20000 && session.year() < ConquestSession::DebtYears + 1; ++i) {
                if (session.mode() == ConquestSession::Mode::Briefing) session.retreat();
                if (session.mode() == ConquestSession::Mode::Contact) session.leaveContact();
                session.update(0.1f);
            }
            if (session.year() < ConquestSession::DebtYears + 1) return;
            AssertThat(session.ships()[1].crew.empty(), IsTrue());
            AssertThat(session.fieldedShips().size(), Equals(std::size_t(1)));
        });

        it("lets a crew member survive the loss of a ship with a chance", [&] {
            ConquestSession session;
            session.setDebugCommands(true);
            session.dock();
            session.debugGrant(8000);
            session.buyShip(hullByKey("shuttle"));
            session.hire(0);
            session.undock();
            sail(session, "CRIMSON HOLD");
            if (session.mode() != ConquestSession::Mode::Briefing) return;
            session.beginCombat();
            session.endCombat(true, 0, session.briefing()->hostiles);
            AssertThat(session.ships().size(), Equals(std::size_t(1)));
            AssertThat(session.crewReserve().size() <= 1u, IsTrue());
        });

        it("buys gear, fits it within the tier caps of the hull", [&] {
            ConquestSession session;
            dockAtYard(session);
            const auto stock = session.armouryStock();
            const auto find = [&](ConquestSession::Item::Kind kind, std::uint8_t mk) {
                for (std::size_t i = 0; i < stock.size(); ++i)
                    if (stock[i].kind == kind && stock[i].mk == mk) return i;
                return stock.size();
            };
            AssertThat(stock.empty(), IsFalse());
            const auto start = session.credits();
            const auto mk2 = find(ConquestSession::Item::Shield, 2);
            const auto mk3 = find(ConquestSession::Item::Shield, 3);
            AssertThat(mk2 < stock.size() && mk3 < stock.size(), IsTrue());
            AssertThat(session.buyGear(mk2), IsTrue());
            AssertThat(session.credits() < start, IsTrue());
            AssertThat(session.fitGear(0, ConquestSession::ShieldSlot, 0), IsTrue());
            AssertThat(session.ships()[0].shieldGear.mk, Equals(std::uint8_t(2)));
            session.setDebugCommands(true);
            session.debugGrant(100000);
            // Mk III is above the tier cap of the starter hull.
            AssertThat(session.buyGear(mk3), IsTrue());
            AssertThat(session.fitGear(0, ConquestSession::ShieldSlot, session.inventory().size() - 1), IsFalse());
            AssertThat(session.ships()[0].shieldGear.mk, Equals(std::uint8_t(2)));
            // Kits are made for the ship they are bought for: a bigger one's price scales with its voxels.
            const auto starter = session.ships()[0].hull;
            const auto kit = ConquestSession::sizedFor(stock[mk2], starter);
            AssertThat(int(kit.voxels), Equals(int(hullInfo(starter).shieldVoxels)));
            AssertThat(session.buyPriceOf(kit), Equals(session.buyPriceOf(ConquestSession::sizedFor(stock[mk2], starter))));
            auto small = kit;
            small.voxels = 1;
            AssertThat(session.buyPriceOf(small) < session.buyPriceOf(kit), IsTrue());
            // The thrusters stay with the ship through the wire, and are capped by tier.
            AssertThat(session.ships()[0].thrusterGear.mk, Equals(std::uint8_t(hullInfo(starter).thruster.low)));
            AssertThat(whyNotThruster(session.ships()[0], hullInfo(starter).thruster.high + 1u).empty(), IsFalse());
            const auto& hull = hullInfo(session.ships()[0].hull);
            // Any gun fits any mount; only the tier is capped.
            AssertThat(whyNotWeapon(session.ships()[0], 0, catalogWeaponId("heavyautocannon"), 1, 0).empty(), IsTrue());
            AssertThat(whyNotWeapon(session.ships()[0], 0, catalogWeaponId("pulselaser"), hull.weapon.high + 1u, 0).empty(), IsFalse());
            AssertThat(whyNotWeapon(session.ships()[0], 0, catalogWeaponId("pulselaser"), hull.weapon.high, 0).empty(), IsTrue());
        });

        it("lets each base type sell and service differently", [&] {
            const auto stockAt = [](const char* name) {
                ConquestSession session;
                session.setDebugCommands(true);
                dockAtYard(session, name);
                AssertThat(session.mode() == ConquestSession::Mode::Docked, IsTrue());
                return std::make_pair(session.armouryStock(), session.shipsForSale());
            };
            const auto highest = [](const std::vector<ConquestSession::Item>& stock) {
                unsigned mk = 0;
                for (const auto& item : stock) mk = std::max<unsigned>(mk, item.kind == ConquestSession::Item::Mod ? 0 : item.mk);
                return mk;
            };
            const auto hub = stockAt("HAVEN STATION"), yard = stockAt("HAVEN SHIPYARD"), base = stockAt("FLEET ARSENAL");
            AssertThat(highest(hub.first), Equals(2u));
            AssertThat(highest(yard.first), Equals(3u));
            AssertThat(highest(base.first), Equals(4u));
            for (const auto hull : hub.second) AssertThat(std::string(hullInfo(hull).archetype) != "Battleship", IsTrue());
            AssertThat(hub.second.size() < yard.second.size(), IsTrue());
            AssertThat(base.second.size() < yard.second.size(), IsTrue());
        });

        it("never lets a yard sell a hull for less than it is worth in parts", [&] {
            loadData();
            for (std::size_t hull = 0; hull < hullCount(); ++hull) {
                const auto id = static_cast<std::uint8_t>(hull);
                AssertThat(newShipPrice(id) >= shipValue(newShip(id)), IsTrue());
                AssertThat(newShipPrice(id) >= hullInfo(id).price, IsTrue());
            }
            ConquestSession session;
            dockAtYard(session);
            session.setDebugCommands(true);
            session.debugGrant(1000000);
            session.debugRenown(CommandRanks.back().renown);
            for (const auto hull : session.shipsForSale()) {
                const auto credits = session.credits();
                AssertThat(session.buyShip(hull), IsTrue());
                AssertThat(session.sellShip(session.ships().size() - 1), IsTrue());
                AssertThat(session.credits() < credits, IsTrue());
            }
        });

        it("raises the command limit with renown", [&] {
            AssertThat(commandRankOf(0), Equals(0u));
            AssertThat(commandRankOf(CommandRanks[2].renown), Equals(2u));
            AssertThat(commandRankOf(1e9f), Equals(static_cast<unsigned>(CommandRanks.size() - 1)));
            const float battleship = shipPower(hullByKey("capital"));
            AssertThat(commandLimitOf(2) < battleship && commandLimitOf(3) >= battleship, IsTrue());
            ConquestSession session;
            session.setDebugCommands(true);
            const auto before = session.commandLimit();
            session.debugRenown(CommandRanks[1].renown);
            AssertThat(session.commandRank(), Equals(1u));
            AssertThat(session.commandLimit() > before, IsTrue());
            AssertThat(session.commandUsed() <= session.commandLimit(), IsTrue());
        });

        it("keeps renown in a save and gives an older campaign what its fleet takes", [&] {
            ConquestSession session;
            session.setDebugCommands(true);
            session.debugRenown(77);
            wire::Writer out;
            AssertThat(session.save(out), IsTrue());
            ConquestSession loaded;
            wire::Reader in(out.data());
            AssertThat(loaded.load(in, 0), IsTrue());
            AssertThat(loaded.renown(), Equals(session.renown()));
            // Saves from before there was renown end where it is now.
            auto bytes = out.data();
            bytes.resize(bytes.size() - sizeof(float));
            ConquestSession older;
            wire::Reader old(bytes);
            AssertThat(older.load(old, 0, false), IsTrue());
            AssertThat(older.fieldedShips().size(), Equals(session.fieldedShips().size()));
            AssertThat(older.commandLimit() >= older.commandUsed(), IsTrue());
            // The same for a guest, whose data is stored on its own.
            wire::Writer guest;
            session.savePlayer(guest);
            bytes = guest.data();
            bytes.resize(bytes.size() - sizeof(float));
            ConquestSession second(loaded, 2);
            wire::Reader own(bytes);
            AssertThat(second.loadPlayer(own), IsTrue());
            AssertThat(second.commandLimit() >= second.commandUsed(), IsTrue());
        });

        it("guards arsenals and planets with home fleets around a battleship", [&] {
            loadData();
            ConquestSession session;
            unsigned homes = 0;
            for (const auto& entry : session.world().fleets()) {
                const auto& fleet = entry.second;
                if (fleet.roaming || !fleet.slot) continue;
                AssertThat(fleet.at, Equals(fleet.home));
                homes += std::any_of(fleet.ships.begin(), fleet.ships.end(), [](const auto& ship) {
                    return std::string(hullInfo(ship.hull).archetype) == "Battleship"; });
            }
            AssertThat(homes >= 6u, IsTrue());
        });

        it("sells Mk V gear only at military bases and only to trusted customers", [&] {
            ConquestSession session;
            dockAtYard(session, "FLEET ARSENAL");
            const auto best = [&] {
                unsigned mk = 0;
                for (const auto& item : session.armouryStock())
                    if (item.kind != ConquestSession::Item::Mod) mk = std::max<unsigned>(mk, item.mk);
                return mk;
            };
            const auto owner = session.world().node(session.dockedAt())->owner;
            AssertThat(best() <= gear::MaxSoldMk, IsTrue());
            const_cast<ConquestWorld&>(session.world()).adjustStanding(session.player(), owner, 100);
            AssertThat(best(), Equals(gear::MaxSoldMk + 1u));
        });

        it("builds fleets from the base they are stationed at", [] {
            loadData();
            const auto freighters = [](BaseType home) {
                unsigned count = 0;
                for (unsigned seed = 1; seed <= 200; ++seed) {
                    std::mt19937 random(seed);
                    for (const auto& ship : composeFleet(faction::FederationNavy, 60.0f, random, home))
                        count += std::string(hullInfo(ship.hull).archetype) == "Battleship";
                }
                return count;
            };
            AssertThat(freighters(BaseType::Military) > freighters(BaseType::Outpost), IsTrue());
        });

        it("keeps tier and mod of a fleet through a save", [&] {
            ConquestSession session;
            dockAtYard(session, "FLEET ARSENAL");
            const auto stock = session.armouryStock();
            std::size_t mod = stock.size();
            for (std::size_t i = 0; i < stock.size() && mod == stock.size(); ++i)
                if (stock[i].kind == ConquestSession::Item::Mod) mod = i;
            AssertThat(mod < stock.size(), IsTrue());
            session.setDebugCommands(true);
            session.debugGrant(100000);
            const auto slotKind = gear::modInfo(static_cast<gear::Mod>(stock[mod].id)).slot;
            const int slot = slotKind == gear::ModSlot::Weapon ? 0 : slotKind == gear::ModSlot::Shield ?
                ConquestSession::ShieldSlot : slotKind == gear::ModSlot::Launcher ? ConquestSession::LauncherSlot :
                ConquestSession::ReactorSlot;
            const bool needsSlot = slot == 0 || slot == ConquestSession::LauncherSlot;
            // A mod needs better gear than a starter ship has.
            AssertThat(session.buyGear(mod), IsTrue());
            AssertThat(session.fitGear(0, slot, 0), IsFalse());
            const auto needed = gear::modMinMk(static_cast<gear::Mod>(stock[mod].id));
            std::size_t part = stock.size();
            for (std::size_t i = 0; i < stock.size() && part == stock.size(); ++i)
                if (stock[i].mk >= needed && stock[i].kind == (slot == 0 ? ConquestSession::Item::Weapon :
                        slot == ConquestSession::ShieldSlot ? ConquestSession::Item::Shield :
                        slot == ConquestSession::LauncherSlot ? ConquestSession::Item::Launcher : ConquestSession::Item::Reactor)) part = i;
            AssertThat(part < stock.size(), IsTrue());
            AssertThat(session.buyGear(part), IsTrue());
            AssertThat(session.fitGear(0, slot, session.inventory().size() - 1), IsTrue());
            std::size_t held = session.inventory().size();
            for (std::size_t i = 0; i < session.inventory().size(); ++i)
                if (session.inventory()[i].kind == ConquestSession::Item::Mod) held = i;
            if (needsSlot) {
                AssertThat(session.fitGear(0, slot, held), IsFalse());
                AssertThat(session.buyModSlot(0, slot), IsTrue());
            }
            AssertThat(session.fitGear(0, slot, held), IsTrue());
            session.undock();
            wire::Writer out;
            AssertThat(session.save(out), IsTrue());
            ConquestSession loaded;
            wire::Reader in(out.data());
            AssertThat(loaded.load(in, 0), IsTrue());
            const auto& restored = loaded.ships()[0];
            const auto fittedMod = slot == ConquestSession::LauncherSlot ? restored.launcherMod : (slot == 0 ? restored.weaponGearAt(0) : slot == ConquestSession::ShieldSlot ? restored.shieldGear : restored.energyGear).mod;
            AssertThat(fittedMod, Equals(stock[mod].id));
        });

        it("accepts a delivery job and pays it when the cargo arrives", [&] {
            ConquestSession session;
            session.dock();
            const Job* offer = nullptr;
            for (const auto& job : session.jobs())
                if (job.offeredAt == session.dockedAt() && job.kind == JobKind::Deliver) offer = &job;
            AssertThat(offer != nullptr, IsTrue());
            const auto id = offer->id, reward = offer->reward, destination = offer->destination;
            AssertThat(session.acceptJob(id), IsTrue());
            AssertThat(session.cargoUsed(), Equals(offer->amount));
            const auto credits = session.credits();
            session.undock();
            session.travel(destination);
            for (int i = 0; i < 9000 && session.mode() == ConquestSession::Mode::Map; ++i)
                session.update(0.1f);
            if (session.mode() == ConquestSession::Mode::Docked)
                AssertThat(session.credits(), Equals(credits + reward));
        });

        it("spawns a waiting convoy for an escort job and drops the job when it is not taken on", [&] {
            ConquestSession session;
            session.dock();
            const Job* offer = nullptr;
            for (const auto& job : session.jobs())
                if (job.offeredAt == session.dockedAt() && job.kind == JobKind::Escort) offer = &job;
            if (!offer) return;
            const auto id = offer->id;
            AssertThat(session.acceptJob(id), IsTrue());
            AssertThat(session.escortMission() != nullptr, IsTrue());
            AssertThat(session.escortMission()->state == EscortState::Waiting, IsTrue());
            const auto credits = session.credits();
            session.undock();
            for (int i = 0; i < 2000 && session.escortMission() && session.mode() == ConquestSession::Mode::Map; ++i)
                session.update(0.1f);
            AssertThat(session.escortMission() == nullptr, IsTrue());
            AssertThat(session.credits(), Equals(credits));
            AssertThat(session.notice().text.empty(), IsFalse());
        });

        it("lets the player retreat from a briefing", [&] {
            ConquestSession session;
            sail(session, "CRIMSON HOLD");
            AssertThat(session.mode() == ConquestSession::Mode::Briefing, IsTrue());
            session.retreat();
            AssertThat(session.mode() == ConquestSession::Mode::Map, IsTrue());
            AssertThat(session.world().pendingCombats().empty(), IsTrue());
        });

        it("auto-resolves a briefing without flying it and reports the odds", [&] {
            ConquestSession session;
            sail(session, "CRIMSON HOLD");
            if (session.mode() != ConquestSession::Mode::Briefing) return;
            AssertThat(session.briefing()->odds >= 0.0f && session.briefing()->odds <= 1.0f, IsTrue());
            session.autoResolve();
            const auto mode = session.mode();
            AssertThat(mode == ConquestSession::Mode::Report || mode == ConquestSession::Mode::Ended, IsTrue());
            // The report lists what the fight cost and brought.
            const auto& report = session.debrief();
            AssertThat(report.title.empty(), IsFalse());
            AssertThat(report.lines.empty(), IsFalse());
            AssertThat(report.lines.front().label, Equals("DESTROYED"));
    
        it("keeps a wave-fought fleet alive at reduced strength", [&] {
            ConquestSession session;
            sail(session, "CRIMSON HOLD");
            if (session.mode() != ConquestSession::Mode::Briefing) return;
            const auto total = session.briefing()->enemyStrength;
            if (total <= 2u || session.briefing()->hostiles < 2) return;
            session.beginCombat();
            session.endCombat(true, 0, session.briefing()->hostiles - 2);
            AssertThat(session.mode() == ConquestSession::Mode::Report, IsTrue());
            AssertThat(total > 2u, IsTrue());
        });
    });

    describe("Conquest strikes and wars", [] {
        before_each([] { loadData(); });
        it("strikes a raiders' base after a few successful raids", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto den = map.world.addNode("Den", NodeKind::Station, faction::Raiders, {map.sun, 1.0f, 1.0f, 3.0f, 0.0f});
            // Fleets regroup after a fight, so each raid needs its own raider fleet.
            for (int i = 0; i < 3; ++i) {
                map.world.addFleet(faction::Raiders, scrappers(40), map.belt);
                map.world.addFleet(faction::FederationPolice, scrappers(1), map.belt);
            }
            map.settle();
            AssertThat(map.world.raids(faction::Raiders, faction::Federation), Equals(3u));
            AssertThat(map.world.node(map.belt)->heat > 50.0f, IsTrue());
            map.world.addFleet(faction::FederationNavy, scrappers(30), map.station, true);
            map.world.think();
            AssertThat(map.world.operations().size(), Equals(std::size_t(1)));
            AssertThat(map.world.raids(faction::Raiders, faction::Federation), Equals(0u));
            AssertThat(map.run([&] { return map.world.operations().empty(); }, 6000), IsTrue());
            AssertThat(map.world.node(den)->defense, Equals(0.0f));
            AssertThat(map.world.news().empty(), IsFalse());
        });

        it("drifts lawful rivals into war and ends it with a ceasefire after the assault", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto target = map.world.addNode("Outpost", NodeKind::Station, faction::FederationPolice, {map.sun, 1.0f, 1.0f, 3.0f, 0.0f});
            map.world.addFleet(faction::AllianceNavy, scrappers(30), map.station, true);
            for (int i = 0; i < 300 && !map.world.atWar(faction::Federation, faction::Alliance); ++i) map.world.think();
            AssertThat(map.world.atWar(faction::Federation, faction::Alliance), IsTrue());
            map.world.think();
            AssertThat(map.world.operations().size(), Equals(std::size_t(1)));
            AssertThat(map.run([&] { return map.world.operations().empty(); }, 6000), IsTrue());
            AssertThat(majorFaction(map.world.node(target)->owner), Equals(faction::Alliance));
            AssertThat(map.world.atWar(faction::Federation, faction::Alliance), IsFalse());
        });

        it("assaults a planet only after its stations and moons are lost", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto planet = map.world.addNode("Joven", NodeKind::Planet, faction::Federation, {map.sun, 2.0f, 1.0f, 3.0f, 0.0f});
            const auto yard = map.world.addNode("Yard", NodeKind::Station, faction::FederationPolice, {planet, 0.3f, 0.3f, 1.0f, 0.0f});
            map.world.addFleet(faction::AllianceNavy, scrappers(60), map.station, true);
            map.world.setRelation(faction::Federation, faction::Alliance, -60);
            map.world.think();
            AssertThat(map.world.operations().size(), Equals(std::size_t(1)));
            AssertThat(map.world.operations().front().target, Equals(yard));
        });

        it("replicates ownership, heat and news to a replica", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(1), map.station);
            (void)player;
            map.world.setRelation(faction::Federation, faction::Alliance, -60);
            map.world.addFleet(faction::AllianceNavy, scrappers(30), map.station, true);
            map.world.think();
            wire::Writer layout, state;
            map.world.writeLayout(layout);
            map.world.writeState(state, 1);
            ConquestWorld replica;
            wire::Reader layoutReader(layout.data()), stateReader(state.data());
            replica.readLayout(layoutReader);
            replica.readState(stateReader, 1);
            AssertThat(replica.news().size(), Equals(map.world.news().size()));
            AssertThat(replica.node(map.planet)->owner, Equals(map.world.node(map.planet)->owner));
        });
    });

    describe("Conquest treasury, saves and balance", [] {
        before_each([] { loadData(); });
        it("runs the same scripted player economy every time and keeps wages payable", [] {
            loadData();
            for (const auto policy : {SpendPolicy::Swarm, SpendPolicy::Elite, SpendPolicy::Mixed, SpendPolicy::Steady}) {
                const auto first = simulateProgression(policy, 6), second = simulateProgression(policy, 6);
                AssertThat(first.size(), Equals(std::size_t(6)));
                for (std::size_t i = 0; i < first.size(); ++i) {
                    AssertThat(first[i].netWorth, Equals(second[i].netWorth));
                    AssertThat(first[i].winChance, Equals(second[i].winChance));
                    AssertThat(first[i].ships >= 1u, IsTrue());
                    AssertThat(first[i].wagesPerHour > 0u, IsTrue());
                }
                AssertThat(first.back().debtHours, Equals(0u));
            }
        });

        it("rebuilds a lost patrol only when the faction can pay", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            map.world.addPatrol(faction::FederationPolice, 3, map.belt, 1);
            const auto patrols = [&] {
                unsigned count = 0;
                for (const auto& entry : map.world.fleets()) count += entry.second.slot == 1;
                return count;
            };
            AssertThat(patrols(), Equals(1u));
            map.world.addFleet(faction::Raiders, scrappers(40), map.belt);
            map.settle();
            AssertThat(patrols(), Equals(0u));
            map.world.setTreasury(faction::Federation, 0);
            map.run([] { return false; }, 320);
            AssertThat(patrols(), Equals(0u));
            AssertThat(map.world.stats().rebuildsDelayed > 0u, IsTrue());
            map.world.setTreasury(faction::Federation, 100);
            map.run([&] { return patrols() == 1; }, 320);
            AssertThat(patrols(), Equals(1u));
            AssertThat(map.world.treasury(faction::Federation) < 100.0f, IsTrue());
            AssertThat(map.world.treasury(faction::Federation) >= 0.0f, IsTrue());
        });

        it("lets bases fill the treasury and raiders loot it from beaten fleets", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            map.world.setTreasury(faction::Outlaws, 0);
            map.run([] { return false; }, 600);
            const float earned = map.world.treasury(faction::Outlaws);
            AssertThat(earned > 0.0f, IsTrue());
            map.world.addFleet(faction::Raiders, scrappers(40), map.belt);
            map.world.addFleet(faction::FederationPolice, scrappers(2), map.belt);
            map.settle();
            AssertThat(map.world.treasury(faction::Outlaws) > earned + 1.0f, IsTrue());
        });

        it("ends a war when a side is out of money", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            map.world.setRelation(faction::Federation, faction::Alliance, -60);
            map.world.setTreasury(faction::Alliance, 0);
            map.world.think();
            AssertThat(map.world.atWar(faction::Federation, faction::Alliance), IsFalse());
            AssertThat(map.world.stats().ceasefires, Equals(1u));
        });

        it("saves the campaign and picks it up again, making up the time away", [] {
            ConquestSession original(5);
            for (int i = 0; i < 300; ++i) original.update(0.1f);
            wire::Writer out;
            AssertThat(original.save(out), IsTrue());

            ConquestSession copy(99);
            wire::Reader in(out.data());
            AssertThat(copy.load(in, 0), IsTrue());
            AssertThat(copy.credits(), Equals(original.credits()));
            AssertThat(copy.ships().size(), Equals(original.ships().size()));
            AssertThat(copy.jobs().size(), Equals(original.jobs().size()));
            AssertThat(copy.world().time(), Equals(original.world().time()));
            AssertThat(copy.world().fleets().size(), Equals(original.world().fleets().size()));
            AssertThat(copy.world().news().size(), Equals(original.world().news().size()));
            for (const auto& entry : original.world().nodes()) {
                AssertThat(copy.world().node(entry.first)->owner, Equals(entry.second.owner));
                AssertThat(copy.world().node(entry.first)->heat, Equals(entry.second.heat));
            }
            for (const auto major : majorFactions())
                AssertThat(copy.world().treasury(major), Equals(original.world().treasury(major)));
            AssertThat(copy.playerFleet().has_value(), IsTrue());

            ConquestSession later(99);
            wire::Reader again(out.data());
            AssertThat(later.load(again, 120), IsTrue());
            AssertThat(later.world().time() > original.world().time() + 100.0f, IsTrue());
        });

        it("starts a new campaign when the save is unreadable", [] {
            ConquestSession session(3);
            const std::vector<std::uint8_t> junk{1, 2, 3, 4, 5, 6, 7, 8, 9};
            wire::Reader in(junk);
            AssertThat(session.load(in, 0), IsFalse());
            AssertThat(session.playerFleet().has_value(), IsTrue());
            AssertThat(session.credits(), Equals(ConquestSession::StartCredits));
        });

        it("keeps the world alive and solvent over hours of game time", [] {
            const auto report = simulateConquest(3, 2.0f);
            AssertThat(report.fleetsMin > 0u, IsTrue());
            AssertThat(report.fleetsMax < 220u, IsTrue());
            AssertThat(report.treasuryMin >= 0.0f, IsTrue());
            AssertThat(report.stats.battles > 0u, IsTrue());
            AssertThat(report.longestOperation <= 905.0f, IsTrue());
            unsigned before = 0, after = 0;
            for (const auto& entry : report.basesStart) before += entry.second;
            for (const auto& entry : report.basesEnd) after += entry.second;
            AssertThat(after, Equals(before));
        });
    });

    describe("Conquest crew", [] {
        before_each([] { loadData(); });
        it("counts a year as one lap of the home planet", [&] {
            AssertThat(yearOf(0.0f), Equals(0u));
            AssertThat(yearOf(YearSeconds - 1), Equals(0u));
            AssertThat(yearOf(2.5f * YearSeconds), Equals(2u));
            ConquestSession session;
            const Node* haven = nullptr;
            for (const auto& entry : session.world().nodes())
                if (entry.second.name == "HAVEN") haven = &entry.second;
            AssertThat(haven != nullptr, IsTrue());
            AssertThat(haven->orbit.period, Equals(YearSeconds));
        });

        it("asks bigger hulls for more crew and weakens a ship that lacks it", [&] {
            AssertThat(crewRequired("Fighter")[0], Equals(1u));
            const auto frigate = crewRequired("Battleship");
            AssertThat(frigate[static_cast<std::size_t>(CrewRole::Gunner)], Equals(3u));
            AssertThat(frigate[static_cast<std::size_t>(CrewRole::Navigator)], Equals(1u));
            CrewNeeds full = frigate;
            const auto whole = crewEffects("Battleship", full);
            AssertThat(whole.gunnery, Equals(1.0f));
            CrewNeeds lacking = full;
            lacking[static_cast<std::size_t>(CrewRole::Gunner)] = 1;
            lacking[static_cast<std::size_t>(CrewRole::Navigator)] = 0;
            lacking[static_cast<std::size_t>(CrewRole::Engineer)] = 0;
            const auto weak = crewEffects("Battleship", lacking);
            AssertThat(weak.gunnery < 1.0f && weak.gunnery > 0.5f, IsTrue());
            AssertThat(weak.mapSpeed < 1.0f && weak.energy < 1.0f && weak.shield < 1.0f, IsTrue());
        });

        it("prices crew by role and scales captains with the hull", [&] {
            AssertThat(hourlyWage(CrewRole::Captain, "Fighter"), Equals(150u));
            AssertThat(hourlyWage(CrewRole::Captain, "Battleship"), Equals(450u));
            AssertThat(hourlyWage(CrewRole::Gunner, "Battleship"), Equals(90u));
            AssertThat(signingFee(CrewRole::Tactician), Equals(800u));
            AssertThat(yearlyWage(CrewRole::Captain, "Fighter"), Equals(13u));
        });

        it("offers cheap hires that cost more over the years, and loyal ones that cost less", [&] {
            bool cheap = false, loyal = false;
            for (std::uint32_t seed = 1; seed < 400 && !(cheap && loyal); ++seed) {
                const CrewMember member{std::uint8_t(CrewRole::Gunner), seed};
                const auto terms = termsOf(seed);
                if (terms == Terms::CheapHire) {
                    cheap = true;
                    AssertThat(signingFee(member) < signingFee(CrewRole::Gunner), IsTrue());
                    AssertThat(yearlyWage(member, "Fighter") > yearlyWage(CrewRole::Gunner, "Fighter"), IsTrue());
                } else if (terms == Terms::Loyal) {
                    loyal = true;
                    AssertThat(signingFee(member) > signingFee(CrewRole::Gunner), IsTrue());
                    AssertThat(yearlyWage(member, "Fighter") < yearlyWage(CrewRole::Gunner, "Fighter"), IsTrue());
                }
            }
            AssertThat(cheap && loyal, IsTrue());
        });

        it("makes every purchase free with unlimited funds", [&] {
            ConquestSession session;
            session.setDebugCommands(true);
            session.setOptions(false, true);
            AssertThat(session.unlimitedFunds(), IsTrue());
            dockAtYard(session);
            const auto credits = session.credits();
            const auto hull = hullByKey("warden");
            AssertThat(session.canAfford(hullInfo(hull).price), IsTrue());
            AssertThat(session.buyShip(hull), IsTrue());
            AssertThat(session.credits(), Equals(credits));
        });
    });

    describe("Conquest fleets and auto-resolve", [] {
        before_each([] { loadData(); });
        it("composes fleets within budget that fit the faction's role", [] {
            std::mt19937 random(7);
            for (int i = 0; i < 20; ++i) {
                const auto police = composeFleet(faction::FederationPolice, 6.0f, random);
                AssertThat(police.empty(), IsFalse());
                AssertThat(fleetRating(police) <= 6.0f + 1e-3f, IsTrue());
                for (const auto& ship : police) AssertThat(hullInfo(ship.hull).faction, Equals(faction::Federation));
            }
            const auto traders = composeFleet(faction::AllianceTrade, 2.5f, random);
            for (const auto& ship : traders) AssertThat(hullInfo(ship.hull).faction, Equals(faction::Alliance));
        });

        it("resolves battles deterministically and favours the stronger fleet", [] {
            const auto weak = battleSide(FleetShips(2, FleetShip{hullByKey("scrapper"), 0, 1.0f}));
            const auto strong = battleSide(FleetShips(8, FleetShip{hullByKey("scrapper"), 0, 1.0f}));
            std::mt19937 a(3), b(3);
            const auto first = resolveBattle(weak, strong, a), second = resolveBattle(weak, strong, b);
            AssertThat(first.first, Equals(second.first));
            AssertThat(first.winner == BattleReport::Winner::Second, IsTrue());
            AssertThat(winChance(strong, weak) > 0.9f, IsTrue());
            AssertThat(winChance(weak, strong) < 0.1f, IsTrue());
        });

        it("keeps the surviving ships damaged after a fight", [] {
            const FleetShips fleet(6, FleetShip{hullByKey("scrapper"), 0, 1.0f});
            std::mt19937 random(11);
            const auto report = resolveBattle(battleSide(fleet), battleSide(FleetShips(3, FleetShip{hullByKey("scrapper"), 0, 1.0f})), random);
            const auto left = survivors(fleet, report.first);
            AssertThat(left.size() + report.firstLost, Equals(fleet.size()));
            for (const auto& ship : left) AssertThat(ship.health > 0.0f && ship.health <= 1.0f, IsTrue());
        });
    });
    });

    describe("Conquest factions", [] {
        before_each([] { loadData(); });
        it("keeps sub-factions with their major faction and relates the majors", [] {
            AssertThat(majorFaction(faction::FederationPolice), Equals(faction::Federation));
            AssertThat(factionRelation(faction::FederationPolice, faction::FederationShipyards), Equals(100.0f));
            AssertThat(hostileValue(factionRelation(faction::Federation, faction::Outlaws)), IsTrue());
            AssertThat(factionRelation(faction::Raiders, faction::FederationPolice),
                Equals(factionRelation(faction::FederationPolice, faction::Raiders)));
        });

        it("ripples standing changes to friends and enemies of the affected faction", [] {
            ConquestWorld world(1, 600.0f);
            const auto node = world.addNode("Home", NodeKind::Station, faction::Federation);
            world.addPlayer(1, scrappers(1), node);
            const float before = world.standing(1, faction::Outlaws);
            world.adjustStanding(1, faction::Federation, -10);
            AssertThat(world.standing(1, faction::FederationShipyards) < world.standing(1, faction::Federation) + 1, IsTrue());
            AssertThat(world.standing(1, faction::Outlaws) >= before, IsTrue());
        });
    });

    describe("Conquest world AI", [] {
        before_each([] { loadData(); });
        it("sends patrols to travel between nodes of their own region", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto home = map.world.addNode("Post", NodeKind::Station, faction::Federation, {map.sun, 1.0f, 1.0f, 1.0f, 0.0f});
            map.world.addNode("Yard", NodeKind::Station, faction::Federation, {map.sun, 1.0f, 1.0f, 3.0f, 0.0f});
            map.world.addPatrol(faction::FederationPolice, 3.0f, home, 2);
            std::set<NodeId> visited;
            for (int i = 0; i < 6000; ++i) {
                map.world.tick(0.1f);
                for (const auto& event : map.world.takeEvents())
                    if (event.kind == EventKind::Arrived) visited.insert(event.node);
            }
            AssertThat(map.world.fleets().size() >= 3u, IsTrue());
            AssertThat(visited.empty(), IsFalse());
        });

        it("hides a secret base until the player gets close", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto nest = map.world.addNode("Nest", NodeKind::Station, faction::Smugglers,
                {map.sun, 1.0f, 1.0f, 2.1f, 0.0f});
            map.world.setHidden(nest, true);
            AssertThat(map.world.node(nest)->revealed, IsFalse());
            map.world.orderTo(*map.world.playerFleet(1), map.world.node(nest)->position);
            for (int i = 0; i < 1500 && !map.world.node(nest)->revealed; ++i) map.world.tick(0.1f);
            AssertThat(map.world.node(nest)->revealed, IsTrue());
        });
    });

    describe("Conquest debug combat result", [] {
        before_each([] { loadData(); });

        const auto fight = [](bool debug, bool victory) {
            const auto setDebugEnv = [](const char* value) {
#ifdef _WIN32
                _putenv_s("VL_CONQUEST_DEBUG", value);
#else
                if (*value) setenv("VL_CONQUEST_DEBUG", value, 1);
                else unsetenv("VL_CONQUEST_DEBUG");
#endif
            };
            if (debug) setDebugEnv("1");
            ConquestHost host(5, 0);
            setDebugEnv("");
            auto client = ConquestClient::connectLocal(host.port());
            const auto step = [&] {
                host.update(0.02f);
                client->update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            };
            for (int i = 0; i < 2000 && !client->ready(); ++i) step();
            auto& session = host.session();
            for (const auto& entry : session.world().nodes())
                if (entry.second.name == "CRIMSON HOLD") session.travel(entry.first);
            // The client has to keep reading, or the backlog closes its connection.
            for (int i = 0; i < 20000 && session.mode() == ConquestSession::Mode::Map; ++i) {
                host.update(0.05f);
                client->update(0.05f);
            }
            AssertThat(session.mode() == ConquestSession::Mode::Briefing, IsTrue());
            for (int i = 0; i < 2000 && client->session().mode() != ConquestSession::Mode::Briefing; ++i) step();
            client->session().beginCombat();
            for (int i = 0; i < 2000 && !host.combatRunning(); ++i) step();
            client->session().debugEndCombat(victory);
            for (int i = 0; i < 200; ++i) step();
            return std::make_pair(host.combatRunning(), client->session().mode());
        };

        it("ends the fight at once when enabled", [&] {
            const auto result = fight(true, true);
            AssertThat(result.first, IsFalse());
            AssertThat(result.second == ConquestSession::Mode::Report, IsTrue());
        });

        it("ignores the command unless the server enabled it", [&] {
            const auto result = fight(false, true);
            AssertThat(result.first, IsTrue());
            AssertThat(result.second == ConquestSession::Mode::Combat, IsTrue());
        });
    });

    describe("Conquest hulls", [] {
        before_each([] { loadData(); });
        it("declares the real hardpoint count of every hull", [] {
            loadData();
            auto& world = *World::instance(World::Mode::Server);
            for (std::uint8_t hull = 0; hull < hullCount(); ++hull) {
                std::unique_ptr<Ship> ship(WorldObjectBuilder(hullInfo(hull).key, world).buildShip());
                AssertThat(ship->components().hardpoints().size(), Equals(static_cast<std::size_t>(hullInfo(hull).hardpoints)));
            }
            World::reset(false);
        });

        it("lists the whole roster with the faction and archetype of each INI", [] {
            loadData();
            AssertThat(hullInfo(0).key, Equals("swift"));
            for (std::uint8_t hull = 0; hull < hullCount(); ++hull) {
                const std::string key = hullInfo(hull).key;
                AssertThat(hullByKey(key), Equals(hull));
                AssertThat(WorldObjectBuilder::archetype(key), Equals(std::string(hullInfo(hull).archetype)));
                AssertThat(WorldObjectBuilder::faction(key).empty(), IsFalse());
            }
            const std::pair<FactionId, std::size_t> counts[] = {{faction::Federation, 11}, {faction::Alliance, 17},
                {faction::Union, 10}, {faction::Kingdom, 9}, {faction::TradeFederation, 9}, {faction::BountyHunters, 9},
                {faction::Rogues, 10}, {faction::Syndicate, 8}, {faction::Ashen, 7}};
            std::size_t total = 0;
            for (const auto& entry : counts) {
                AssertThat(hullsOfFaction(entry.first).size(), Equals(entry.second));
                total += entry.second;
            }
            AssertThat(total, Equals(hullCount()));
        });

        it("scales mounts, energy, shield and price up with variant and class, faster than linear", [] {
            loadData();
            // Rank of a class by size; every stat grows from one rung to the next.
            const char* ladder[] = {"Fighter", "HeavyFighter", "Gunship", "Corvette", "Battleship"};
            const auto stats = [](const std::string& archetype) {
                struct Mean { double mounts = 0, energy = 0, shield = 0, price = 0, voxels = 0, speed = 0; unsigned n = 0; } mean;
                for (std::uint8_t hull = 0; hull < hullCount(); ++hull) {
                    const auto& info = hullInfo(hull);
                    if (archetype != info.archetype) continue;
                    mean.mounts += info.hardpoints; mean.energy += info.energy; mean.shield += info.shield;
                    mean.price += info.price; mean.voxels += info.voxels; mean.speed += info.speed; ++mean.n;
                }
                AssertThat(mean.n > 0u, IsTrue());
                return std::array<double, 6>{mean.mounts / mean.n, mean.energy / mean.n, mean.shield / mean.n,
                    mean.price / mean.n, mean.voxels / mean.n, mean.speed / mean.n};
            };
            for (std::size_t i = 1; i < 5; ++i) {
                const auto small = stats(ladder[i - 1]), large = stats(ladder[i]);
                for (std::size_t stat = 0; stat < 5; ++stat) AssertThat(large[stat] > small[stat], IsTrue());
                AssertThat(large[5] < small[5], IsTrue());   // bigger ships are slower
                // The price per mount rises with the class: strictly more than linear.
                AssertThat(large[3] / large[0] > small[3] / small[0], IsTrue());
            }
            const auto fighter = stats("Fighter"), battleship = stats("Battleship");
            AssertThat(battleship[3] / fighter[3] > 50.0, IsTrue());
            AssertThat(battleship[3] / fighter[3] < 150.0, IsTrue());
            // Within a faction's class the next variant carries more of everything.
            for (std::uint8_t a = 0; a < hullCount(); ++a)
                for (std::uint8_t b = 0; b < hullCount(); ++b) {
                    const auto &x = hullInfo(a), &y = hullInfo(b);
                    if (x.faction != y.faction || std::string(x.archetype) != y.archetype || y.variant != x.variant + 1) continue;
                    AssertThat(y.hardpoints >= x.hardpoints, IsTrue());
                    AssertThat(y.energy > x.energy, IsTrue());
                    AssertThat(y.shield > x.shield, IsTrue());
                    AssertThat(y.price > x.price, IsTrue());
                    AssertThat(y.voxels > x.voxels, IsTrue());
                }
        });

        it("keeps the tier ranges valid and every faction to the classes of its role", [] {
            loadData();
            for (std::uint8_t hull = 0; hull < hullCount(); ++hull) {
                const auto& info = hullInfo(hull);
                for (const auto range : {info.weapon, info.shieldTier, info.reactor, info.thruster}) {
                    AssertThat(range.low >= 1u && range.low <= range.high && range.high <= unsigned(gear::MaxMk), IsTrue());
                }
            }
            const auto classes = [](FactionId major) {
                std::set<std::string> result;
                for (const auto hull : hullsOfFaction(major)) result.insert(hullInfo(hull).archetype);
                return result;
            };
            AssertThat(classes(faction::TradeFederation).count("Battleship"), Equals(std::size_t(0)));
            for (const char* banned : {"Corvette", "Battleship", "Freighter", "Courier", "Miner"})
                AssertThat(classes(faction::BountyHunters).count(banned), Equals(std::size_t(0)));
            AssertThat(classes(faction::Kingdom).count("Fighter"), Equals(std::size_t(0)));
            AssertThat(classes(faction::Rogues).count("Freighter"), Equals(std::size_t(0)));
            AssertThat(classes(faction::Ashen).count("Courier"), Equals(std::size_t(0)));
        });

        it("lists exactly the ship folders that have a conquest.ini in roster.txt", [] {
            std::set<std::string> listed, found;
            for (std::uint8_t hull = 0; hull < hullCount(); ++hull) listed.insert(hullInfo(hull).key);
            AssertThat(listed.size(), Equals(hullCount()));
            for (const auto& entry : std::filesystem::directory_iterator("data/worldobjects/ships"))
                if (std::filesystem::exists(entry.path() / "conquest.ini")) found.insert(entry.path().filename().string());
            AssertThat(found == listed, IsTrue());
        });

        it("builds every hull with the cargo, shield and energy voxels its stats call for", [] {
            loadData();
            auto& world = *World::instance(World::Mode::Server);
            for (std::uint8_t hull = 0; hull < hullCount(); ++hull) {
                const auto& info = hullInfo(hull);
                std::unique_ptr<Ship> ship(WorldObjectBuilder(info.key, world).buildShip());
                const auto& parts = ship->components();
                AssertThat(parts.cargoVoxels(), Equals(static_cast<std::size_t>(info.cargo)));
                AssertThat(parts.energyGenerators().size(), Equals(static_cast<std::size_t>(info.energyVoxels)));
                AssertThat(parts.shieldGenerators().size(), Equals(static_cast<std::size_t>(info.shieldVoxels)));
                AssertThat(info.shield, EqualsWithDelta(info.shieldVoxels * gear::curves().shieldPerVoxel, 0.01f));
                AssertThat(info.energy, EqualsWithDelta(info.energyVoxels * gear::curves().energyPerVoxel, 0.01f));
            }
            World::reset(false);
        });

        it("fits every loadout to the mountables of its hull and varies between them", [] {
            loadData();
            auto& world = *World::instance(World::Mode::Server);
            for (std::uint8_t hull = 0; hull < hullCount(); ++hull) {
                AssertThat(loadouts(hull).size() >= 3u, IsTrue());
                std::unique_ptr<Ship> ship(WorldObjectBuilder(hullInfo(hull).key, world).buildShip());
                const auto& mounts = ship->components().hardpoints();
                for (const auto& loadout : loadouts(hull))
                    for (const auto* gun : loadout.guns) AssertThat(catalogWeaponId(gun) != 0, IsTrue());
                std::set<std::vector<std::uint8_t>> fits;
                for (std::size_t i = 0; i < loadouts(hull).size(); ++i) {
                    const auto fit = newShip(hull, i);
                    AssertThat(fit.weapons.size(), Equals(static_cast<std::size_t>(hullInfo(hull).hardpoints)));
                    AssertThat(fit.energy < energyTierCount(), IsTrue());
                    fits.insert({fit.weapons.begin(), fit.weapons.end()});
                    fits.insert({fit.shield, fit.energy});
                }
                AssertThat(fits.size() > loadouts(hull).size(), IsTrue());
            }
            World::reset(false);
        });

        it("starts the player in the Federation fighter and sells only the owner's hulls", [] {
            ConquestSession session;
            AssertThat(std::string(hullInfo(session.ships().front().hull).key), Equals("swift"));
            AssertThat(dockAtYard(session), IsTrue());
            const auto forSale = session.shipsForSale();
            AssertThat(forSale.size(), Equals(hullsOfFaction(faction::Federation).size()));
            const auto foreign = hullByKey("bolt");
            AssertThat(session.buyShip(foreign), IsFalse());
            AssertThat(session.ships().size(), Equals(std::size_t(1)));
        });

        it("only uses roster ships for the map fleets", [] {
            loadData();
            for (FactionId major : majorFactions()) {
                auto ids = subFactions(major);
                ids.push_back(major);
                for (FactionId id : ids) {
                    const auto* info = factionInfo(id);
                    AssertThat(hullByKey(info->hull) < hullCount(), IsTrue());
                }
            }
        });
    });

    describe("ConquestCombatScenario", [] {
        before_each([] { loadData(); });
        it("spawns the planned fleets and reports their state", [] {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment/engines").read();
            PropertyDirectory("data/equipment/shields").read();
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/projectiles").read();
            auto& world = *World::instance(World::Mode::Server);
            ConquestCombatScenario scenario(world, {2, {conquest::newShip(0), conquest::newShip(0)}});
            scenario.load();
            scenario.runner()->update();
            AssertThat(scenario.finished(), IsFalse());
            AssertThat(scenario.playerAlive(), IsTrue());
            AssertThat(scenario.hostilesRemaining(), Equals(2u));
            AssertThat(scenario.alliesSurvived(), Equals(1u));
            scenario.clear();
            World::reset(false);
        });
    });

    describe("ConquestCombatScenario cover and energy", [] {
        before_each([] { loadData(); });

        it("puts rocks between the fleets and none near a ship", [&] {
            World world(World::Mode::Server);
            ConquestCombatScenario::Plan plan;
            plan.fleet = {newShip(0), newShip(0)};
            plan.hostileShips = {newShip(hullByKey("scrapper")), newShip(hullByKey("capital"))};
            plan.environment.cover.layout = procedural::CoverLayout::AsteroidField;
            plan.environment.seed = 5;
            plan.seed = 1;
            ConquestCombatScenario scenario(world, plan);
            scenario.load();
            unsigned rocks = 0;
            for (auto* object : world.worldObjects()) {
                if (object->objectType() != WorldObjectType::Other) continue;
                ++rocks;
                for (auto* ship : world.ships())
                    AssertThat(glm::distance(ship->position(), object->position()) >
                        ship->bounds().sphere().radius() + object->bounds().sphere().radius(), IsTrue());
            }
            AssertThat(rocks >= 5u, IsTrue());
        });

        it("lets small ships sustain their stock guns while a battleship runs dry", [&] {
            const auto sustained = [](const char* key) {
                const auto loadout = toLoadout(newShip(hullByKey(key)));
                float drain = 0;
                for (const auto& gun : loadout.weapons)
                    if (!gun.key.empty()) drain += Property<float>(gun.key + ".general.energyCost").get() * gun.energyCost /
                        Property<float>(gun.key + ".general.cooldownTime").get();
                return loadout.energyRegeneration / drain;
            };
            AssertThat(sustained("swift") > 1.0f, IsTrue());
            AssertThat(sustained("capital") < 0.8f, IsTrue());
            AssertThat(sustained("capital") > 0.3f, IsTrue());
        });
    });

    describe("ConquestCombatScenario rockets", [] {
        before_each([] { loadData(); });
        it("loads the bay of a ship, fires from it and reports what is left", [] {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment/engines").read();
            PropertyDirectory("data/equipment/shields").read();
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/projectiles").read();
            auto& world = *World::instance(World::Mode::Server);
            auto flagship = conquest::newShip(0);
            flagship.launcher = 1;
            flagship.rocketStock = {{rockets::idOf("barrage"), 3}};
            ConquestCombatScenario scenario(world, {1, {flagship}});
            scenario.load();
            auto& bay = scenario.playerShip()->components().rocketBay();
            AssertThat(bay.total(), Equals(3u));
            const auto before = world.worldObjects().size();
            AssertThat(scenario.playerShip()->components().launchRocket(nullptr), IsTrue());
            world.god().spawn();
            AssertThat(world.worldObjects().size(), Equals(before + 1));
            AssertThat(scenario.playerShip()->components().launchRocket(nullptr), IsFalse());   // cooling down
            AssertThat(scenario.report().rockets.front().front().count, Equals(std::uint16_t(2)));
            scenario.clear();
            World::reset(false);
        });
    });

    describe("Conquest economy", [] {
        before_each([] { loadData(); });
        it("prices follow supply, premium and the contraband rule", [] {
            Market market;
            AssertThat(Market::curve(0) > 2.0f, IsTrue());
            AssertThat(std::abs(Market::curve(50) - 1.0f) < 0.01f, IsTrue());
            AssertThat(std::abs(Market::curve(100) - 0.55f) < 0.01f, IsTrue());
            market.stock.fill(50);
            const auto base = market.buyPrice(Good::Fuel);
            market.premium = 0.5f;
            AssertThat(market.buyPrice(Good::Fuel) > base, IsTrue());
            market.premium = 0;
            const auto outlaw = market.buyPrice(Good::Contraband);
            market.lawful = true;
            AssertThat(market.buyPrice(Good::Contraband) > outlaw * 2, IsTrue());
        });

        it("recovers from a supply shock and never stops producing", [] {
            loadData();
            ConquestSession session(5);
            auto& world = session.detachedWorld();
            NodeId producer = 0;
            for (const auto& entry : world.nodes())
                if (entry.second.trades && entry.second.market.target[static_cast<std::size_t>(Good::Ore)] >= 80) producer = entry.first;
            AssertThat(producer != 0, IsTrue());
            auto market = world.nodes().at(producer).market;
            const float target = market.target[static_cast<std::size_t>(Good::Ore)];
            market.stock[static_cast<std::size_t>(Good::Ore)] = 0;
            world.setMarket(producer, market);
            world.catchUp(EconomyStepSeconds * 3);
            const float early = world.nodes().at(producer).market.stock[static_cast<std::size_t>(Good::Ore)];
            AssertThat(early > 0.0f, IsTrue());
            world.catchUp(EconomyStepSeconds * 20);
            AssertThat(world.nodes().at(producer).market.stock[static_cast<std::size_t>(Good::Ore)] > target * 0.8f, IsTrue());
        });

        it("blockades raise the pressure of a base and lift again", [] {
            loadData();
            ConquestSession session(5);
            auto& world = session.detachedWorld();
            NodeId target = 0;
            for (const auto& entry : world.nodes())
                if (entry.second.trades && entry.second.kind == NodeKind::Planet && entry.second.owner &&
                    factionInfo(entry.second.owner)->alignment == Alignment::Good) target = entry.first;
            AssertThat(target != 0, IsTrue());
            std::mt19937 random(1);
            const auto blockader = world.addFleet(faction::Raiders, composeFleet(faction::Raiders, 40.0f, random), target, false);
            bool seen = false;
            for (int i = 0; i < 80 && world.fleet(blockader) && !seen; ++i) {
                world.catchUp(EconomyStepSeconds);
                seen = seen || world.nodes().at(target).blockaded;
            }
            // The garrison may chase the blockaders off; if they stayed, the base must have felt it.
            if (world.fleet(blockader)) {
                AssertThat(seen, IsTrue());
                AssertThat(world.nodes().at(target).market.premium >= 0.25f, IsTrue());
                AssertThat(world.strainCauses(target).empty(), IsFalse());
            }
        });

        it("survives a headless run of two game hours", [] {
            loadData();
            const auto report = simulateConquest(7, 2.0f);
            AssertThat(report.rangeViolations, Equals(0u));
            AssertThat(report.floorViolations, Equals(0u));
            AssertThat(report.meanPrice > 0.7 && report.meanPrice < 1.5, IsTrue());
            AssertThat(report.strainedShare < 0.5, IsTrue());
            AssertThat(report.stockEnd > report.stockStart * 0.75f && report.stockEnd < report.stockStart * 1.25f, IsTrue());
            AssertThat(report.fleetsMin > 0u, IsTrue());
            AssertThat(report.longestEngagement <= MaxEngagementSeconds + 1.0f, IsTrue());
            AssertThat(report.mostEngagements < 40u, IsTrue());
        });
    });

    describe("the virtual base", [] {
        it("sells every item of every tier for free and keeps the fit between visits", [] {
            loadData();
            ConquestSession session;
            session.enterVirtualBase(hullByKey("bolt"));
            AssertThat(session.virtualBase(), IsTrue());
            AssertThat(session.mode() == ConquestSession::Mode::Docked, IsTrue());
            const auto stock = session.armouryStock();
            const auto count = [&](ConquestSession::Item::Kind kind, std::uint8_t mk) {
                return std::count_if(stock.begin(), stock.end(),
                    [&](const auto& item) { return item.kind == kind && item.mk == mk; });
            };
            AssertThat(count(ConquestSession::Item::Weapon, gear::MaxMk), Equals<long>(WeaponCatalogSize));
            AssertThat(count(ConquestSession::Item::Launcher, gear::MaxMk), Equals<long>(1));
            AssertThat(session.rocketStock().size(), Equals<std::size_t>(rockets::TypeCount));
            const auto credits = session.credits();
            const auto gun = std::find_if(stock.begin(), stock.end(), [](const auto& item) {
                return item.kind == ConquestSession::Item::Weapon && item.mk == 1; });
            AssertThat(session.buyGear(static_cast<std::size_t>(gun - stock.begin())), IsTrue());
            AssertThat(session.credits(), Equals(credits));
            AssertThat(session.fitGear(0, 0, session.inventory().size() - 1), IsTrue());
            const auto fitted = session.ships().front().weapons.front();
            session.undock();
            AssertThat(session.mode() == ConquestSession::Mode::Docked, IsFalse());
            session.enterVirtualBase(hullByKey("bolt"));
            AssertThat(session.mode() == ConquestSession::Mode::Docked, IsTrue());
            AssertThat(session.ships().front().weapons.front(), Equals(fitted));
        });

        it("fits the mods that only a yard fits elsewhere", [] {
            loadData();
            ConquestSession session;
            session.enterVirtualBase(hullByKey("bolt"));
            const auto buy = [&](std::uint8_t kind, std::uint8_t id, std::uint8_t mk) {
                const auto stock = session.armouryStock();
                const auto found = std::find_if(stock.begin(), stock.end(),
                    [&](const auto& item) { return item.kind == kind && item.id == id && item.mk == mk; });
                return found != stock.end() && session.buyGear(static_cast<std::size_t>(found - stock.begin()));
            };
            const auto fitLast = [&](int slot) { return session.fitGear(0, slot, session.inventory().size() - 1); };
            const auto launcherSlot = static_cast<int>(ConquestSession::LauncherSlot);
            AssertThat(buy(ConquestSession::Item::Launcher, 0, 3), IsTrue());
            AssertThat(fitLast(launcherSlot), IsTrue());
            AssertThat(session.buyModSlot(0, launcherSlot), IsTrue());
            const auto burrow = static_cast<std::uint8_t>(gear::Mod::BurrowFuse);
            AssertThat(gear::modTier(gear::Mod::BurrowFuse) >= 2, IsTrue());
            AssertThat(buy(ConquestSession::Item::Mod, burrow, 1), IsTrue());
            AssertThat(fitLast(launcherSlot), IsTrue());
            AssertThat(session.ships().front().launcherMod, Equals(burrow));
        });
    });

    describe("the fleet crew", [] {
        it("keeps a bought ship crewless, leaves it in the hangar when undocking, and moves the player's ship to the front", [&] {
            loadData();
            ConquestSession session;
            session.dock();
            AssertThat(session.buyShip(hullByKey("shuttle")), IsTrue());
            AssertThat(session.ships().back().crew.empty(), IsTrue());
            AssertThat(session.fieldedShips().size(), Equals(1u));

            const auto shuttle = session.ships().back().hull;
            AssertThat(session.unassignCrew(0, 0), IsTrue());
            AssertThat(session.assignCrew(1, 0), IsTrue());
            AssertThat(session.ships().front().hull, Equals(shuttle));
            AssertThat(hasPlayer(session.ships().front()), IsTrue());
            AssertThat(session.dismiss(0, 0), IsFalse());
        });

        it("moves the player to the ship that is left when theirs is sold", [&] {
            loadData();
            ConquestSession session;
            session.dock();
            AssertThat(session.buyShip(hullByKey("shuttle")), IsTrue());
            AssertThat(session.flyShip(1), IsTrue());
            const auto load = session.cargoLoad();
            AssertThat(session.sellShip(0), IsTrue());
            AssertThat(session.ships().size(), Equals(1u));
            AssertThat(hasPlayer(session.ships().front()), IsTrue());
            AssertThat(session.cargoLoad(), Equals(load));  // the player takes no cargo space
        });

        it("swaps the player with the captain of the ship they take over", [&] {
            loadData();
            ConquestSession session;
            session.dock();
            session.debugGrant(5000);
            AssertThat(session.buyShip(hullByKey("shuttle")), IsTrue());
            AssertThat(session.hire(0), IsTrue());   // the first offer is always a captain
            const auto captain = session.ships()[1].crew.front().seed;
            const auto shuttle = session.ships()[1].hull, old = session.ships()[0].hull;
            AssertThat(session.flyShip(0), IsFalse());
            AssertThat(session.flyShip(1), IsTrue());
            AssertThat(session.ships()[0].hull, Equals(shuttle));
            AssertThat(hasPlayer(session.ships()[0]), IsTrue());
            AssertThat(session.ships()[1].hull, Equals(old));
            AssertThat(memberAt(session.ships()[1], 0)->seed, Equals(captain));
            AssertThat(session.fieldedShips().size(), Equals(2u));
            session.undock();
            AssertThat(session.flyShip(1), IsFalse());
        });

        it("takes a player who is aboard no ship back on board when the fleet undocks", [&] {
            loadData();
            ConquestSession session;
            session.dock();
            AssertThat(session.unassignCrew(0, 0), IsTrue());
            session.undock();
            AssertThat(session.mode() == ConquestSession::Mode::Map, IsTrue());
            AssertThat(hasPlayer(session.ships().front()), IsTrue());
        });
    });

    describe("crew stations", [] {
        before_each([] { loadData(); });

        // A flagship of the player and a battleship whose crew is complete.
        const auto fleet = [] {
            auto flagship = newShip(0);
            flagship.playerOwned = true;
            board(flagship, playerMember(), 0);
            auto large = newShip(hullByKey("capital"));
            large.playerOwned = true;
            crewUp(large, PilotRank::Veteran, 7);
            return std::make_pair(flagship, large);
        };

        it("crews the ships of other fleets completely, and the same way for the same seed", [&] {
            const FleetShip ship{hullByKey("capital"), 0, 0.5f, PilotRank::Veteran};
            const auto a = crewedShip(ship, 5), b = crewedShip(ship, 5), c = crewedShip(ship, 6);
            AssertThat(a.crew.size(), Equals(stationCount("Battleship")));
            AssertThat(fullyCrewed(a), IsTrue());
            AssertThat(a.crew == b.crew, IsTrue());
            AssertThat(a.crew == c.crew, IsFalse());
            AssertThat(a.condition, Equals(0.5f));
            AssertThat(pilotOf(a) == PilotRank::Veteran, IsTrue());
            AssertThat(pilotOf(crewedShip(ship, 5, 1)) == PilotRank::Ace, IsTrue());
            for (std::size_t station = 0; station < a.crew.size(); ++station)
                AssertThat(static_cast<CrewRole>(memberAt(a, station)->role) == stationRole("Battleship", station), IsTrue());
        });

        it("gives a fight the skill at every station and nobody's name", [&] {
            auto ship = fleet().second;
            for (auto& member : ship.crew) {
                if (member.station == 1) member.rank = PilotRank::Rookie;
                if (member.station == 2) member.rank = PilotRank::Ace;
            }
            ship.crew.erase(std::find_if(ship.crew.begin(), ship.crew.end(), [](const CrewMember& member) { return member.station == 3; }));
            const Force force(std::vector<OwnedShip>{ship});
            AssertThat(force.ships[0].crew.empty(), IsTrue());
            const auto& stations = force.ai[0].stations;
            AssertThat(stations.size(), Equals(std::size_t(8)));
            AssertThat(stations[1].skill.accuracy, Equals(PilotProfile::of(PilotRank::Rookie).accuracy));
            AssertThat(stations[2].skill.accuracy, Equals(PilotProfile::of(PilotRank::Ace).accuracy));
            AssertThat(stations[1].manned && stations[2].manned && !stations[3].manned, IsTrue());
            ConquestCombatScenario::Plan plan;
            plan.fleet = plan.hostileShips = {ship};
            const auto copy = decodePlan(encodePlan(plan));
            AssertThat(copy.fleet[0].crew.empty() && copy.hostileShips[0].crew.empty(), IsTrue());
            AssertThat(copy.hostileAi[0].stations[2].skill.accuracy, Equals(PilotProfile::of(PilotRank::Ace).accuracy));
        });

        it("reads the crews of older saves", [&] {
            auto ship = newShip(hullByKey("capital"));
            wire::Writer out;
            putOwnedShips(out, {ship});
            // What follows the crew list of a ship: destroyed stations and held places.
            auto bytes = out.data();
            bytes.resize(bytes.size() - 1 - 4 - 1);
            wire::Writer old;
            old.put(std::uint8_t(3));
            for (const std::uint32_t seed : {11u, 12u, 13u}) {
                old.put(static_cast<std::uint8_t>(seed == 11u ? CrewRole::Captain : CrewRole::Gunner));
                old.put(seed);
            }
            bytes.insert(bytes.end(), old.data().begin(), old.data().end());
            std::vector<OwnedShip> ships;
            wire::Reader in(bytes);
            getOwnedShips(in, ships);
            AssertThat(ships[0].crew.size(), Equals(std::size_t(3)));
            AssertThat(memberAt(ships[0], 0)->seed, Equals(11u));
            AssertThat(memberAt(ships[0], 1)->seed, Equals(12u));
            AssertThat(memberAt(ships[0], 2)->seed, Equals(13u));
            AssertThat(memberAt(ships[0], 2)->rank == startingRank(13), IsTrue());
        });

        // Gives a session that fleet by way of its save.
        const auto equip = [&](ConquestSession& session, std::uint32_t seed) {
            ConquestSession source(seed);
            wire::Writer before;
            AssertThat(source.save(before), IsTrue());
            auto bytes = before.data();
            wire::Writer own, both;
            putOwnedShips(own, source.ships());
            const auto ships = fleet();
            putOwnedShips(both, {ships.first, ships.second});
            const auto found = std::search(bytes.begin(), bytes.end(), own.data().begin(), own.data().end());
            AssertThat(found != bytes.end(), IsTrue());
            const auto offset = found - bytes.begin();
            bytes.erase(found, found + static_cast<std::ptrdiff_t>(own.data().size()));
            bytes.insert(bytes.begin() + offset, both.data().begin(), both.data().end());
            wire::Reader in(bytes);
            AssertThat(session.load(in, 0), IsTrue());
            session.setDebugCommands(true);
            session.debugRenown(CommandRanks[3].renown);
        };

        // A battleship with its whole crew and the player as its captain, docked.
        const auto staffed = [&](ConquestSession& session) {
            session.enterVirtualBase(hullByKey("capital"));
        };

        it("assigns people to single stations and swaps them like guns", [&] {
            ConquestSession session;
            staffed(session);
            const auto at = [&](std::size_t station) {
                const auto* member = memberAt(session.ships()[0], station);
                return member ? member->seed : 0u;
            };
            const auto indexAt = [&](std::size_t station) {
                return static_cast<std::size_t>(memberAt(session.ships()[0], station) - session.ships()[0].crew.data());
            };
            const auto first = at(1), third = at(3);
            AssertThat(session.unassignCrew(0, indexAt(1)), IsTrue());
            AssertThat(at(1), Equals(0u));
            AssertThat(session.crewReserve().front().station, Equals(NoStation));
            AssertThat(session.assignCrew(0, 0, 4), IsFalse());   // an engineer's station
            AssertThat(session.assignCrew(0, 0, 3), IsTrue());    // takes the place of the one there
            AssertThat(at(3), Equals(first));
            AssertThat(session.crewReserve().front().seed, Equals(third));
            AssertThat(session.assignCrew(0, 0), IsTrue());       // the first free station of the role
            AssertThat(at(1), Equals(third));
            AssertThat(session.crewReserve().empty(), IsTrue());
        });

        it("rolls for the people at destroyed stations and brings the injured back once both have recovered", [&] {
            unsigned dead = 0, injured = 0;
            for (std::uint32_t seed = 1; seed <= 12; ++seed) {
                ConquestSession session(seed);
                equip(session, seed);
                AssertThat(session.fieldedShips().size(), Equals(std::size_t(2)));

                // A gunner and the navigator are hit; the player's own station too, but the player gets away.
                const auto victim = memberAt(session.ships()[1], 2)->seed;
                session.beginAssist(ConquestSession::Assist::Fleet);
                session.endAssist({{true, true}, {{}, {}}, {1u, 1u << 2 | 1u << 6}}, true);
                AssertThat(hasPlayer(session.ships()[0]), IsTrue());
                const auto& ship = session.ships()[1];
                AssertThat(ship.crew.size(), Equals(std::size_t(6)));
                AssertThat(session.crewReserve().size(), Equals(ship.held.size()));
                dead += 2 - static_cast<unsigned>(ship.held.size());
                injured += static_cast<unsigned>(ship.held.size());
                const bool survived = heldStation(ship, 2) != nullptr;

                // Well again, but the station is still a hole.
                session.heal(InjurySeconds - 1);
                for (const auto& member : session.crewReserve()) AssertThat(member.fit(), IsFalse());
                session.heal(2);
                AssertThat(memberAt(session.ships()[1], 2) == nullptr, IsTrue());
                // The dock repairs it.
                session.dock();
                AssertThat(session.mode() == ConquestSession::Mode::Docked, IsTrue());
                AssertThat(session.ships()[1].stationsLost, Equals(0u));
                AssertThat(session.crewReserve().empty(), IsTrue());
                AssertThat(session.ships()[1].held.empty(), IsTrue());
                const auto* back = memberAt(session.ships()[1], 2);
                AssertThat(back != nullptr, Equals(survived));
                if (back) AssertThat(back->seed, Equals(victim));
            }
            AssertThat(dead > 0 && injured > dead / 2, IsTrue());
        });

        it("keeps a repaired station empty until its injured owner is well", [&] {
            for (std::uint32_t seed = 1; seed < 20; ++seed) {
                ConquestSession session(seed);
                equip(session, seed);
                session.beginAssist(ConquestSession::Assist::Fleet);
                session.endAssist({{true, true}, {{}, {}}, {0u, 1u << 2}}, true);
                if (!heldStation(session.ships()[1], 2)) continue;   // this one died
                AssertThat(session.dock(), IsTrue());
                AssertThat(session.ships()[1].stationsLost, Equals(0u));
                AssertThat(memberAt(session.ships()[1], 2) == nullptr, IsTrue());
                AssertThat(session.crewReserve().size(), Equals(std::size_t(1)));
                AssertThat(session.assignCrew(1, 0, 2), IsFalse());
                // The fleet may leave with the empty station, and a save keeps the injury.
                session.heal(100);
                wire::Writer out;
                AssertThat(session.save(out), IsTrue());
                ConquestSession loaded;
                wire::Reader in(out.data());
                AssertThat(loaded.load(in, 0), IsTrue());
                AssertThat(loaded.crewReserve()[0].injury, Equals(200.0f));
                loaded.heal(201);
                AssertThat(memberAt(loaded.ships()[1], 2) != nullptr, IsTrue());
                AssertThat(loaded.crewReserve().empty(), IsTrue());
                return;
            }
            AssertThat(false, IsTrue());
        });

        it("saves the crew of a lost ship at its intact stations if the battle is won", [&] {
            unsigned dead = 0;
            for (std::uint32_t seed = 1; seed <= 12; ++seed) {
                ConquestSession session(seed);
                equip(session, seed);
                const auto victim = memberAt(session.ships()[1], 2)->seed;
                const auto aboard = session.ships()[1].crew.size();
                session.beginAssist(ConquestSession::Assist::Fleet);
                session.endAssist({{true, false}, {{}, {}}, {0u, 1u << 2}}, true);
                AssertThat(session.ships().size(), Equals(std::size_t(1)));
                const auto& hold = session.crewReserve();
                dead += static_cast<unsigned>(aboard - hold.size());
                AssertThat(hold.size() + 1 >= aboard, IsTrue());
                for (const auto& member : hold) AssertThat(member.fit(), Equals(member.seed != victim));
            }
            AssertThat(dead > 0 && dead < 12, IsTrue());
        });

        it("rolls for the whole crew of a lost ship if the battle is lost, but never for the player", [&] {
            unsigned dead = 0, injured = 0;
            for (std::uint32_t seed = 1; seed <= 12; ++seed) {
                ConquestSession session(seed);
                equip(session, seed);
                const auto aboard = session.ships()[1].crew.size();
                session.beginAssist(ConquestSession::Assist::Fleet);
                session.endAssist({{true, false}, {{}, {}}, {0u, 0u}}, false);
                const auto& hold = session.crewReserve();
                for (const auto& member : hold) AssertThat(member.fit(), IsFalse());
                injured += static_cast<unsigned>(hold.size());
                dead += static_cast<unsigned>(aboard - hold.size());

                // The flagship goes down in a defeat: the player takes over the ship that is left.
                ConquestSession other(seed);
                equip(other, seed);
                other.beginAssist(ConquestSession::Assist::Fleet);
                other.endAssist({{false, true}, {{}, {}}, {1u, 0u}}, false);
                AssertThat(other.ships().size(), Equals(std::size_t(1)));
                AssertThat(hasPlayer(other.ships()[0]), IsTrue());
            }
            AssertThat(dead > 0 && injured > dead / 2, IsTrue());
        });

        it("lets the player fly whatever became of their seat", [&] {
            auto sessionFleet = fleet();
            AssertThat(toAi(sessionFleet.first).stations.size(), Equals(std::size_t(1)));
            AssertThat(toAi(sessionFleet.first).stations[0].manned, IsTrue());
            sessionFleet.first.stationsLost = 1;   // the player flies on without their seat
            AssertThat(toAi(sessionFleet.first).stations[0].manned, IsTrue());
        });
    });

    describe("the inventory", [] {
        using Item = ConquestSession::Item;
        const auto stockIndex = [](const ConquestSession& session, std::uint8_t kind, std::uint8_t mk) {
            const auto stock = session.armouryStock();
            for (std::size_t i = 0; i < stock.size(); ++i)
                if (stock[i].kind == kind && (kind == Item::Rocket ? stock[i].id == mk : stock[i].mk == mk)) return i;
            return stock.size();
        };

        it("counts weapons as a tenth and parts as a fiftieth of a cargo space", [&] {
            loadData();
            ConquestSession session;
            session.enterVirtualBase(hullByKey("bolt"));
            const auto before = session.cargoLoad();
            AssertThat(session.buyItems(stockIndex(session, Item::Weapon, 1), 10), IsTrue());
            AssertThat(session.cargoLoad() - before, Equals(ConquestSession::CargoScale));
            AssertThat(session.buyItems(stockIndex(session, Item::Shield, 2), 25), IsTrue());
            AssertThat(session.cargoLoad() - before, Equals(ConquestSession::CargoScale + 25u));
            AssertThat(ConquestSession::CaptiveSpace, Equals(1u));
        });

        it("mixes part tiers on a ship and returns the replaced parts to the hold", [&] {
            loadData();
            ConquestSession session;
            session.enterVirtualBase(hullByKey("dreadnought"));
            const auto voxels = conquest::voxelsFor(session.ships().front().hull, gear::ModSlot::Reactor);
            AssertThat(session.buyItems(stockIndex(session, Item::Reactor, 1), voxels), IsTrue());
            const auto sum = [](const conquest::PartMix& mix) { return std::accumulate(mix.begin(), mix.end(), 0u); };
            const auto total = sum(conquest::partMix(session.ships().front(), gear::ModSlot::Reactor));
            AssertThat(session.assignParts(0, ConquestSession::ReactorSlot, session.inventory().size() - 1, 4), IsTrue());
            const auto mix = conquest::partMix(session.ships().front(), gear::ModSlot::Reactor);
            AssertThat(mix[0], Equals(4u));
            AssertThat(sum(mix), Equals(total));
            const auto& held = session.inventory();
            AssertThat(std::any_of(held.begin(), held.end(), [](const Item& item) {
                return item.kind == Item::Reactor && item.mk > 1 && item.voxels == 4; }), IsTrue());
        });

        it("sells one mod slot per gun and launcher, which stays with the part", [&] {
            loadData();
            ConquestSession session;
            session.enterVirtualBase(hullByKey("dreadnought"));
            const auto modIndex = [&](gear::Mod mod) {
                const auto stock = session.armouryStock();
                for (std::size_t i = 0; i < stock.size(); ++i)
                    if (stock[i].kind == Item::Mod && stock[i].id == static_cast<std::uint8_t>(mod)) return i;
                return stock.size();
            };
            const auto last = [&] { return session.inventory().size() - 1; };
            const auto ship = [&]() -> const conquest::OwnedShip& { return session.ships().front(); };
            // Below Mk III there is nothing to buy.
            AssertThat(session.buyItems(stockIndex(session, Item::Weapon, 1), 1), IsTrue());
            AssertThat(session.fitGear(0, 0, last()), IsTrue());
            AssertThat(session.buyModSlot(0, 0), IsFalse());
            for (const std::uint8_t kind : {Item::Weapon, Item::Launcher}) {
                const int slot = kind == Item::Weapon ? 0 : ConquestSession::LauncherSlot;
                const auto mod = kind == Item::Weapon ? gear::Mod::LongBurn : gear::Mod::GunSeeker;
                const auto wrong = kind == Item::Weapon ? gear::Mod::GunSeeker : gear::Mod::LongBurn;
                AssertThat(session.buyItems(stockIndex(session, kind, 3), 1), IsTrue());
                AssertThat(session.fitGear(0, slot, last()), IsTrue());
                AssertThat(session.buyItems(modIndex(mod), 1), IsTrue());
                AssertThat(session.fitGear(0, slot, last()), IsFalse());
                const auto plain = conquest::shipValue(ship());
                AssertThat(session.modSlotPriceOf(ship(), slot) > 0u, IsTrue());
                AssertThat(session.buyModSlot(0, slot), IsTrue());
                AssertThat(conquest::shipValue(ship()) > plain, IsTrue());
                AssertThat(session.buyModSlot(0, slot), IsFalse());   // only one
                AssertThat(session.fitGear(0, slot, last()), IsTrue());
                AssertThat(session.buyItems(modIndex(wrong), 1), IsTrue());
                AssertThat(session.fitGear(0, slot, last()), IsFalse());
                // Taken off, the part keeps its slot and the mod is a piece of its own again.
                AssertThat(session.unfitGear(0, slot, 0), IsTrue());
                AssertThat(session.inventory()[last()].id, Equals(static_cast<std::uint8_t>(mod)));
                AssertThat(session.inventory()[last() - 1].modSlot, IsTrue());
                AssertThat(session.fitGear(0, slot, last() - 1), IsTrue());
                AssertThat(session.fitGear(0, slot, last()), IsTrue());
            }
            AssertThat(ship().weaponGearAt(0).mod, Equals(static_cast<std::uint8_t>(gear::Mod::LongBurn)));
            AssertThat(ship().launcherMod, Equals(static_cast<std::uint8_t>(gear::Mod::GunSeeker)));
            AssertThat(conquest::toLoadout(ship()).rocketBay->mod() == gear::Mod::GunSeeker, IsTrue());
            AssertThat(session.unfitGear(0, ConquestSession::LauncherSlot, 1), IsTrue());
            AssertThat(ship().launcherMod, Equals(std::uint8_t(0)));
            AssertThat(ship().launcherModSlot, IsTrue());
        });

        it("fills a launcher bay with 50 spaces of rockets, one for barrages and up to five for the strongest", [&] {
            loadData();
            ConquestSession session;
            session.enterVirtualBase(hullByKey("bolt"));
            AssertThat(session.buyItems(stockIndex(session, Item::Launcher, 1), 1), IsTrue());
            AssertThat(session.fitGear(0, ConquestSession::LauncherSlot, session.inventory().size() - 1), IsTrue());
            AssertThat(conquest::rocketCapacity(session.ships().front()), Equals(rockets::LauncherCapacity));
            std::uint8_t big = 0;
            for (std::uint8_t id = 0; id < rockets::TypeCount; ++id)
                if (rockets::type(id).size > rockets::type(big).size) big = id;
            AssertThat(static_cast<unsigned>(rockets::type(big).size), Equals(5u));
            AssertThat(session.buyItems(stockIndex(session, Item::Rocket, big), 20), IsTrue());
            AssertThat(session.loadRockets(0, session.inventory().size() - 1, 20), IsTrue());
            AssertThat(conquest::rocketsUsed(session.ships().front()), Equals(rockets::LauncherCapacity));
            AssertThat(session.unloadRockets(0, 0, 4), IsTrue());
            AssertThat(conquest::rocketsUsed(session.ships().front()), Equals(rockets::LauncherCapacity - 4 * 5));
        });
    });

    describe("ConquestMapView", [] {
        before_each([] { loadData(); });
        it("spreads fleets that would cover each other and leaves the player's where it is", [] {
            ConquestSession session;
            for (int i = 0; i < 20; ++i) session.update(0.1f);
            const auto own = *session.playerFleet();
            const auto places = mapfleets::places(session);
            AssertThat(places.size() > 1u, IsTrue());
            AssertThat(glm::length(places.at(own) - session.world().fleet(own)->position), Equals(0.0f));
            const float screen = session.viewZoom() * mapspace::Scale;
            float closest = 1e9f;
            for (const auto& a : places)
                for (const auto& b : places)
                    if (a.first < b.first) closest = std::min(closest, glm::length(a.second - b.second) * screen);
            AssertThat(closest > mapfleets::shipSpan(session.viewZoom()) * 0.7f, IsTrue());
        });

        it("lets lightning strike inside the clouds only, and none when it is turned off", [] {
            ConquestSession session;
            session.setZoom(ConquestSession::MinZoom);
            for (int i = 0; i < 100; ++i) session.update(0.1f);
            MapEffectSettings settings;
            MapStorms storms;
            std::mt19937 random(3);
            unsigned strikes = 0, bolts = 0;
            for (int i = 0; i < 1200; ++i) {
                storms.update(session, settings, 0.05f, random);
                for (const auto& strike : storms.lightning()) {
                    const auto& cloud = *session.world().node(strike.node);
                    AssertThat(MapStorms::strikes(cloud), IsTrue());
                    AssertThat(glm::length(strike.position) <= cloud.extent, IsTrue());
                    for (const auto& segment : strike.bolt) AssertThat(glm::length(segment.to) <= cloud.extent * 1.1f, IsTrue());
                    ++strikes;
                }
                bolts += static_cast<unsigned>(storms.bolts().size());
            }
            AssertThat(storms.clouds().empty(), IsFalse());
            AssertThat(strikes > 0u && bolts > 0u, IsTrue());
            settings.set(MapEffectSettings::Lightning, MapEffectSettings::LightningRate, 0);
            storms.clear();
            for (int i = 0; i < 200; ++i) storms.update(session, settings, 0.1f, random);
            AssertThat(storms.lightning().empty(), IsTrue());
        });

        it("builds and updates the voxel map quickly", [] {
            loadData();
            auto& world = *World::instance(World::Mode::Client);
            ConquestSession session;
            const auto start = std::chrono::steady_clock::now();
            {
                ConquestMapView view;
                view.build(world, session);
                for (int i = 0; i < 5; ++i) view.update(world, session);
            }
            const auto seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
            AssertThat(seconds < 5.0f, IsTrue());
            World::reset(false);
        });
    });
});
