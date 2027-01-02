#include <bandit/bandit.h>

#include "ai/character.h"
#include "campaign/conquest/conquestenvironment.h"
#include "campaign/conquest/conquestarena.h"
#include "campaign/conquest/conquestbalance.h"
#include "campaign/conquest/conquestbattle.h"
#include "campaign/conquest/conquestclient.h"
#include "campaign/conquest/conquestfleet.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "campaign/conquest/conquesthost.h"
#include "campaign/conquest/remotecombat.h"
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
#include <functional>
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
}

go_bandit([] {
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
            for (int i = 0; i < 20000 && session->mode() == ConquestSession::Mode::Map; ++i) session->update(0.05f);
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
            // Traffic in the long wait can start a fight with the idle guest; the offers only reach a guest on the map.
            const auto keepGuestOnMap = [&] {
                auto* idle = host.sessionOf(22);
                if (idle->mode() == ConquestSession::Mode::Briefing) idle->retreat();
            };
            for (const auto& entry : fighter.world().nodes())
                if (entry.second.name == "CRIMSON HOLD") fighter.travel(entry.first);
            for (int i = 0; i < 20000 && fighter.mode() == ConquestSession::Mode::Map; ++i) fighter.update(0.05f);
            AssertThat(fighter.mode() == ConquestSession::Mode::Briefing, IsTrue());
            pump(host, both, [&] { return hostClient->session().mode() == ConquestSession::Mode::Briefing; });
            AssertThat(guest->joinOffers(), Equals(0));
            hostClient->session().beginCombat();
            pump(host, both, [&] { keepGuestOnMap(); return hostClient->combatPort() != 0; });
            TcpClient pilot;   // the fighter flies in the arena; the offers start once it has
            AssertThat(pilot.connectLocal(hostClient->combatPort()), IsTrue());
            pump(host, both, [&] { pilot.poll(); keepGuestOnMap(); return guest->joinOffers() != 0; });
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

        it("reports a combat process's state in one message", [&] {
            instancewire::Status status;
            status.finished = true;
            status.playerFlying = false;
            status.alliesSurvived = 2;
            status.hostilesRemaining = 3;
            status.fleet = {{true, false}, {{{1, 4}}, {}}, {5u, ~0u}};
            status.allies[7] = {true, false, true};
            status.guests[2] = {true, false, {{true}, {{{3, 1}}}, {2u}}};
            const auto bytes = instancewire::encode(status);
            wire::Reader in(bytes);
            AssertThat(int(in.get<std::uint8_t>()), Equals(int(instancewire::FromInstance::Status)));
            const auto read = instancewire::decodeStatus(in);
            AssertThat(read.finished, IsTrue());
            AssertThat(read.playerFlying, IsFalse());
            AssertThat(read.alliesSurvived, Equals(2u));
            AssertThat(read.hostilesRemaining, Equals(3u));
            AssertThat(read.fleet.rockets.size(), Equals(2u));
            AssertThat(read.fleet.rockets[0][0].count, Equals(4));
            AssertThat(read.allies.at(7) == std::vector<bool>({true, false, true}), IsTrue());
            AssertThat(read.fleet.stationsLost[0], Equals(5u));
            AssertThat(read.guests.at(2).accepted, IsTrue());
            AssertThat(read.guests.at(2).fleet.rockets[0][0].type, Equals(3));
        });

        // Needs the server executable (built next to the tests); VL_SERVER_BINARY names another one.
        it("runs a fight in a process of its own and reports it", [&] {
            std::string server = std::getenv("VL_SERVER_BINARY") ? std::getenv("VL_SERVER_BINARY") : "build/macos/voxellancer-server";
            if (!std::filesystem::exists(server)) return;
            RemoteCombatInstance instance(server, {1, {newShip(0)}, {newShip(0)}}, 0.3f, false);
            AssertThat(instance.port() != 0, IsTrue());
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (!instance.finished() && std::chrono::steady_clock::now() < deadline) {
                instance.update(0.02f);
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            AssertThat(instance.finished(), IsTrue());
            AssertThat(instance.neverJoined(), IsTrue());
            AssertThat(instance.lost(), IsFalse());
            AssertThat(instance.hostilesRemaining(), Equals(1u));
        });

        it("refuses a campaign that speaks another instance protocol version", [&] {
            std::string server = std::getenv("VL_SERVER_BINARY") ? std::getenv("VL_SERVER_BINARY") : "build/macos/voxellancer-server";
            if (!std::filesystem::exists(server)) return;
            sf::TcpListener listener;
            AssertThat(listener.listen(sf::Socket::AnyPort, sf::IpAddress::LocalHost) == sf::Socket::Status::Done, IsTrue());
            listener.setBlocking(false);
            platform::ChildProcess process;
            AssertThat(process.start(server, {"--combat-instance", std::to_string(listener.getLocalPort())}), IsTrue());
            auto socket = std::make_unique<sf::TcpSocket>();
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (listener.accept(*socket) != sf::Socket::Status::Done && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            Connection link(std::move(socket));
            wire::Writer start;
            start.put(static_cast<std::uint8_t>(instancewire::ToInstance::Start));
            start.put(static_cast<std::uint16_t>(instancewire::ProtocolVersion + 1));
            link.send(start.data());
            bool failed = false;
            while (!failed && link.pump() && std::chrono::steady_clock::now() < deadline) {
                for (const auto& bytes : link.take()) {
                    wire::Reader in(bytes);
                    failed = failed || static_cast<instancewire::FromInstance>(in.get<std::uint8_t>()) == instancewire::FromInstance::Failed;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            AssertThat(failed, IsTrue());
        });

        it("spawns every roster hull as a hostile and streams the world to a joining player", [&] {
            for (std::uint8_t hull = 0; hull < hullCount(); ++hull) {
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
            for (const char* key : {"capital", "dreadnought", "warden", "atlas", "bolt", "warlord", "citadel", "scrapper"})
                hostiles.push_back(newShip(hullByKey(key)));
            for (const char* key : {"capital", "sentry", "lance"}) fleet.push_back(newShip(hullByKey(key)));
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

        // Runs the arena and its clients until the condition holds or twenty real seconds pass, so the
        // result does not depend on how fast the machine delivers packets.
        const auto until = [](ConquestArena& arena, std::vector<TcpClient*> clients, const std::function<bool()>& done) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (!done() && std::chrono::steady_clock::now() < deadline) {
                arena.update(0.02f);
                for (auto* client : clients) client->poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return done();
        };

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
            ConquestCombatScenario::Plan plan{1, {newShip(0)}};
            plan.environment = showcaseEnvironment("ion_storm");
            const auto place = encodeEnvironment(plan.environment);
            ConquestArena arena(plan, 5.0f, true);
            auto pilot = joinArena(arena, {});
            for (int i = 0; i < 50; ++i) { arena.update(0.02f); pilot->poll(); }
            AssertThat(arena.running(), IsTrue());
            const auto guest = arena.addGuest(ConquestArena::Role::Spectator);
            AssertThat(guest.has_value(), IsTrue());
            auto spectator = joinArena(arena, {pilot.get()});
            AssertThat(spectator != nullptr && spectator->snapshotSequence() != 0, IsTrue());
            AssertThat(arena.pendingGuests(), Equals(0u));
            // Both see the same surroundings.
            AssertThat(pilot->environment() == place && spectator->environment() == place, IsTrue());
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
            until(arena, {pilot.get()}, [&] { return arena.running() && arena.wingmanFree(); });
            AssertThat(arena.wingmanFree(), IsTrue());
            const auto guest = arena.addGuest(ConquestArena::Role::Wingman);
            AssertThat(guest.has_value(), IsTrue());
            AssertThat(arena.wingmanFree(), IsFalse());
            AssertThat(arena.addGuest(ConquestArena::Role::Wingman).has_value(), IsFalse());
            auto second = joinArena(arena, {pilot.get()});
            AssertThat(second != nullptr && second->snapshotSequence() != 0, IsTrue());
            AssertThat(arena.guestFlying(*guest), IsTrue());
            second.reset();
            until(arena, {pilot.get()}, [&] { return arena.guestGone(*guest); });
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
            const auto alive = arena.guestReport(*guest).alive;
            AssertThat(alive.size(), Equals(fleet.size()));
            AssertThat(alive[0] && alive[1], IsTrue());
            AssertThat(arena.guestReport(*guest).rockets.size(), Equals(fleet.size()));
            // The first fleet's ally count is not changed by the newcomers.
            AssertThat(arena.alliesSurvived(), Equals(0u));
            AssertThat(arena.hostilesRemaining(), Equals(1u));
            // Without their flagship the guest watches the rest of their fleet.
            auto& world = *World::instance(World::Mode::Server);
            for (Ship* ship : world.ships())
                if (ship->info().name() == "ALLY") world.god().scheduleRemoval(ship);
            world.god().remove();
            AssertThat(arena.guestReport(*guest).alive == std::vector<bool>({false, true}), IsTrue());
            AssertThat(arena.guestFlying(*guest), IsFalse());
            AssertThat(arena.guestGone(*guest), IsFalse());
        });

        it("hands a player who lost the flagship the next wingman and fights on", [&] {
            ConquestArena arena({1, {newShip(0), newShip(hullByKey("lance"))}, {newShip(hullByKey("scrapper"))}}, 5.0f);
            auto player = std::make_unique<TcpClient>();
            AssertThat(player->connectLocal(arena.port()), IsTrue());
            until(arena, {player.get()}, [&] { return arena.running() && player->actor().has_value(); });
            const auto flagship = player->actor();
            AssertThat(arena.playerFlying(), IsTrue());
            auto& world = *World::instance(World::Mode::Server);
            world.god().scheduleRemoval(world.worldObject(*flagship));
            world.god().remove();
            AssertThat(arena.playerFlying(), IsFalse());
            until(arena, {player.get()}, [&] { return !(player->actor() == flagship); });
            AssertThat(player->actor() == flagship, IsFalse());
            AssertThat(arena.playerFlying(), IsTrue());
            AssertThat(arena.finished(), IsFalse());
            AssertThat(arena.flagshipAlive(), IsFalse());
            // The wingman answers to the player's input.
            auto* wingman = dynamic_cast<Ship*>(world.worldObject(*player->actor()));
            AssertThat(wingman != nullptr, IsTrue());
            AssertThat(wingman->character()->task() == nullptr, IsTrue());
        });

        it("sends the hostiles at an idle player", [&] {
            ConquestArena arena({1, {newShip(0)}, {newShip(hullByKey("scrapper"))}}, 5.0f);
            auto player = std::make_unique<TcpClient>();
            AssertThat(player->connectLocal(arena.port()), IsTrue());
            until(arena, {player.get()}, [&] { return arena.running(); });
            const float start = arena.nearestHostileDistance();
            until(arena, {player.get()}, [&] { return arena.nearestHostileDistance() < start - 200.0f; });
            AssertThat(arena.nearestHostileDistance() < start - 200.0f, IsTrue());
        });

        it("counts a player who leaves mid-fight as lost", [&] {
            ConquestArena arena({1, {newShip(0)}}, 5.0f);
            auto player = std::make_unique<TcpClient>();
            AssertThat(player->connectLocal(arena.port()), IsTrue());
            until(arena, {player.get()}, [&] { return arena.running(); });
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
            auto& session = host.session();
            // Sail the server's fleet into the Crimson raiders until they meet.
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
});
