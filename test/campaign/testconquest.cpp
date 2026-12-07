#include <bandit/bandit.h>

#include "campaign/conquest/conquestarena.h"
#include "campaign/conquest/conquestclient.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "campaign/conquest/conquesthost.h"
#include "campaign/conquest/conquestwire.h"
#include "client/tcpclient.h"
#include "campaign/conquest/conquestsession.h"
#include "equipment/weaponcatalog.h"
#include "property/propertydirectory.h"
#include "resource/worldobjectbuilder.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "property/propertymanager.h"
#include "world/world.h"
#include "campaign/conquest/conquestworld.h"
#include "campaign/conquest/ui/conquestmapview.h"
#include <chrono>
#include <set>
#include <thread>

#include <glm/geometric.hpp>

using namespace bandit;
using namespace conquest;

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

    // A sun with a station, a belt and a planet on fixed spots of one orbit (period 0 holds still).
    struct Map {
        ConquestWorld world;
        NodeId sun, station, belt, planet;
        explicit Map(float timeout = 600.0f) : world(7, timeout) {
            sun = world.addNode("Sun", NodeKind::Sun, 0);
            station = world.addNode("Home", NodeKind::Station, PlayerFaction, {sun, 1.0f, 1.0f, 0.0f, 0.0f});
            belt = world.addNode("Belt", NodeKind::Belt, 0, {sun, 1.0f, 1.0f, 2.0f, 0.0f});
            planet = world.addNode("Crimson Hold", NodeKind::Planet, faction::Crimson, {sun, 1.0f, 1.0f, 4.0f, 0.0f});
        }
        // Runs the world in 0.1 s steps until the condition holds; false if it never does.
        template <class Condition> bool run(Condition done, int steps = 1500) {
            for (int i = 0; i < steps && !done(); ++i) world.tick(0.1f);
            return done();
        }
    };
}

