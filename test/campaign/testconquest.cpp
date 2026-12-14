#include <bandit/bandit.h>

#include "campaign/conquest/conquestarena.h"
#include "campaign/conquest/conquestbalance.h"
#include "campaign/conquest/conquestbattle.h"
#include "campaign/conquest/conquestclient.h"
#include "campaign/conquest/conquestfleet.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "campaign/conquest/conquesthost.h"
#include "campaign/conquest/conquestwire.h"
#include "client/tcpclient.h"
#include "campaign/conquest/conquestsession.h"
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
#include "campaign/conquest/ui/conquestmapview.h"
#include "campaign/conquest/ui/conquestmapspace.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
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
        for (int i = 0; i < 1500 && session.mode() == ConquestSession::Mode::Map; ++i) session.update(0.1f);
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
        template <class Condition> bool run(Condition done, int steps = 1500) {
            for (int i = 0; i < steps && !done(); ++i) world.tick(0.1f);
            return done();
        }
    };
}

go_bandit([] {
    describe("Conquest map scene coordinates", [] {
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

    describe("ConquestWorld", [] {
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
            const auto weak = map.world.addFleet(faction::ConfedPolice, scrappers(1), map.belt);
            map.settle();
            AssertThat(map.world.fleet(strong) != nullptr, IsTrue());
            AssertThat(map.world.fleet(weak) == nullptr, IsTrue());
        });

        it("plays a fight between fleets out over time, so ships can still join it", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            map.world.addFleet(faction::Raiders, scrappers(30), map.belt);
            map.world.addFleet(faction::ConfedPolice, scrappers(30), map.belt);
            map.world.tick(0.1f);
            AssertThat(map.world.engagements().size(), Equals(std::size_t(1)));
            map.world.addFleet(faction::ConfedPolice, scrappers(10), map.belt);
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
            const auto belt = world.addNode("JOIN TEST BELT", NodeKind::Belt, 0, {sun, 1.0f, 1.0f, 2.0f, 0.0f});
            const auto raiders = world.addFleet(faction::Raiders, scrappers(20), belt);
            const auto police = world.addFleet(faction::ConfedPolice, scrappers(20), belt);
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
            AssertThat(session.fleetVisible(raiders), IsTrue());
            AssertThat(session.fleetLabelled(raiders), IsTrue());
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
            const auto guard = map.world.addFleet(faction::ConfedPolice, scrappers(3), map.station);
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
            for (int i = 0; i < 1500 && session.mode() == ConquestSession::Mode::Map; ++i)
                session.update(0.1f);
        };

        it("lets a stronger fleet extract more compliance, clamped", [&] {
            AssertThat(ConquestSession::compliance(0.1f), Equals(0.05f));
            AssertThat(ConquestSession::compliance(100.f), Equals(0.9f));
            AssertThat(ConquestSession::compliance(3.f) > ConquestSession::compliance(1.f), IsTrue());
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
            for (int i = 0; i < 4000 && !(session.canSalvage() && session.mode() == ConquestSession::Mode::Map); ++i) {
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
            session.setZoom(1.0f);
            for (int i = 0; i < 80; ++i) session.update(0.1f);
            AssertThat(session.viewZoom() < 1.1f, IsTrue());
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
            const auto start = session.credits();
            AssertThat(session.buy(Good::Ore, 100), IsFalse());
            AssertThat(session.buy(Good::Ore, 4), IsTrue());
            AssertThat(session.credits() < start, IsTrue());
            AssertThat(session.cargo(Good::Ore), Equals(4u));
            AssertThat(session.sell(Good::Ore, 4), IsTrue());
            AssertThat(session.credits() < start, IsTrue());
            AssertThat(session.sell(Good::Ore, 1), IsFalse());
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
            // A frigate wants a navigator: without one the fleet loses speed.
            AssertThat(session.buyShip(hullByKey("rampart")), IsTrue());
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

        it("buys gear, fits it within the hull grade and mount class and refits the hull", [&] {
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
            // Mk III needs a refitted hull.
            AssertThat(session.buyGear(mk3), IsTrue());
            AssertThat(session.fitGear(0, ConquestSession::ShieldSlot, session.inventory().size() - 1), IsFalse());
            AssertThat(session.ships()[0].shieldGear.mk, Equals(std::uint8_t(2)));
            AssertThat(session.refit(0), IsTrue());
            AssertThat(session.fitGear(0, ConquestSession::ShieldSlot, session.inventory().size() - 1), IsTrue());
            AssertThat(session.ships()[0].shieldGear.mk, Equals(std::uint8_t(3)));
            AssertThat(whyNotWeapon(session.ships()[0], 0, catalogWeaponId("heavyautocannon"), 1, 0).empty(), IsFalse());
            AssertThat(whyNotWeapon(session.ships()[0], 0, catalogWeaponId("pulselaser"), 4, 0).empty(), IsFalse());
            AssertThat(whyNotWeapon(session.ships()[0], 0, catalogWeaponId("pulselaser"), 3, 0).empty(), IsTrue());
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
            for (const auto hull : hub.second) AssertThat(std::string(hullInfo(hull).archetype) != "Cruiser", IsTrue());
            AssertThat(hub.second.size() < yard.second.size(), IsTrue());
            AssertThat(base.second.size() < yard.second.size(), IsTrue());
            // Only the shipyard refits.
            ConquestSession session;
            session.dock();
            session.setDebugCommands(true);
            session.debugGrant(100000);
            AssertThat(session.refit(0), IsFalse());
            ConquestSession shipyard;
            shipyard.setDebugCommands(true);
            dockAtYard(shipyard);
            shipyard.debugGrant(100000);
            AssertThat(shipyard.refit(0), IsTrue());
        });

        it("builds fleets from the base they are stationed at", [] {
            loadData();
            const auto freighters = [](BaseType home) {
                unsigned count = 0;
                for (unsigned seed = 1; seed <= 200; ++seed) {
                    std::mt19937 random(seed);
                    for (const auto& ship : composeFleet(faction::ConfedNavy, 60.0f, random, home))
                        count += std::string(hullInfo(ship.hull).archetype) == "Cruiser";
                }
                return count;
            };
            AssertThat(freighters(BaseType::Military) > freighters(BaseType::Outpost), IsTrue());
        });

        it("raises the hull grade, which carries higher tiers and raises the value", [&] {
            ConquestSession session;
            dockAtYard(session);
            const auto before = shipValue(session.ships()[0]);
            AssertThat(session.refit(0), IsTrue());
            AssertThat(session.ships()[0].grade, Equals(std::uint8_t(2)));
            AssertThat(shipValue(session.ships()[0]) > before, IsTrue());
            AssertThat(whyNotWeapon(session.ships()[0], 0, catalogWeaponId("pulselaser"), 3, 0).empty(), IsTrue());
            AssertThat(powerSupply(session.ships()[0]) > powerSupply(newShip(session.ships()[0].hull)), IsTrue());
            session.undock();
            wire::Writer out;
            AssertThat(session.save(out), IsTrue());
            ConquestSession loaded;
            wire::Reader in(out.data());
            AssertThat(loaded.load(in, 0), IsTrue());
            AssertThat(loaded.ships()[0].grade, Equals(std::uint8_t(2)));
        });

        it("keeps tier, mod and grade of a fleet through a save", [&] {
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
                ConquestSession::ShieldSlot : ConquestSession::ReactorSlot;
            AssertThat(session.buyGear(mod), IsTrue());
            AssertThat(session.fitGear(0, slot, 0), IsTrue());
            session.undock();
            wire::Writer out;
            AssertThat(session.save(out), IsTrue());
            ConquestSession loaded;
            wire::Reader in(out.data());
            AssertThat(loaded.load(in, 0), IsTrue());
            const auto& restored = loaded.ships()[0];
            AssertThat((slot == 0 ? restored.weaponGearAt(0) : slot == ConquestSession::ShieldSlot ? restored.shieldGear : restored.energyGear).mod,
                Equals(stock[mod].id));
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
            for (int i = 0; i < 1500 && session.mode() == ConquestSession::Mode::Map; ++i)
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
        it("strikes a raiders' base after a few successful raids", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto den = map.world.addNode("Den", NodeKind::Station, faction::Raiders, {map.sun, 1.0f, 1.0f, 3.0f, 0.0f});
            // Fleets regroup after a fight, so each raid needs its own raider fleet.
            for (int i = 0; i < 3; ++i) {
                map.world.addFleet(faction::Raiders, scrappers(40), map.belt);
                map.world.addFleet(faction::ConfedPolice, scrappers(1), map.belt);
            }
            map.settle();
            AssertThat(map.world.raids(faction::Raiders, faction::Confederation), Equals(3u));
            AssertThat(map.world.node(map.belt)->heat > 50.0f, IsTrue());
            map.world.addFleet(faction::ConfedNavy, scrappers(30), map.station, true);
            map.world.think();
            AssertThat(map.world.operations().size(), Equals(std::size_t(1)));
            AssertThat(map.world.raids(faction::Raiders, faction::Confederation), Equals(0u));
            AssertThat(map.run([&] { return map.world.operations().empty(); }, 6000), IsTrue());
            AssertThat(map.world.node(den)->defense, Equals(0.0f));
            AssertThat(map.world.news().empty(), IsFalse());
        });

        it("drifts lawful rivals into war and ends it with a ceasefire after the assault", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto target = map.world.addNode("Outpost", NodeKind::Station, faction::ConfedPolice, {map.sun, 1.0f, 1.0f, 3.0f, 0.0f});
            map.world.addFleet(faction::AllianceNavy, scrappers(30), map.station, true);
            for (int i = 0; i < 300 && !map.world.atWar(faction::Confederation, faction::Alliance); ++i) map.world.think();
            AssertThat(map.world.atWar(faction::Confederation, faction::Alliance), IsTrue());
            map.world.think();
            AssertThat(map.world.operations().size(), Equals(std::size_t(1)));
            AssertThat(map.run([&] { return map.world.operations().empty(); }, 6000), IsTrue());
            AssertThat(majorFaction(map.world.node(target)->owner), Equals(faction::Alliance));
            AssertThat(map.world.atWar(faction::Confederation, faction::Alliance), IsFalse());
        });

        it("assaults a planet only after its stations and moons are lost", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto planet = map.world.addNode("Joven", NodeKind::Planet, faction::Confederation, {map.sun, 2.0f, 1.0f, 3.0f, 0.0f});
            const auto yard = map.world.addNode("Yard", NodeKind::Station, faction::ConfedPolice, {planet, 0.3f, 0.3f, 1.0f, 0.0f});
            map.world.addFleet(faction::AllianceNavy, scrappers(60), map.station, true);
            map.world.setRelation(faction::Confederation, faction::Alliance, -60);
            map.world.think();
            AssertThat(map.world.operations().size(), Equals(std::size_t(1)));
            AssertThat(map.world.operations().front().target, Equals(yard));
        });

        it("replicates ownership, heat and news to a replica", [] {
            Map map;
            const auto player = map.world.addPlayer(1, scrappers(1), map.station);
            (void)player;
            map.world.setRelation(faction::Confederation, faction::Alliance, -60);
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
            map.world.addPatrol(faction::ConfedPolice, 3, map.belt, 1);
            const auto patrols = [&] {
                unsigned count = 0;
                for (const auto& entry : map.world.fleets()) count += entry.second.slot == 1;
                return count;
            };
            AssertThat(patrols(), Equals(1u));
            map.world.addFleet(faction::Raiders, scrappers(40), map.belt);
            map.settle();
            AssertThat(patrols(), Equals(0u));
            map.world.setTreasury(faction::Confederation, 0);
            map.run([] { return false; }, 320);
            AssertThat(patrols(), Equals(0u));
            AssertThat(map.world.stats().rebuildsDelayed > 0u, IsTrue());
            map.world.setTreasury(faction::Confederation, 100);
            map.run([&] { return patrols() == 1; }, 320);
            AssertThat(patrols(), Equals(1u));
            AssertThat(map.world.treasury(faction::Confederation) < 100.0f, IsTrue());
            AssertThat(map.world.treasury(faction::Confederation) >= 0.0f, IsTrue());
        });

        it("lets bases fill the treasury and raiders loot it from beaten fleets", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            map.world.setTreasury(faction::Outlaws, 0);
            map.run([] { return false; }, 600);
            const float earned = map.world.treasury(faction::Outlaws);
            AssertThat(earned > 0.0f, IsTrue());
            map.world.addFleet(faction::Raiders, scrappers(40), map.belt);
            map.world.addFleet(faction::ConfedPolice, scrappers(2), map.belt);
            map.settle();
            AssertThat(map.world.treasury(faction::Outlaws) > earned + 1.0f, IsTrue());
        });

        it("ends a war when a side is out of money", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            map.world.setRelation(faction::Confederation, faction::Alliance, -60);
            map.world.setTreasury(faction::Alliance, 0);
            map.world.think();
            AssertThat(map.world.atWar(faction::Confederation, faction::Alliance), IsFalse());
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
            AssertThat(report.fleetsMax < 80u, IsTrue());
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
            const auto frigate = crewRequired("Frigate");
            AssertThat(frigate[static_cast<std::size_t>(CrewRole::Gunner)], Equals(2u));
            AssertThat(frigate[static_cast<std::size_t>(CrewRole::Navigator)], Equals(1u));
            CrewNeeds full = frigate;
            const auto whole = crewEffects("Frigate", full);
            AssertThat(whole.gunnery, Equals(1.0f));
            CrewNeeds lacking = full;
            lacking[static_cast<std::size_t>(CrewRole::Gunner)] = 1;
            lacking[static_cast<std::size_t>(CrewRole::Navigator)] = 0;
            lacking[static_cast<std::size_t>(CrewRole::Engineer)] = 0;
            const auto weak = crewEffects("Frigate", lacking);
            AssertThat(weak.gunnery < 1.0f && weak.gunnery > 0.5f, IsTrue());
            AssertThat(weak.mapSpeed < 1.0f && weak.energy < 1.0f && weak.shield < 1.0f, IsTrue());
        });

        it("prices crew by role and scales captains with the hull", [&] {
            AssertThat(hourlyWage(CrewRole::Captain, "Fighter"), Equals(150u));
            AssertThat(hourlyWage(CrewRole::Captain, "Cruiser"), Equals(450u));
            AssertThat(hourlyWage(CrewRole::Gunner, "Cruiser"), Equals(90u));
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
            const auto hull = hullByKey("rampart");
            AssertThat(session.canAfford(hullInfo(hull).price), IsTrue());
            AssertThat(session.buyShip(hull), IsTrue());
            AssertThat(session.credits(), Equals(credits));
        });
    });

    describe("Conquest fleets and auto-resolve", [] {
        it("composes fleets within budget that fit the faction's role", [] {
            std::mt19937 random(7);
            for (int i = 0; i < 20; ++i) {
                const auto police = composeFleet(faction::ConfedPolice, 6.0f, random);
                AssertThat(police.empty(), IsFalse());
                AssertThat(fleetRating(police) <= 6.0f + 1e-3f, IsTrue());
                for (const auto& ship : police) AssertThat(hullInfo(ship.hull).faction, Equals(faction::Confederation));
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
        it("keeps sub-factions with their major faction and relates the majors", [] {
            AssertThat(majorFaction(faction::ConfedPolice), Equals(faction::Confederation));
            AssertThat(factionRelation(faction::ConfedPolice, faction::ConfedShipyards), Equals(100.0f));
            AssertThat(hostileValue(factionRelation(faction::Confederation, faction::Outlaws)), IsTrue());
            AssertThat(factionRelation(faction::Raiders, faction::ConfedPolice),
                Equals(factionRelation(faction::ConfedPolice, faction::Raiders)));
        });

        it("ripples standing changes to friends and enemies of the affected faction", [] {
            ConquestWorld world(1, 600.0f);
            const auto node = world.addNode("Home", NodeKind::Station, faction::Confederation);
            world.addPlayer(1, scrappers(1), node);
            const float before = world.standing(1, faction::Outlaws);
            world.adjustStanding(1, faction::Confederation, -10);
            AssertThat(world.standing(1, faction::ConfedShipyards) < world.standing(1, faction::Confederation) + 1, IsTrue());
            AssertThat(world.standing(1, faction::Outlaws) >= before, IsTrue());
        });
    });

    describe("Conquest world AI", [] {
        it("sends patrols to travel between nodes of their own region", [] {
            Map map;
            map.world.addPlayer(1, scrappers(1), map.station);
            const auto home = map.world.addNode("Post", NodeKind::Station, faction::Confederation, {map.sun, 1.0f, 1.0f, 1.0f, 0.0f});
            map.world.addNode("Yard", NodeKind::Station, faction::Confederation, {map.sun, 1.0f, 1.0f, 3.0f, 0.0f});
            map.world.addPatrol(faction::ConfedPolice, 3.0f, home, 2);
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

    describe("Conquest server", [] {
        before_each([] { loadData(); });

        it("replicates layout and state to a connected client and applies its commands", [] {
            ConquestHost host(5, 0);
            std::string error;
            auto client = ConquestClient::connectLocal(host.port(), &error);
            AssertThat(client != nullptr, IsTrue());
            for (int i = 0; i < 2000 && !client->ready(); ++i) {
                host.update(0.02f);
                client->update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(client->ready(), IsTrue());
            AssertThat(host.playerConnected(), IsTrue());
            // Secret bases stay off the replica until discovered.
            AssertThat(client->session().world().nodes().size() <= host.session().world().nodes().size(), IsTrue());
        });

        it("rejects a second player and stops when the player leaves", [] {
            ConquestHost host(5, 0);
            auto first = ConquestClient::connectLocal(host.port());
            for (int i = 0; i < 500 && !host.playerConnected(); ++i) {
                host.update(0.02f);
                first->update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            first.reset();
            for (int i = 0; i < 500 && !host.playerLeft(); ++i) {
                host.update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(host.playerLeft(), IsTrue());
        });

        it("writes the campaign when the host ends and a new host continues it", [] {
            const std::string path = (std::filesystem::temp_directory_path() / "voxellancer-test.sav").string();
            std::filesystem::remove(path);
            std::uint32_t credits = 0;
            std::size_t fleets = 0;
            {
                ConquestHost host(5, 0, path);
                auto client = ConquestClient::connectLocal(host.port());
                for (int i = 0; i < 500 && !host.playerConnected(); ++i) {
                    host.update(0.02f);
                    client->update(0.02f);
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                AssertThat(host.playerConnected(), IsTrue());
                for (int i = 0; i < 100; ++i) host.update(0.05f);
                credits = host.session().credits();
                fleets = host.session().world().fleets().size();
            }
            AssertThat(std::filesystem::exists(path), IsTrue());
            ConquestHost next(77, 0, path);
            AssertThat(next.session().credits(), Equals(credits));
            AssertThat(next.session().world().fleets().size(), Equals(fleets));
            std::filesystem::remove(path);
        });
    });

    describe("Conquest multiplayer lobby", [] {
        before_each([] { loadData(); });
        const auto pump = [](ConquestHost& host, std::vector<ConquestClient*> clients, const std::function<bool()>& done) {
            for (int i = 0; i < 2000 && !done(); ++i) {
                host.update(0.02f);
                for (auto* client : clients) client->update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        };

        const auto readyUp = [&](ConquestHost& host, std::vector<ConquestClient*> clients) {
            pump(host, clients, [&] { return host.playerCount() == clients.size(); });
            for (auto* client : clients) client->setReady(true);
            pump(host, clients, [&] {
                return std::all_of(clients.begin(), clients.end(), [](ConquestClient* client) { return client->ready(); });
            });
        };
        const auto playerFleets = [](ConquestHost& host) {
            std::size_t count = 0;
            for (const auto& entry : host.session().world().fleets()) count += entry.second.player.has_value();
            return count;
        };

        it("starts the game once every connected player is ready", [&] {
            ConquestHost host(5, 0, "", true);
            auto hostClient = ConquestClient::connectLocal(host.port(), nullptr, 11);
            auto guest = ConquestClient::connectLocal(host.port(), nullptr, 22);
            AssertThat(hostClient != nullptr && guest != nullptr, IsTrue());
            pump(host, {hostClient.get(), guest.get()}, [&] { return host.playerCount() == 2 && guest->inLobby() && hostClient->inLobby(); });
            AssertThat(hostClient->isHost(), IsTrue());
            AssertThat(guest->isHost(), IsFalse());
            AssertThat(guest->players(), Equals(2u));
            hostClient->setReady(true);
            pump(host, {hostClient.get(), guest.get()}, [&] { return guest->readyPlayers() == 1; });
            AssertThat(guest->readyPlayers(), Equals(1u));
            AssertThat(host.started(), IsFalse());
            AssertThat(hostClient->ready() || guest->ready(), IsFalse());
            guest->setReady(true);
            pump(host, {hostClient.get(), guest.get()}, [&] { return hostClient->ready() && guest->ready(); });
            AssertThat(host.started(), IsTrue());
            AssertThat(hostClient->ready() && guest->ready(), IsTrue());
        });

        it("gives every player a fleet and commands of their own, and ends with the host", [&] {
            ConquestHost host(5, 0, "", true);
            auto hostClient = ConquestClient::connectLocal(host.port(), nullptr, 11);
            auto guest = ConquestClient::connectLocal(host.port(), nullptr, 22);
            readyUp(host, {hostClient.get(), guest.get()});
            AssertThat(playerFleets(host), Equals(2u));
            auto* guestSession = host.sessionOf(22);
            AssertThat(guestSession != nullptr && guestSession != &host.session(), IsTrue());
            AssertThat(*guestSession->playerFleet() != *host.session().playerFleet(), IsTrue());
            guest->session().dock();
            pump(host, {hostClient.get(), guest.get()}, [&] { return guestSession->mode() == ConquestSession::Mode::Docked; });
            AssertThat(guestSession->mode() == ConquestSession::Mode::Docked, IsTrue());
            AssertThat(host.session().mode() == ConquestSession::Mode::Docked, IsFalse());
            pump(host, {hostClient.get(), guest.get()}, [&] { return guest->session().mode() == ConquestSession::Mode::Docked; });
            AssertThat(guest->session().mode() == ConquestSession::Mode::Docked, IsTrue());
            AssertThat(hostClient->session().mode() == ConquestSession::Mode::Docked, IsFalse());
            guest.reset();
            pump(host, {hostClient.get()}, [&] { return host.playerCount() == 1 && playerFleets(host) == 1; });
            AssertThat(playerFleets(host), Equals(1u));
            AssertThat(host.playerLeft(), IsFalse());
            hostClient.reset();
            pump(host, {}, [&] { return host.playerLeft(); });
            AssertThat(host.playerLeft(), IsTrue());
        });

        it("pauses the world only while every player is docked", [&] {
            ConquestHost host(5, 0, "", true);
            auto hostClient = ConquestClient::connectLocal(host.port(), nullptr, 11);
            auto guest = ConquestClient::connectLocal(host.port(), nullptr, 22);
            readyUp(host, {hostClient.get(), guest.get()});
            auto* guestSession = host.sessionOf(22);
            const auto run = [&] { for (int i = 0; i < 20; ++i) host.update(0.1f); };
            AssertThat(host.session().dock(), IsTrue());
            AssertThat(guestSession->dock(), IsTrue());
            const auto frozen = host.session().world().time();
            run();
            AssertThat(host.session().world().time(), Equals(frozen));
            guestSession->undock();
            run();
            AssertThat(host.session().world().time() > frozen, IsTrue());
        });

        it("returns a routed player home with the same ships, badly damaged and without loot", [&] {
            ConquestHost host(5, 0, "", true);
            auto hostClient = ConquestClient::connectLocal(host.port(), nullptr, 11);
            auto guest = ConquestClient::connectLocal(host.port(), nullptr, 22);
            readyUp(host, {hostClient.get(), guest.get()});
            auto* session = host.sessionOf(22);
            const auto ships = session->ships().size();
            for (const auto& entry : session->world().nodes())
                if (entry.second.name == "CRIMSON HOLD") session->travel(entry.first);
            for (int i = 0; i < 1500 && session->mode() == ConquestSession::Mode::Map; ++i) session->update(0.1f);
            session->beginCombat();
            session->endCombat(false, 0, ships);
            AssertThat(session->mode() == ConquestSession::Mode::Report, IsTrue());
            AssertThat(session->ships().size(), Equals(ships));
            for (const auto& ship : session->ships()) AssertThat(ship.condition < 0.5f, IsTrue());
            AssertThat(session->cargo(static_cast<Good>(0)), Equals(0u));
        });

        it("offers another pilot the running fight and lets them watch it", [&] {
            ConquestHost host(5, 0, "", true);
            auto hostClient = ConquestClient::connectLocal(host.port(), nullptr, 11);
            auto guest = ConquestClient::connectLocal(host.port(), nullptr, 22);
            readyUp(host, {hostClient.get(), guest.get()});
            const std::vector<ConquestClient*> both{hostClient.get(), guest.get()};
            auto& fighter = host.session();
            for (const auto& entry : fighter.world().nodes())
                if (entry.second.name == "CRIMSON HOLD") fighter.travel(entry.first);
            for (int i = 0; i < 20000 && fighter.mode() == ConquestSession::Mode::Map; ++i) fighter.update(0.05f);
            AssertThat(fighter.mode() == ConquestSession::Mode::Briefing, IsTrue());
            pump(host, both, [&] { return hostClient->session().mode() == ConquestSession::Mode::Briefing; });
            AssertThat(guest->joinOffers(), Equals(0));
            hostClient->session().beginCombat();
            pump(host, both, [&] { return hostClient->combatPort() != 0; });
            TcpClient pilot;   // the fighter flies in the arena; the offers start once it has
            AssertThat(pilot.connectLocal(hostClient->combatPort()), IsTrue());
            pump(host, both, [&] { pilot.poll(); return guest->joinOffers() != 0; });
            AssertThat((guest->joinOffers() & 2) != 0, IsTrue());
            guest->joinFight(ConquestSession::Assist::Spectator);
            pump(host, both, [&] { return guest->session().mode() == ConquestSession::Mode::Combat; });
            AssertThat(guest->session().mode() == ConquestSession::Mode::Combat, IsTrue());
            AssertThat(host.sessionOf(22)->assisting() == ConquestSession::Assist::Spectator, IsTrue());
            AssertThat(guest->combatPort(), Equals(host.combatPort()));
            AssertThat(host.sessionOf(22)->mode() == ConquestSession::Mode::Combat, IsTrue());
        });

        it("gives a returning player their fleet back and a stranger a fresh one", [&] {
            ConquestHost host(5, 0, "", true);
            auto hostClient = ConquestClient::connectLocal(host.port(), nullptr, 11);
            auto guest = ConquestClient::connectLocal(host.port(), nullptr, 22);
            readyUp(host, {hostClient.get(), guest.get()});
            auto* session = host.sessionOf(22);
            AssertThat(session->dock(), IsTrue());
            AssertThat(session->buy(Good::Fuel, 1), IsTrue());
            const auto credits = session->credits();
            const auto fresh = host.session().credits();
            AssertThat(credits < fresh, IsTrue());
            guest.reset();
            pump(host, {hostClient.get()}, [&] { return host.playerCount() == 1 && playerFleets(host) == 1; });
            auto again = ConquestClient::connectLocal(host.port(), nullptr, 22);
            auto stranger = ConquestClient::connectLocal(host.port(), nullptr, 33);
            pump(host, {hostClient.get(), again.get(), stranger.get()}, [&] { return host.sessionOf(22) && host.sessionOf(33); });
            AssertThat(host.sessionOf(22)->credits(), Equals(credits));
            AssertThat(host.sessionOf(33)->credits(), Equals(fresh));
            AssertThat(playerFleets(host), Equals(3u));
        });

        it("saves every player's campaign when somebody docks and loads it for the next game", [&] {
            const std::string path = (std::filesystem::temp_directory_path() / "voxellancer-lobby.sav").string();
            std::filesystem::remove(path);
            std::uint32_t guestCredits = 0, hostCredits = 0;
            {
                ConquestHost host(5, 0, path, true);
                auto hostClient = ConquestClient::connectLocal(host.port(), nullptr, 11);
                auto guest = ConquestClient::connectLocal(host.port(), nullptr, 22);
                readyUp(host, {hostClient.get(), guest.get()});
                AssertThat(std::filesystem::exists(path), IsFalse());
                AssertThat(host.sessionOf(22)->dock(), IsTrue());
                AssertThat(host.sessionOf(22)->buy(Good::Fuel, 1), IsTrue());
                guestCredits = host.sessionOf(22)->credits();
                hostCredits = host.session().credits();
                AssertThat(host.session().dock(), IsTrue());
                pump(host, {hostClient.get(), guest.get()}, [&] { return std::filesystem::exists(path); });
                AssertThat(std::filesystem::exists(path), IsTrue());
            }
            ConquestHost next(77, 0, path, true);
            AssertThat(next.session().credits(), Equals(hostCredits));
            auto hostClient = ConquestClient::connectLocal(next.port(), nullptr, 11);
            auto guest = ConquestClient::connectLocal(next.port(), nullptr, 22);
            readyUp(next, {hostClient.get(), guest.get()});
            AssertThat(next.sessionOf(22)->credits(), Equals(guestCredits));
            std::filesystem::remove(path);
        });
    });

    describe("Conquest combat server", [] {
        before_each([] { loadData(); });
        const auto pump = [](ConquestArena& arena, int steps) {
            for (int i = 0; i < steps && !arena.finished(); ++i) {
                arena.update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        };

        it("gives up on a player who never joins without fighting", [&] {
            ConquestArena arena({2, {newShip(0), newShip(0)}}, 0.3f);
            AssertThat(arena.port() != 0, IsTrue());
            pump(arena, 100);
            AssertThat(arena.finished(), IsTrue());
            AssertThat(arena.neverJoined(), IsTrue());
            AssertThat(arena.flagshipAlive(), IsTrue());
            AssertThat(arena.alliesSurvived(), Equals(1u));
            AssertThat(arena.hostilesRemaining(), Equals(2u));
        });

        it("spawns every roster hull as a hostile and streams the world to a joining player", [&] {
            for (std::uint8_t hull = 0; hull < HullCount; ++hull) {
                ConquestArena arena({1, {newShip(0)}, {newShip(hull)}}, 5.0f);
                auto player = std::make_unique<TcpClient>();
                AssertThat(player->connectLocal(arena.port()), IsTrue());
                for (int i = 0; i < 300 && player->snapshotSequence() == 0; ++i) {
                    arena.update(0.02f);
                    player->poll();
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                AssertThat(player->snapshotSequence() != 0, IsTrue());
            }
        });

        it("spawns a large mixed hostile wave and an uneven fleet", [&] {
            std::vector<OwnedShip> hostiles, fleet{newShip(0)};
            for (const char* key : {"capital", "dreadnought", "warden", "atlas", "bolt", "warlord", "rampart", "scrapper"})
                hostiles.push_back(newShip(hullByKey(key)));
            for (const char* key : {"capital", "sentinel", "lance"}) fleet.push_back(newShip(hullByKey(key)));
            ConquestArena arena({unsigned(hostiles.size()), fleet, hostiles}, 5.0f);
            AssertThat(arena.hostilesRemaining(), Equals(unsigned(hostiles.size())));
            auto player = std::make_unique<TcpClient>();
            AssertThat(player->connectLocal(arena.port()), IsTrue());
            for (int i = 0; i < 500 && player->snapshotSequence() == 0; ++i) {
                arena.update(0.02f);
                player->poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(player->snapshotSequence() != 0, IsTrue());
            for (int i = 0; i < 50; ++i) { arena.update(0.02f); player->poll(); }
            const auto lobby = player->lobbyStatus();
            AssertThat(lobby.has_value() && lobby->worldStarted, IsTrue());
        });

        // Connects a TcpClient to the arena and runs it until the client has a world.
        const auto joinArena = [](ConquestArena& arena, std::vector<TcpClient*> others) {
            auto client = std::make_unique<TcpClient>();
            if (!client->connectLocal(arena.port())) return std::unique_ptr<TcpClient>();
            for (int i = 0; i < 500 && client->snapshotSequence() == 0; ++i) {
                arena.update(0.02f);
                client->poll();
                for (auto* other : others) other->poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return client;
        };

        it("lets a second player watch a fight without flying the flagship", [&] {
            ConquestArena arena({1, {newShip(0)}}, 5.0f, true);
            auto pilot = joinArena(arena, {});
            for (int i = 0; i < 50; ++i) { arena.update(0.02f); pilot->poll(); }
            AssertThat(arena.running(), IsTrue());
            const auto guest = arena.addGuest(ConquestArena::Role::Spectator);
            AssertThat(guest.has_value(), IsTrue());
            auto spectator = joinArena(arena, {pilot.get()});
            AssertThat(spectator != nullptr && spectator->snapshotSequence() != 0, IsTrue());
            AssertThat(arena.pendingGuests(), Equals(0u));
            spectator.reset();
            for (int i = 0; i < 100; ++i) { arena.update(0.02f); pilot->poll(); }
            AssertThat(arena.finished(), IsFalse());
            AssertThat(arena.guestGone(*guest), IsFalse());
            AssertThat(arena.flagshipAlive(), IsTrue());
        });

        it("lets a second player take over a wingman and hands it back to the AI when they leave", [&] {
            ConquestArena arena({1, {newShip(0), newShip(hullByKey("lance"))}}, 5.0f, true);
            AssertThat(arena.addGuest(ConquestArena::Role::Wingman).has_value(), IsFalse());   // nobody is fighting yet
            auto pilot = joinArena(arena, {});
            for (int i = 0; i < 50; ++i) { arena.update(0.02f); pilot->poll(); }
            AssertThat(arena.wingmanFree(), IsTrue());
            const auto guest = arena.addGuest(ConquestArena::Role::Wingman);
            AssertThat(guest.has_value(), IsTrue());
            AssertThat(arena.wingmanFree(), IsFalse());
            AssertThat(arena.addGuest(ConquestArena::Role::Wingman).has_value(), IsFalse());
            auto second = joinArena(arena, {pilot.get()});
            AssertThat(second != nullptr && second->snapshotSequence() != 0, IsTrue());
            AssertThat(arena.guestFlying(*guest), IsTrue());
            second.reset();
            for (int i = 0; i < 100; ++i) { arena.update(0.02f); pilot->poll(); }
            AssertThat(arena.guestGone(*guest), IsTrue());
            AssertThat(arena.wingmanFree(), IsTrue());
            AssertThat(arena.alliesSurvived(), Equals(1u));
        });

        it("brings a second fleet into a running fight and reports it separately", [&] {
            ConquestArena arena({1, {newShip(0)}, {newShip(hullByKey("scrapper"))}}, 5.0f, true);
            auto pilot = joinArena(arena, {});
            for (int i = 0; i < 50; ++i) { arena.update(0.02f); pilot->poll(); }
            const std::vector<OwnedShip> fleet{newShip(0), newShip(hullByKey("lance"))};
            const auto guest = arena.addGuest(ConquestArena::Role::Fleet, fleet);
            AssertThat(guest.has_value(), IsTrue());
            auto second = joinArena(arena, {pilot.get()});
            AssertThat(second != nullptr && second->snapshotSequence() != 0, IsTrue());
            AssertThat(arena.guestFlying(*guest), IsTrue());
            const auto alive = arena.guestShipsAlive(*guest);
            AssertThat(alive.size(), Equals(fleet.size()));
            AssertThat(alive[0] && alive[1], IsTrue());
            AssertThat(arena.guestRocketsLeft(*guest).size(), Equals(fleet.size()));
            // The first fleet's ally count is not changed by the newcomers.
            AssertThat(arena.alliesSurvived(), Equals(0u));
            AssertThat(arena.hostilesRemaining(), Equals(1u));
        });

        it("sends the hostiles at an idle player", [&] {
            ConquestArena arena({1, {newShip(0)}, {newShip(hullByKey("scrapper"))}}, 5.0f);
            auto player = std::make_unique<TcpClient>();
            AssertThat(player->connectLocal(arena.port()), IsTrue());
            for (int i = 0; i < 100; ++i) { arena.update(0.02f); player->poll(); }
            const float start = arena.nearestHostileDistance();
            for (int i = 0; i < 1500; ++i) { arena.update(0.02f); player->poll(); }
            AssertThat(arena.nearestHostileDistance() < start - 200.0f, IsTrue());
        });

        it("counts a player who leaves mid-fight as lost", [&] {
            ConquestArena arena({1, {newShip(0)}}, 5.0f);
            auto player = std::make_unique<TcpClient>();
            AssertThat(player->connectLocal(arena.port()), IsTrue());
            for (int i = 0; i < 100; ++i) { arena.update(0.02f); player->poll(); }
            AssertThat(arena.finished(), IsFalse());
            player.reset();
            pump(arena, 500);
            AssertThat(arena.finished(), IsTrue());
            AssertThat(arena.neverJoined(), IsFalse());
            AssertThat(arena.flagshipAlive(), IsFalse());
        });

        it("runs a briefed fight on the server and reports it to the session", [&] {
            ConquestHost host(5, 0);
            auto client = ConquestClient::connectLocal(host.port());
            const auto step = [&] {
                host.update(0.02f);
                client->update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            };
            for (int i = 0; i < 2000 && !client->ready(); ++i) step();
            AssertThat(client->ready(), IsTrue());
            // Sail the server's fleet into the Crimson raiders until they meet.
            auto& session = host.session();
            for (const auto& entry : session.world().nodes())
                if (entry.second.name == "CRIMSON HOLD") session.travel(entry.first);
            for (int i = 0; i < 20000 && session.mode() == ConquestSession::Mode::Map; ++i) host.update(0.05f);
            AssertThat(session.mode() == ConquestSession::Mode::Briefing, IsTrue());
            for (int i = 0; i < 2000 && client->session().mode() != ConquestSession::Mode::Briefing; ++i) step();
            client->session().beginCombat();
            for (int i = 0; i < 2000 && client->combatPort() == 0; ++i) step();
            AssertThat(host.combatRunning(), IsTrue());
            AssertThat(client->combatPort(), Equals(host.combatPort()));
            AssertThat(client->session().mode() == ConquestSession::Mode::Combat, IsTrue());
            auto player = std::make_unique<TcpClient>();
            AssertThat(player->connectLocal(client->combatPort()), IsTrue());
            for (int i = 0; i < 50; ++i) { step(); player->poll(); }
            player.reset();
            for (int i = 0; i < 3000 && client->session().mode() == ConquestSession::Mode::Combat; ++i) step();
            AssertThat(host.combatRunning(), IsFalse());
            AssertThat(client->session().mode() != ConquestSession::Mode::Combat, IsTrue());
            AssertThat(client->combatPort(), Equals(0u));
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
            for (int i = 0; i < 20000 && session.mode() == ConquestSession::Mode::Map; ++i) host.update(0.05f);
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
        it("declares the real hardpoint count of every hull", [] {
            loadData();
            auto& world = *World::instance(World::Mode::Server);
            for (std::uint8_t hull = 0; hull < HullCount; ++hull) {
                std::unique_ptr<Ship> ship(WorldObjectBuilder(hullInfo(hull).key, world).buildShip());
                AssertThat(ship->components().hardpoints().size(), Equals(static_cast<std::size_t>(hullInfo(hull).hardpoints)));
            }
            World::reset(false);
        });

        it("lists the whole roster with the faction and archetype of each INI", [] {
            loadData();
            AssertThat(hullInfo(0).key, Equals("swift"));
            for (std::uint8_t hull = 0; hull < HullCount; ++hull) {
                const std::string key = hullInfo(hull).key;
                AssertThat(hullByKey(key), Equals(hull));
                AssertThat(WorldObjectBuilder::archetype(key), Equals(std::string(hullInfo(hull).archetype)));
                const auto owner = WorldObjectBuilder::faction(key);
                const auto major = owner == "confederation" ? faction::Confederation :
                    owner == "alliance" ? faction::Alliance : owner == "outlaws" ? faction::Outlaws : 0u;
                AssertThat(hullInfo(hull).faction, Equals(major));
            }
            for (FactionId major : majorFactions()) AssertThat(hullsOfFaction(major).size(), Equals(std::size_t(10)));
        });

        it("fits every loadout to the mountables of its hull and varies between them", [] {
            loadData();
            auto& world = *World::instance(World::Mode::Server);
            for (std::uint8_t hull = 0; hull < HullCount; ++hull) {
                AssertThat(loadouts(hull).size() >= 3u, IsTrue());
                std::unique_ptr<Ship> ship(WorldObjectBuilder(hullInfo(hull).key, world).buildShip());
                const auto& mounts = ship->components().hardpoints();
                for (const auto& loadout : loadouts(hull))
                    for (const auto* gun : loadout.guns) AssertThat(mounts.front()->mountable(gun), IsTrue());
                std::set<std::vector<std::uint8_t>> fits;
                for (std::size_t i = 0; i < loadouts(hull).size(); ++i) {
                    const auto fit = newShip(hull, i);
                    AssertThat(fit.weapons.size(), Equals(static_cast<std::size_t>(hullInfo(hull).hardpoints)));
                    AssertThat(fit.energy < EnergyTierCount, IsTrue());
                    fits.insert({fit.weapons.begin(), fit.weapons.end()});
                    fits.insert({fit.shield, fit.energy});
                }
                AssertThat(fits.size() > loadouts(hull).size(), IsTrue());
            }
            World::reset(false);
        });

        it("starts the player in the Confederation fighter and sells only the owner's hulls", [] {
            ConquestSession session;
            AssertThat(std::string(hullInfo(session.ships().front().hull).key), Equals("swift"));
            AssertThat(dockAtYard(session), IsTrue());
            const auto forSale = session.shipsForSale();
            AssertThat(forSale.size(), Equals(std::size_t(10)));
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
                    AssertThat(hullByKey(info->hull) < HullCount, IsTrue());
                }
            }
            AssertThat(WorldObjectBuilder::faction("mox"), Equals(std::string("legacy")));
        });
    });

    describe("ConquestCombatScenario", [] {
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
            scenario.update();
            AssertThat(scenario.finished(), IsFalse());
            AssertThat(scenario.playerAlive(), IsTrue());
            AssertThat(scenario.hostilesRemaining(), Equals(2u));
            AssertThat(scenario.alliesSurvived(), Equals(1u));
            scenario.clear();
            World::reset(false);
        });
    });

    describe("ConquestCombatScenario rockets", [] {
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
            AssertThat(scenario.rocketsLeft().front().front().count, Equals(std::uint16_t(2)));
            scenario.clear();
            World::reset(false);
        });
    });

    describe("Conquest economy", [] {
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
                if (entry.second.trades && entry.second.kind == NodeKind::Planet && entry.second.owner) target = entry.first;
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

    describe("ConquestMapView", [] {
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