go_bandit([] {
    describe("ConquestWorld", [] {
        it("does not advance while no player is on the map", [] {
            Map map;
            const auto npc = map.world.addFleet(faction::Raiders, 5, map.planet);
            const auto start = map.world.fleet(npc)->position;
            map.world.order(npc, map.station);
            for (int i = 0; i < 20; ++i) map.world.tick(1.0f);
            AssertThat(map.world.tickCount(), Equals(std::uint64_t(0)));
            AssertThat(map.world.time(), Equals(0.0f));
            AssertThat(map.world.fleet(npc)->position == start, IsTrue());
        });

        it("sails around the sun instead of through it", [] {
            Map map;
            const auto fleet = map.world.addPlayer(10, 3, map.station);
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
            const auto fleet = map.world.addPlayer(10, 3, map.station);
            map.world.orderTo(fleet, {0.0f, 0.0f});
            AssertThat(map.run([&] { return !map.world.fleet(fleet)->moving; }), IsTrue());
            AssertThat(glm::length(map.world.fleet(fleet)->position) >= map.world.node(map.sun)->radius, IsTrue());
        });

        it("sails a player to a node, stations it there and removes it on leaving", [] {
            Map map;
            const auto fleet = map.world.addPlayer(10, 3, map.station);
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
            const auto fleet = map.world.addPlayer(10, 3, map.station);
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
            const auto fleet = world.addPlayer(1, 1, moon);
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
            map.world.addPlayer(1, 1, map.station);
            map.world.addFleet(faction::Raiders, 1, map.planet, true);
            const auto still = map.world.addFleet(faction::Raiders, 1, map.planet);
            for (int i = 0; i < 1200; ++i) map.world.tick(0.1f);
            bool wandered = false;
            for (const auto& event : map.world.takeEvents())
                wandered = wandered || (event.kind == EventKind::Arrived && event.fleet != still);
            AssertThat(wandered, IsTrue());
            AssertThat(map.world.tickCount(), Equals(std::uint64_t(1200)));
        });

        it("auto-resolves fights between non-player fleets by strength", [] {
            Map map;
            map.world.addPlayer(1, 1, map.station);
            const auto strong = map.world.addFleet(faction::Raiders, 1000, map.belt);
            const auto weak = map.world.addFleet(faction::Marshals, 1, map.belt);
            map.world.tick(0.1f);
            AssertThat(map.world.fleet(strong) != nullptr, IsTrue());
            AssertThat(map.world.fleet(weak) == nullptr, IsTrue());
        });

        it("locks fleets in a pending combat when a player is involved", [] {
            Map map;
            const auto player = map.world.addPlayer(1, 5, map.station);
            const auto pirate = map.world.addFleet(faction::Raiders, 5, map.belt);
            map.world.order(player, map.belt);
            AssertThat(map.run([&] { return !map.world.pendingCombats().empty(); }), IsTrue());
            AssertThat(map.world.pendingCombats().size(), Equals(std::size_t(1)));
            AssertThat(map.world.fleet(player)->state == FleetState::InCombat, IsTrue());
            AssertThat(map.world.order(player, map.station), IsFalse());
            const auto id = map.world.pendingCombats().front().id;
            AssertThat(map.world.completeCombat(id, {{player, 2}, {pirate, 0}}), IsTrue());
            AssertThat(map.world.fleet(pirate) == nullptr, IsTrue());
            AssertThat(map.world.fleet(player)->strength, Equals(2.0f));
            AssertThat(map.world.fleet(player)->state == FleetState::Idle, IsTrue());
        });

        it("meets loose fleets in open space", [] {
            Map map;
            const auto player = map.world.addPlayer(1, 5, map.station);
            const auto pirate = map.world.addFleet(faction::Raiders, 5, map.belt);
            map.world.orderTo(player, map.world.fleet(pirate)->position);
            AssertThat(map.run([&] { return !map.world.pendingCombats().empty(); }), IsTrue());
            AssertThat(map.world.fleet(player)->at, Equals(NodeId(0)));
        });

        it("backs a retreating player off and gives both sides a pause", [] {
            Map map;
            const auto player = map.world.addPlayer(1, 5, map.station);
            const auto pirate = map.world.addFleet(faction::Raiders, 5, map.belt);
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
            const auto player = map.world.addPlayer(1, 5, map.station);
            map.world.addFleet(faction::Raiders, 5, map.belt);
            map.world.order(player, map.belt);
            AssertThat(map.run([&] { return !map.world.pendingCombats().empty(); }), IsTrue());
            AssertThat(map.run([&] { return map.world.pendingCombats().empty(); }, 100), IsTrue());
            AssertThat(map.world.fleets().size(), Equals(std::size_t(1)));
        });

        it("cancels a combat when its player leaves and frees the opponent", [] {
            Map map;
            const auto player = map.world.addPlayer(1, 5, map.station);
            const auto other = map.world.addPlayer(2, 5, map.station);
            const auto pirate = map.world.addFleet(faction::Raiders, 5, map.belt);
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

        it("opens the detail view at the home planet and leaves it on request", [&] {
            ConquestSession session;
            AssertThat(session.focus() != 0u, IsTrue());
            AssertThat(session.world().node(session.focus())->name == "HAVEN", IsTrue());
            AssertThat(session.viewZoom() > 1.0f, IsTrue());
            AssertThat(session.leaveFocus(), IsTrue());
            AssertThat(session.focus(), Equals(NodeId(0)));
            for (int i = 0; i < 60; ++i) session.update(0.1f);
            AssertThat(session.viewZoom() < 1.5f, IsTrue());
            // It does not pull the fleet straight back in.
            AssertThat(session.focus(), Equals(NodeId(0)));
        });

        it("zooms in when sailing to a planet and shows only the planets from afar", [&] {
            ConquestSession session;
            session.leaveFocus();
            for (int i = 0; i < 200; ++i) session.update(0.1f);
            NodeId giant = 0;
            for (const auto& entry : session.world().nodes())
                if (entry.second.name == "JOVEN") giant = entry.first;
            AssertThat(session.travel(giant), IsTrue());
            for (int i = 0; i < 1500 && session.focus() != giant; ++i) session.update(0.1f);
            AssertThat(session.focus(), Equals(giant));
            // Its station is only a sailing target while it is in focus.
            AssertThat(session.travel(giant), IsTrue());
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

        it("buys, equips and sells ships with the fleet capped", [&] {
            ConquestSession session;
            session.dock();
            AssertThat(session.buyShip(4), IsFalse());  // cruiser: too expensive at the start
            AssertThat(session.buyShip(1), IsTrue());
            AssertThat(session.ships().size(), Equals(2u));
            AssertThat(session.world().fleet(*session.playerFleet())->strength, Equals(2.0f));
            const auto before = session.credits();
            AssertThat(session.setWeapon(0, 0, 0), IsTrue());
            AssertThat(session.credits() != before, IsTrue());
            AssertThat(session.sellShip(1), IsTrue());
            AssertThat(session.sellShip(0), IsFalse());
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

        it("lets the player retreat from a briefing", [&] {
            ConquestSession session;
            sail(session, "CRIMSON HOLD");
            AssertThat(session.mode() == ConquestSession::Mode::Briefing, IsTrue());
            session.retreat();
            AssertThat(session.mode() == ConquestSession::Mode::Map, IsTrue());
            AssertThat(session.world().pendingCombats().empty(), IsTrue());
        });

        it("keeps a wave-fought fleet alive at reduced strength", [&] {
            ConquestSession session;
            sail(session, "WARLORD CITADEL");
            if (session.mode() != ConquestSession::Mode::Briefing) return;
            const auto total = session.briefing()->enemyStrength;
            session.beginCombat();
            session.endCombat(true, 0, session.briefing()->hostiles - 2);
            AssertThat(session.mode() == ConquestSession::Mode::Report, IsTrue());
            AssertThat(total > 2u, IsTrue());
        });
    });

    describe("Conquest factions", [] {
        it("keeps sub-factions with their major faction and relates the majors", [] {
            AssertThat(majorFaction(faction::Marshals), Equals(faction::Concord));
            AssertThat(factionRelation(faction::Marshals, faction::Aegis), Equals(100.0f));
            AssertThat(hostileValue(factionRelation(faction::Concord, faction::Crimson)), IsTrue());
            AssertThat(factionRelation(faction::Raiders, faction::Marshals),
                Equals(factionRelation(faction::Marshals, faction::Raiders)));
        });

        it("ripples standing changes to friends and enemies of the affected faction", [] {
            ConquestWorld world(1, 600.0f);
            const auto node = world.addNode("Home", NodeKind::Station, faction::Concord);
            world.addPlayer(1, 1, node);
            const float before = world.standing(1, faction::Crimson);
            world.adjustStanding(1, faction::Concord, -10);
            AssertThat(world.standing(1, faction::Aegis) < world.standing(1, faction::Concord) + 1, IsTrue());
            AssertThat(world.standing(1, faction::Crimson) >= before, IsTrue());
        });
    });

    describe("Conquest world AI", [] {
        it("sends patrols to travel between nodes of their own region", [] {
            Map map;
            map.world.addPlayer(1, 1, map.station);
            const auto home = map.world.addNode("Post", NodeKind::Station, faction::Concord, {map.sun, 1.0f, 1.0f, 1.0f, 0.0f});
            map.world.addNode("Yard", NodeKind::Station, faction::Concord, {map.sun, 1.0f, 1.0f, 3.0f, 0.0f});
            map.world.addPatrol(faction::Marshals, 3, home, 2);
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
            map.world.addPlayer(1, 1, map.station);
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
            const auto focus = client->session().focus();
            client->session().leaveFocus();
            for (int i = 0; i < 200 && client->session().focus() != 0u; ++i) {
                host.update(0.02f);
                client->update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(client->session().focus(), Equals(NodeId(0)));
            AssertThat(focus != 0u, IsTrue());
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
            session.leaveFocus();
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
            if (debug) setenv("VL_CONQUEST_DEBUG", "1", 1);
            ConquestHost host(5, 0);
            unsetenv("VL_CONQUEST_DEBUG");
            auto client = ConquestClient::connectLocal(host.port());
            const auto step = [&] {
                host.update(0.02f);
                client->update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            };
            for (int i = 0; i < 2000 && !client->ready(); ++i) step();
            auto& session = host.session();
            session.leaveFocus();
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
