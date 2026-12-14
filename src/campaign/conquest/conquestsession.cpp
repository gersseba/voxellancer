#include "conquestsession.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <sstream>
#include <stdexcept>

#include "conquestbattle.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    constexpr float CombatTimeoutSeconds = 600.0f;
    // The map opens close on the home planet. Stations and moons show above StationZoom (hysteresis keeps
    // the voxel models from being rebuilt while the zoom hovers around it).
    constexpr float StartZoom = 3.5f, StationZoom = 2.4f, ZoomHysteresis = 0.15f;
    // A fleet is seen from SightBase plus SightPerRating times the square root of its rating (map units;
    // the whole system is about one unit wide).
    // Fractions of the sight range: fully seen at RevealFull, details known at KnownAt.
    constexpr float RevealFull = 0.75f, KnownAt = 0.5f;
    constexpr float SightBase = 0.22f, SightPerRating = 0.1f;

    FleetShips fleetOf(const std::vector<OwnedShip>& ships) {
        FleetShips result;
        for (const auto& ship : ships) result.push_back({ship.hull, 0, ship.condition});
        return result;
    }

    void putCrew(wire::Writer& out, const std::vector<CrewMember>& crew) {
        out.put(static_cast<std::uint8_t>(crew.size()));
        for (const auto& member : crew) {
            out.put(member.role);
            out.put(member.seed);
        }
    }

    void getCrew(wire::Reader& in, std::vector<CrewMember>& crew) {
        crew.assign(in.get<std::uint8_t>(), CrewMember());
        for (auto& member : crew) {
            member.role = in.get<std::uint8_t>();
            member.seed = in.get<std::uint32_t>();
            if (member.role >= CrewRoleCount) throw std::runtime_error("bad crew");
        }
    }

    void putShips(wire::Writer& out, const std::vector<OwnedShip>& ships) {
        out.put(static_cast<std::uint16_t>(ships.size()));
        for (const auto& ship : ships) {
            out.put(ship.hull);
            out.put(ship.shield);
            out.put(ship.energy);
            out.put(ship.grade);
            out.put(ship.condition);
            out.put(ship.shieldGear.mk);
            out.put(ship.shieldGear.mod);
            out.put(ship.energyGear.mk);
            out.put(ship.energyGear.mod);
            out.put(static_cast<std::uint8_t>(ship.weapons.size()));
            for (std::size_t i = 0; i < ship.weapons.size(); ++i) {
                out.put(ship.weapons[i]);
                out.put(ship.weaponGearAt(i).mk);
                out.put(ship.weaponGearAt(i).mod);
            }
            out.put(ship.launcher);
            out.put(static_cast<std::uint8_t>(ship.rocketStock.size()));
            for (const auto& stack : ship.rocketStock) {
                out.put(stack.type);
                out.put(stack.count);
            }
            putCrew(out, ship.crew);
        }
    }

    void putItems(wire::Writer& out, const std::vector<ConquestSession::Item>& items) {
        out.put(static_cast<std::uint32_t>(items.size()));
        for (const auto& item : items) {
            out.put(item.kind);
            out.put(item.id);
            out.put(item.mk);
        }
    }

    void getItems(wire::Reader& in, std::vector<ConquestSession::Item>& items) {
        const auto count = in.get<std::uint32_t>();
        if (count > 100000) throw std::runtime_error("bad item count");
        items.assign(count, ConquestSession::Item());
        for (auto& item : items) {
            item.kind = in.get<std::uint8_t>();
            item.id = in.get<std::uint8_t>();
            item.mk = in.get<std::uint8_t>();
        }
    }

    // Rejects ids that a hand-edited save or a bad message could smuggle in.
    void validate(const OwnedShip& ship) {
        if (ship.hull >= HullCount || ship.shield > ShieldCatalogSize || ship.energy >= EnergyTierCount ||
            ship.grade < 1 || ship.grade > MaxGrade || ship.shieldGear.mk < 1 || ship.shieldGear.mk > gear::MaxMk ||
            ship.energyGear.mk < 1 || ship.energyGear.mk > gear::MaxMk ||
            !gear::validMod(ship.shieldGear.mod) || !gear::validMod(ship.energyGear.mod))
            throw std::runtime_error("bad ship");
        for (std::size_t i = 0; i < ship.weapons.size(); ++i)
            if (ship.weapons[i] > WeaponCatalogSize || ship.weaponGear[i].mk < 1 || ship.weaponGear[i].mk > gear::MaxMk ||
                !gear::validMod(ship.weaponGear[i].mod)) throw std::runtime_error("bad ship");
        if (ship.launcher > gear::MaxMk) throw std::runtime_error("bad ship");
        for (const auto& stack : ship.rocketStock)
            if (stack.type >= rockets::TypeCount || stack.count == 0) throw std::runtime_error("bad ship");
        if (rocketsUsed(ship) > rocketCapacity(ship)) throw std::runtime_error("bad ship");
    }

    void getShips(wire::Reader& in, std::vector<OwnedShip>& ships) {
        ships.assign(in.get<std::uint16_t>(), OwnedShip());
        for (auto& ship : ships) {
            ship.hull = in.get<std::uint8_t>();
            ship.shield = in.get<std::uint8_t>();
            ship.energy = in.get<std::uint8_t>();
            ship.grade = in.get<std::uint8_t>();
            ship.condition = std::clamp(in.get<float>(), 0.05f, 1.0f);
            ship.shieldGear.mk = in.get<std::uint8_t>();
            ship.shieldGear.mod = in.get<std::uint8_t>();
            ship.energyGear.mk = in.get<std::uint8_t>();
            ship.energyGear.mod = in.get<std::uint8_t>();
            ship.weapons.assign(in.get<std::uint8_t>(), 0);
            ship.weaponGear.assign(ship.weapons.size(), Gear());
            for (std::size_t i = 0; i < ship.weapons.size(); ++i) {
                ship.weapons[i] = in.get<std::uint8_t>();
                ship.weaponGear[i].mk = in.get<std::uint8_t>();
                ship.weaponGear[i].mod = in.get<std::uint8_t>();
            }
            ship.launcher = in.get<std::uint8_t>();
            ship.rocketStock.assign(in.get<std::uint8_t>(), rockets::Stack());
            for (auto& stack : ship.rocketStock) {
                stack.type = in.get<std::uint8_t>();
                stack.count = in.get<std::uint16_t>();
            }
            getCrew(in, ship.crew);
            ship.playerOwned = true;
            validate(ship);
        }
    }

    void putCaptives(wire::Writer& out, const std::map<FactionId, unsigned>& captives) {
        out.put(static_cast<std::uint8_t>(captives.size()));
        for (const auto& entry : captives) {
            out.put(entry.first);
            out.put(entry.second);
        }
    }

    void getCaptives(wire::Reader& in, std::map<FactionId, unsigned>& captives) {
        captives.clear();
        for (auto n = in.get<std::uint8_t>(); n > 0; --n) {
            const auto faction = in.get<FactionId>();
            const auto count = in.get<unsigned>();
            if (!factionInfo(faction) || count > 100000) throw std::runtime_error("bad captives");
            captives[faction] = count;
        }
    }

    void putJobs(wire::Writer& out, const std::vector<Job>& jobs) {
        out.put(static_cast<std::uint8_t>(jobs.size()));
        for (const auto& job : jobs) {
            out.put(job.id);
            out.put(static_cast<std::uint8_t>(job.kind));
            out.put(job.offeredAt);
            out.put(static_cast<std::uint8_t>(job.good));
            out.put(job.amount);
            out.put(job.destination);
            out.put(job.faction);
            out.put(job.issuer);
            out.put(job.reward);
            out.put(job.accepted);
            out.put(job.progress);
        }
    }

    void getJobs(wire::Reader& in, std::vector<Job>& jobs) {
        jobs.assign(in.get<std::uint8_t>(), Job());
        for (auto& job : jobs) {
            job.id = in.get<std::uint32_t>();
            job.kind = static_cast<JobKind>(in.get<std::uint8_t>());
            job.offeredAt = in.get<std::uint32_t>();
            job.good = static_cast<Good>(std::min<std::uint8_t>(in.get<std::uint8_t>(), GoodCount - 1));
            job.amount = in.get<unsigned>();
            job.destination = in.get<std::uint32_t>();
            job.faction = in.get<std::uint32_t>();
            job.issuer = in.get<std::uint32_t>();
            job.reward = in.get<std::uint32_t>();
            job.accepted = in.getBool();
            job.progress = in.get<unsigned>();
        }
    }

    // Trading moves the price, so price unit by unit.
    std::uint32_t quote(Market market, Good good, unsigned amount, bool buying, float factor) {
        std::uint32_t total = 0;
        for (unsigned i = 0; i < amount; ++i) {
            if (buying) {
                total += static_cast<std::uint32_t>(std::lround(market.buyPrice(good) * factor));
                market.take(good, 1);
            } else {
                total += static_cast<std::uint32_t>(std::lround(market.sellPrice(good) * factor));
                market.add(good, 1);
            }
        }
        return total;
    }

    constexpr float PriceSwing = 0.15f;   // prices move this much between standing -100 and +100

    // Hubs and settlements stock every commodity (`floor` is the supply of the goods they do not specialise in).
    Market makeMarket(std::initializer_list<std::pair<Good, int>> produced,
        std::initializer_list<std::pair<Good, int>> needed, float floor = 45.0f) {
        Market market;
        market.target.fill(floor);
        market.target[static_cast<std::size_t>(Good::Contraband)] = 0;
        for (const auto& entry : produced)
            market.target[static_cast<std::size_t>(entry.first)] = static_cast<float>(entry.second);
        for (const auto& entry : needed)
            market.target[static_cast<std::size_t>(entry.first)] = static_cast<float>(entry.second);
        market.stock = market.target;
        return market;
    }
}

ConquestSession::ConquestSession(std::uint32_t seed):
    m_ownWorld(seed, CombatTimeoutSeconds), m_world(m_ownWorld), m_wrecks(m_ownWrecks), m_seed(seed), m_random(seed) {
    build();
}

ConquestSession::ConquestSession(CommandSink send):
    m_ownWorld(1, CombatTimeoutSeconds), m_world(m_ownWorld), m_wrecks(m_ownWrecks), m_seed(1), m_random(1), m_send(std::move(send)) {
}

ConquestSession::ConquestSession(ConquestSession& primary, conquest::PlayerKey player):
    m_ownWorld(1, CombatTimeoutSeconds), m_world(primary.m_world), m_wrecks(primary.m_wrecks), m_seed(primary.m_seed),
    m_player(player), m_shared(true), m_home(primary.m_home), m_generation(primary.m_generation),
    m_random(static_cast<std::uint32_t>(primary.m_seed + player)) {
    primary.m_shared = true;
    m_layoutRevision = primary.m_layoutRevision;
    resetPlayer();
    m_world.addPlayer(m_player, fleetOf(fieldedShips()), m_home);
    resetView();
}

bool ConquestSession::send(const Command& command) const {
    m_send(command);
    return true;
}

void ConquestSession::resetPlayer() {
    m_mode = Mode::Map;
    m_tab = Tab::Market;
    m_briefing.reset();
    m_dock = 0;
    m_pan = glm::vec2(0);
    m_credits = StartCredits;
    m_cargo.fill(0);
    m_ships = {newShip(0)};
    m_ships.front().playerOwned = true;
    m_reserve.clear();
    m_offers.clear();
    m_hired.clear();
    m_rescued.clear();
    m_captives.clear();
    m_debt = m_hiredEpoch = 0;
    m_lastYear = yearOf(m_world.time());
    m_loot.clear();
    m_jobs.clear();
    m_nextJob = 1;
    m_message.clear();
}

void ConquestSession::recoverFleet() {
    constexpr float RoutedCondition = 0.25f;
    m_ships = m_beforeCombat.ships;
    m_reserve = m_beforeCombat.reserve;
    for (auto& ship : m_ships) ship.condition = RoutedCondition;
    m_cargo.fill(0);
    m_captives.clear();
    m_loot.clear();
    m_items.clear();
    m_rescued.clear();
    m_world.removePlayer(m_player);
    m_world.addPlayer(m_player, fleetOf(fieldedShips()), m_home);
    syncStrength();
    resetView();
}

void ConquestSession::respawn() {
    m_world.removePlayer(m_player);
    resetPlayer();
    m_world.addPlayer(m_player, fleetOf(fieldedShips()), m_home);
    resetView();
}

void ConquestSession::build() {
    m_world = ConquestWorld(m_seed + m_generation, CombatTimeoutSeconds);
    m_random.seed(m_seed + m_generation);
    resetPlayer();
    m_lastYear = 0;
    m_wrecks.clear();
    // Orbits are ellipses wider than tall so the system fills a widescreen map. Periods are in
    // seconds; the outer bodies need many minutes for a lap.
    auto orbit = [&](NodeId parent, float radius, float phase, float period, float stretch = 2.0f) {
        return Orbit{parent, radius * stretch, radius, phase, period};
    };
    // Five planets circle the sun. The Confederation holds the inner two, the Alliance the outer
    // two and the outlaws the frontier planet between them. Stations, yards and moons orbit
    // their planet and only show once the map zooms in on it. A few bases belong to somebody
    // else than their planet: the Alliance exchange at Joven, a Confederation listening post at
    // Crimson Hold, a rebel hideout at Obsidian and a secret smugglers' nest in Cinder's belt.
    using namespace faction;
    const auto sun = m_world.addNode("SUN", NodeKind::Sun, 0);
    // HAVEN is the home of the civilisation: one lap around the sun is the calendar year.
    const auto haven = m_world.addNode("HAVEN", NodeKind::Planet, Confederation, orbit(sun, 0.32f, 3.2f, YearSeconds));
    const auto home = m_world.addNode("HAVEN STATION", NodeKind::Station, Confederation, orbit(haven, 0.36f, 0.4f, 240, 1.7f));
    const auto yard = m_world.addNode("HAVEN SHIPYARD", NodeKind::Station, ConfedShipyards, orbit(haven, 0.30f, 3.9f, 200, 1.6f));
    const auto arsenal = m_world.addNode("FLEET ARSENAL", NodeKind::Station, ConfedNavy, orbit(haven, 0.42f, 5.4f, 320, 1.6f));
    m_world.addNode("LUNA", NodeKind::Moon, 0, orbit(haven, 0.23f, 2.2f, 150, 1.5f));
    const auto joven = m_world.addNode("JOVEN", NodeKind::Planet, Confederation, orbit(sun, 0.52f, 5.2f, 900));
    const auto exchange = m_world.addNode("ALLIANCE EXCHANGE", NodeKind::Station, AllianceTrade, orbit(joven, 0.36f, 0.3f, 300, 1.7f));
    const auto refinery = m_world.addNode("HELIOS REFINERY", NodeKind::Station, ConfedEnergy, orbit(joven, 0.29f, 2.0f, 260, 1.6f));
    m_world.addNode("EUROPA", NodeKind::Moon, 0, orbit(joven, 0.26f, 4.0f, 180, 1.5f));
    const auto cinder = m_world.addNode("CINDER", NodeKind::Planet, Alliance, orbit(sun, 0.70f, 1.7f, 1100));
    const auto prime = m_world.addNode("CINDER MINES", NodeKind::Station, AllianceMining, orbit(cinder, 0.34f, 1.1f, 260, 1.7f));
    const auto belt = m_world.addNode("CINDER BELT", NodeKind::Belt, AllianceMining, orbit(cinder, 0.28f, 3.0f, 400, 1.9f));
    const auto nest = m_world.addNode("SMUGGLERS' NEST", NodeKind::Station, Smugglers, orbit(cinder, 0.28f, 3.45f, 400, 1.9f));
    m_world.setHidden(nest, true);
    const auto hold = m_world.addNode("CRIMSON HOLD", NodeKind::Planet, Outlaws, orbit(sun, 0.86f, 0.3f, 1600));
    const auto den = m_world.addNode("CRIMSON DEN", NodeKind::Station, Pirates, orbit(hold, 0.34f, 2.4f, 280, 1.7f));
    const auto raiderYard = m_world.addNode("RAIDER YARDS", NodeKind::Station, Raiders, orbit(hold, 0.28f, 4.6f, 240, 1.6f));
    const auto post = m_world.addNode("CONFEDERATION LISTENING POST", NodeKind::Moon, ConfedPolice, orbit(hold, 0.23f, 1.0f, 170, 1.5f));
    const auto obsidian = m_world.addNode("OBSIDIAN", NodeKind::Planet, Alliance, orbit(sun, 0.97f, 2.6f, 2000));
    const auto onyx = m_world.addNode("ONYX EXCHANGE", NodeKind::Station, AllianceTrade, orbit(obsidian, 0.34f, 5.0f, 300, 1.7f));
    const auto navyYard = m_world.addNode("OBSIDIAN YARDS", NodeKind::Station, AllianceNavy, orbit(obsidian, 0.27f, 1.8f, 250, 1.6f));
    const auto watch = m_world.addNode("OBSIDIAN WATCH", NodeKind::Moon, AlliancePolice, orbit(obsidian, 0.22f, 3.6f, 190, 1.5f));
    const auto hideout = m_world.addNode("REBEL HIDEOUT", NodeKind::Station, Rebels, orbit(obsidian, 0.31f, 0.2f, 330, 1.8f));
    // Derelict cruisers drift in the dark. Nobody knows where; a fleet has to pass close by.
    {
        std::vector<std::uint8_t> cruisers;
        for (const auto major : {Confederation, Alliance, Rebels})
            for (const auto hull : hullsOfFaction(major))
                if (std::string(hullInfo(hull).archetype) == "Cruiser") cruisers.push_back(hull);
        const struct { const char* name; NodeId parent; float radius, phase, period; } sites[] = {
            {"WRECK OF THE DAWN VIGIL", sun, 0.62f, 4.4f, 1400}, {"WRECK OF THE IRON TIDE", sun, 1.12f, 1.2f, 2600},
            {"WRECK OF THE LAST WORD", sun, 0.44f, 0.9f, 1000}};
        for (std::size_t i = 0; i < 3 && !cruisers.empty(); ++i) {
            const auto id = m_world.addNode(sites[i].name, NodeKind::Wreck, 0,
                orbit(sites[i].parent, sites[i].radius, sites[i].phase, sites[i].period));
            m_world.setHidden(id, true);
            m_wrecks[id] = cruisers[(i * 2 + m_generation) % cruisers.size()];
        }
    }
    for (const auto id : {home, exchange, onyx}) m_world.setBase(id, BaseType::Hub);
    for (const auto id : {yard, raiderYard, navyYard}) m_world.setBase(id, BaseType::Yard);
    for (const auto id : {arsenal, nest, den, hideout, post, watch}) m_world.setBase(id, BaseType::Military);
    for (const auto id : {haven, joven, cinder, hold, obsidian}) m_world.setBase(id, BaseType::Settlement);
    m_world.setMarket(home, makeMarket({{Good::Alloys, 60}, {Good::Ore, 85}, {Good::Fuel, 70}}, {{Good::Electronics, 15}, {Good::Medicine, 20}}, 65.0f));
    m_world.setMarket(haven, makeMarket({{Good::Luxuries, 85}, {Good::Food, 80}}, {{Good::Fuel, 25}, {Good::Ore, 30}}, 65.0f));
    m_world.setMarket(yard, makeMarket({{Good::Alloys, 75}, {Good::Electronics, 60}}, {{Good::Ore, 40}, {Good::Fuel, 30}}));
    m_world.setMarket(arsenal, makeMarket({{Good::Munitions, 80}, {Good::Fuel, 55}}, {{Good::Electronics, 25}, {Good::Medicine, 25}}));
    m_world.setMarket(exchange, makeMarket({{Good::Electronics, 80}, {Good::Medicine, 75}}, {{Good::Ore, 15}, {Good::Food, 20}}, 65.0f));
    m_world.setMarket(joven, makeMarket({{Good::Luxuries, 70}, {Good::Fuel, 90}, {Good::Food, 60}}, {{Good::Ore, 25}, {Good::Electronics, 20}}, 65.0f));
    m_world.setMarket(refinery, makeMarket({{Good::Fuel, 95}}, {{Good::Ore, 20}}));
    m_world.setMarket(prime, makeMarket({{Good::Alloys, 60}, {Good::Ore, 95}}, {{Good::Food, 20}, {Good::Medicine, 25}}));
    m_world.setMarket(cinder, makeMarket({{Good::Ore, 70}, {Good::Fuel, 40}}, {{Good::Electronics, 25}}, 65.0f));
    m_world.setMarket(nest, makeMarket({{Good::Munitions, 70}, {Good::Contraband, 80}, {Good::Medicine, 90}, {Good::Electronics, 55}}, {{Good::Food, 10}}));
    m_world.setMarket(hold, makeMarket({{Good::Alloys, 65}, {Good::Ore, 90}}, {{Good::Medicine, 10}, {Good::Food, 15}}, 65.0f));
    m_world.setMarket(den, makeMarket({{Good::Munitions, 60}, {Good::Contraband, 90}, {Good::Medicine, 50}}, {{Good::Ore, 20}, {Good::Fuel, 20}}));
    m_world.setMarket(raiderYard, makeMarket({{Good::Alloys, 65}, {Good::Contraband, 70}, {Good::Fuel, 50}}, {{Good::Electronics, 20}}));
    m_world.setMarket(obsidian, makeMarket({{Good::Luxuries, 75}, {Good::Electronics, 85}}, {{Good::Fuel, 10}, {Good::Food, 12}}, 65.0f));
    m_world.setMarket(onyx, makeMarket({{Good::Fuel, 60}}, {{Good::Electronics, 15}}, 65.0f));
    m_world.setMarket(navyYard, makeMarket({{Good::Alloys, 70}, {Good::Munitions, 55}, {Good::Medicine, 40}}, {{Good::Food, 20}}));
    m_home = home;
    m_world.addPlayer(m_player, fleetOf(fieldedShips()), home);
    resetView();
    m_message.clear();
    // Who patrols and trades where; losses are replaced from time to time.
    // Planets keep fleets of their own: defenders, miners and the odd trader.
    m_world.addPatrol(ConfedPolice, 2.5, haven, 1);
    m_world.addPatrol(ConfedEnergy, 2.5, joven, 1);
    m_world.addPatrol(AllianceMining, 2, cinder, 1);
    m_world.addPatrol(Raiders, 3.5, hold, 1);
    m_world.addPatrol(AllianceTrade, 2.5, obsidian, 1);
    m_world.addPatrol(ConfedPolice, 3, home, 2);
    m_world.addPatrol(ConfedPolice, 3, refinery, 1);
    m_world.addPatrol(ConfedPolice, 2, post, 1);
    m_world.addPatrol(ConfedNavy, 14, arsenal, 2);
    m_world.addPatrol(ConfedShipyards, 2.5, yard, 1);
    m_world.addPatrol(ConfedEnergy, 2.5, refinery, 1);
    m_world.addPatrol(AllianceTrade, 2.5, exchange, 2);
    m_world.addPatrol(AlliancePolice, 3, watch, 1);
    m_world.addPatrol(AlliancePolice, 3, exchange, 1);
    m_world.addPatrol(AllianceNavy, 12, navyYard, 1);
    m_world.addPatrol(AllianceMining, 2, prime, 1);
    m_world.addPatrol(AllianceMining, 1.5, belt, 2);
    m_world.addPatrol(Pirates, 5, den, 2);
    m_world.addPatrol(Raiders, 4, raiderYard, 1);
    m_world.addPatrol(Raiders, 4, belt, 1);
    m_world.addPatrol(Smugglers, 3, nest, 1);
    m_world.addPatrol(Rebels, 7, hideout, 2);
    m_world.addPatrol(Smugglers, 3, onyx, 1);
    for (const auto& entry : m_world.nodes())
        if (entry.second.trades) refillOffers(entry.first);
    m_message = "CLICK A PLANET TO SET COURSE. D DOCKS. F SHOWS YOUR STANDING.";
    ++m_layoutRevision;
}

bool ConquestSession::fail(const char* reason) {
    m_message = reason;
    return false;
}

bool ConquestSession::pay(std::uint32_t amount) {
    if (m_unlimitedFunds) return true;
    if (m_credits < amount) return fail("NOT ENOUGH CREDITS");
    m_credits -= amount;
    return true;
}

bool ConquestSession::travel(NodeId destination) {
    if (m_send) return send({CommandKind::Travel, static_cast<std::int32_t>(destination)});
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return false;
    const bool ordered = m_world.order(*fleet, destination);
    if (ordered) m_message = "COURSE SET: " + m_world.node(destination)->name;
    return ordered;
}

bool ConquestSession::travelTo(glm::vec2 point) {
    if (m_send) return send({CommandKind::TravelTo, 0, 0, 0, point.x, point.y});
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return false;
    const bool ordered = m_world.orderTo(*fleet, point);
    if (ordered) m_message = "COURSE SET. CLICK A SYSTEM OR ANY POINT TO CHANGE IT.";
    return ordered;
}

bool ConquestSession::intercept(FleetId target) {
    if (m_send) return send({CommandKind::Intercept, static_cast<std::int32_t>(target)});
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet || !m_world.orderFleet(*fleet, target)) return false;
    m_message = "CLOSING IN ON THE FLEET";
    return true;
}

bool ConquestSession::joinEngagement(std::uint32_t engagement, bool firstSide) {
    if (m_send) {
        if (engagement == 0 || engagement > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
            return false;
        return send({CommandKind::JoinEngagement, static_cast<std::int32_t>(engagement), firstSide ? 0 : 1});
    }
    if (m_mode != Mode::Map) return false;
    const auto fleet = playerFleet();
    if (!fleet || !m_world.joinEngagement(*fleet, engagement, firstSide))
        return fail("THAT FIGHT IS NO LONGER HAPPENING");
    advance({});
    return m_mode == Mode::Briefing;
}

bool ConquestSession::attackContact() {
    if (m_send) return send({CommandKind::Attack});
    const auto fleet = playerFleet();
    const auto* target = m_world.fleet(m_contact);
    if (m_mode != Mode::Contact || !fleet || !target) return false;
    if (target->ward) return fail("THIS CONVOY IS UNDER YOUR PROTECTION");
    const auto faction = target->faction;
    const bool wasHostile = m_world.hostileToPlayer(m_player, faction);
    if (!m_world.engage(*fleet, m_contact)) return fail("THAT FLEET CANNOT BE ATTACKED NOW");
    if (!wasHostile) m_world.adjustStanding(m_player, majorFaction(faction), -15.0f);
    m_mode = Mode::Map;
    m_contact = 0;
    return true;
}

namespace {
    bool convoyRole(FactionId faction) {
        const auto role = factionRole(faction);
        return role == Role::Trader || role == Role::Miner || role == Role::Smuggler;
    }
    bool criminal(FactionId faction) {
        const auto* info = factionInfo(majorFaction(faction));
        return info && info->alignment == Alignment::Criminal;
    }
}

float ConquestSession::compliance(float strengthRatio) {
    return std::clamp(0.35f + 0.35f * (strengthRatio - 1.0f), 0.05f, 0.9f);
}

ConquestSession::Demand ConquestSession::demandOf(FleetId id) const {
    Demand demand;
    const auto* target = m_world.fleet(id);
    const auto fleet = playerFleet();
    if (!target || !fleet || target->player || target->ward || target->docked || target->grace > 0 ||
        target->state != FleetState::Idle || !convoyRole(target->faction))
        return demand;
    demand.possible = true;
    unsigned hold = 0;
    std::uint32_t value = 0;
    for (const auto& ship : target->ships) {
        hold += hullInfo(ship.hull).cargo;
        value += shipValue(newShip(ship.hull, ship.loadout));
    }
    // What it carries is the lot it took from its last base (nothing when it left empty-handed).
    demand.good = target->cargoGood;
    demand.cargo = target->cargo;
    demand.ransom = scaleReward(value / 5);
    demand.chance = compliance(m_world.fleet(*fleet)->strength / std::max(target->strength, 0.1f));
    return demand;
}

bool ConquestSession::scanContact() {
    if (m_send) return send({CommandKind::Demand, 2});
    const auto* target = m_world.fleet(m_contact);
    const auto fleet = playerFleet();
    if (m_mode != Mode::Contact || !target || !fleet) return false;
    if (glm::length(m_world.fleet(*fleet)->position - target->position) > ScanRange) return fail("TOO FAR AWAY TO SCAN");
    if (!target->cargo) m_message = "SCAN: THE HOLD IS EMPTY";
    else m_message = std::string("SCAN: ") + std::to_string(target->cargo) + " " + goodInfo(target->cargoGood).name +
        (target->cargoGood == Good::Contraband ? " (CONTRABAND)" : "");
    return true;
}

bool ConquestSession::demandContact(bool ransom) {
    if (m_send) return send({CommandKind::Demand, ransom ? 1 : 0});
    const auto* target = m_world.fleet(m_contact);
    if (m_mode != Mode::Contact || !target) return false;
    const auto demand = demandOf(m_contact);
    if (!demand.possible) return fail("THIS FLEET CARRIES NOTHING WORTH TAKING OR WAS ROBBED RECENTLY");
    const unsigned room = cargoCapacity() > cargoUsed() ? cargoCapacity() - cargoUsed() : 0;
    if (!ransom && demand.cargo == 0) return fail("THIS FLEET CARRIES NO CARGO");
    if (!ransom && room == 0) return fail("NO ROOM IN THE HOLD");
    const auto faction = target->faction;
    const auto victim = m_contact;
    if (m_random() % 1000 >= static_cast<unsigned>(demand.chance * 1000)) {
        if (!attackContact()) return false;
        m_message = "THEY REFUSE AND OPEN FIRE";
        return true;
    }
    const bool wasHostile = m_world.hostileToPlayer(m_player, faction);
    if (ransom) {
        m_credits += demand.ransom;
        m_message = std::string(factionName(faction)) + " CONVOY PAYS " + std::to_string(demand.ransom) + " CR TO BE LEFT ALONE.";
    } else {
        const unsigned taken = std::min(demand.cargo, room);
        m_cargo[static_cast<std::size_t>(demand.good)] += taken;
        m_world.takeCargo(victim);
        m_message = std::string(factionName(faction)) + " CONVOY HANDS OVER " + std::to_string(taken) + " " + goodInfo(demand.good).name + ".";
    }
    if (!wasHostile) m_world.adjustStanding(m_player, majorFaction(faction), -8.0f);
    m_world.plunder(victim);
    m_message += advanceJobs(JobKind::Raid, majorFaction(faction), 1);
    m_mode = Mode::Map;
    m_contact = 0;
    return true;
}

void ConquestSession::leaveContact() {
    if (m_send) { send({CommandKind::LeaveContact}); return; }
    if (m_mode != Mode::Contact) return;
    m_mode = Mode::Map;
    m_contact = 0;
    m_message = "YOU LEFT THE FLEET ALONE. CLICK A SYSTEM TO SET COURSE.";
}

namespace {
    // How well supplied the workshops of a shipyard or military base are (1 elsewhere): below 0.6 the top gear,
    // top grade and big hulls are not made, below 0.3 not even warships and heavy rockets.
    float workshops(const Node& node) {
        return node.base == BaseType::Yard || node.base == BaseType::Military ? node.readiness : 1.0f;
    }

    // Whose goods a base sells: a base the player took keeps the stock of its former owner.
    FactionId ruler(const Node& node) { return node.owner == PlayerFaction ? node.formerOwner : node.owner; }
}

bool ConquestSession::canDock() const {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return false;
    const auto* ours = m_world.fleet(*fleet);
    const auto* node = m_world.node(ours->at);
    return ours->state == FleetState::Idle && !ours->moving && node && node->trades &&
        !m_world.hostileToPlayer(m_player, node->owner);
}

// Lawful bases scan a docking fleet at close range: contraband is seized and fined, one time in three.
unsigned ConquestSession::customs() {
    const auto* node = m_world.node(m_dock);
    auto& held = m_cargo[static_cast<std::size_t>(Good::Contraband)];
    if (!node || !held || !node->market.lawful || node->owner == PlayerFaction || m_random() % 3) return 0;
    const unsigned seized = held;
    held = 0;
    const auto fine = std::min<std::uint32_t>(m_credits, seized * 40);
    m_credits -= fine;
    m_world.adjustStanding(m_player, node->owner, -4.0f);
    return seized;
}

bool ConquestSession::dock() {
    if (m_send) return send({CommandKind::Dock});
    if (!canDock()) {
        const auto fleet = playerFleet();
        const auto* node = fleet && m_mode == Mode::Map ? m_world.node(m_world.fleet(*fleet)->at) : nullptr;
        if (node && node->trades) return fail("DOCKING REFUSED: THE OWNERS OF THIS STATION ARE HOSTILE TO YOU");
        return false;
    }
    if (const auto* mission = m_world.escort(m_player); mission && mission->state == EscortState::Underway) m_world.abortEscort(m_player);
    m_dock = m_world.fleet(*playerFleet())->at;
    m_mode = Mode::Docked;
    m_tab = Tab::Market;
    m_message = "DOCKED AT " + m_world.node(m_dock)->name;
    if (const auto seized = customs()) m_message += ". CUSTOMS SEIZED " + std::to_string(seized) + " CONTRABAND";
    for (auto& ship : m_ships) ship.condition = 1.0f;
    syncStrength();
    deliverJobs();
    payWages();
    refreshOffers();
    return true;
}

void ConquestSession::undock() {
    if (m_send) { send({CommandKind::Undock}); return; }
    if (m_mode != Mode::Docked) return;
    m_mode = Mode::Map;
    const auto grounded = m_ships.size() - fieldedIndices().size();
    m_message = grounded ? std::to_string(grounded) + " SHIP(S) STAY IN THE HANGAR: NO CAPTAIN. CLICK A SYSTEM TO SET COURSE."
                         : "UNDOCKED. CLICK A SYSTEM TO SET COURSE.";
}

const Market* ConquestSession::market() const {
    return m_mode == Mode::Docked && m_world.node(m_dock) ? &m_world.node(m_dock)->market : nullptr;
}

// The station owner's attitude: a friendly owner sells cheaper and pays better.
float ConquestSession::priceFactor(bool buying) const {
    const auto* node = m_world.node(m_dock);
    if (!node) return 1.0f;
    // A strained base charges more for what it sells (guns, hulls, refits), whoever runs it.
    const float scarcity = buying ? 1.0f + node->market.premium : 1.0f;
    if (!majorFaction(node->owner) || majorFaction(node->owner) == PlayerFaction) return scarcity;
    const float attitude = m_world.standing(m_player, node->owner) / MaxStanding * PriceSwing;
    return (buying ? 1.0f - attitude : 1.0f + attitude) * scarcity;
}

std::uint32_t ConquestSession::hullBuyPrice(std::uint8_t hull) const {
    return static_cast<std::uint32_t>(std::lround(hullInfo(hull).price * (1.0f + (market() ? market()->premium : 0.0f))));
}

std::uint32_t ConquestSession::buyPrice(Good good) const {
    const auto* store = market();
    return store ? static_cast<std::uint32_t>(std::lround(store->buyPrice(good) * priceFactor(true))) : 0u;
}

std::uint32_t ConquestSession::sellPrice(Good good) const {
    const auto* store = market();
    return store ? static_cast<std::uint32_t>(std::lround(store->sellPrice(good) * priceFactor(false))) : 0u;
}

// Doing business raises the owner's opinion a little.
void ConquestSession::trade(float value) {
    if (const auto* node = m_world.node(m_dock); node && majorFaction(node->owner))
        m_world.adjustStanding(m_player, node->owner, std::min(2.0f, value / 1000.0f));
}

unsigned ConquestSession::captiveCount() const {
    unsigned count = 0;
    for (const auto& entry : m_captives) count += entry.second;
    return count;
}

unsigned ConquestSession::cargoUsed() const {
    unsigned used = captiveCount() * CaptiveSpace;
    for (const auto amount : m_cargo) used += amount;
    return used;
}

std::uint32_t ConquestSession::ransomPrice(FactionId captive) const {
    const auto* base = m_mode == Mode::Docked ? m_world.node(m_dock) : nullptr;
    if (!base) return 0;
    const auto owner = majorFaction(ruler(*base));
    if (owner == captive) return scaleReward(250);
    if (criminal(owner)) return scaleReward(100);
    if (criminal(captive)) return scaleReward(150);
    return 0;
}

bool ConquestSession::ransomCaptives(FactionId captive, unsigned count) {
    if (m_send) return send({CommandKind::RansomCaptives, static_cast<std::int32_t>(captive), static_cast<std::int32_t>(count)});
    const auto held = m_captives.find(captive);
    if (m_mode != Mode::Docked || held == m_captives.end()) return false;
    const auto price = ransomPrice(captive);
    if (!price) return fail("THIS BASE WANTS NO CAPTIVES OF THAT KIND");
    const unsigned n = count == 0 ? held->second : std::min(count, held->second);
    m_credits += price * n;
    held->second -= n;
    if (!held->second) m_captives.erase(held);
    const auto owner = majorFaction(ruler(*m_world.node(m_dock)));
    if (owner != PlayerFaction && !criminal(owner)) m_world.adjustStanding(m_player, owner, std::min(6.0f, static_cast<float>(n)));
    m_message = std::to_string(n) + " CAPTIVE(S) HANDED OVER: +" + std::to_string(price * n) + " CREDITS";
    return true;
}

unsigned ConquestSession::cargoCapacity() const {
    unsigned capacity = 0;
    for (const auto& ship : m_ships) capacity += hullInfo(ship.hull).cargo;
    return capacity;
}

bool ConquestSession::buy(Good good, unsigned amount) {
    if (m_send) return send({CommandKind::Buy, static_cast<std::int32_t>(good), static_cast<std::int32_t>(amount)});
    if (m_mode != Mode::Docked || amount == 0) return false;
    auto* store = m_world.market(m_dock);
    if (store->available(good) < amount) return fail("NOT ENOUGH STOCK");
    if (cargoUsed() + amount > cargoCapacity()) return fail("CARGO HOLD FULL");
    const auto cost = quote(*store, good, amount, true, priceFactor(true));
    if (!pay(cost)) return false;
    trade(static_cast<float>(cost));
    store->take(good, amount);
    m_cargo[static_cast<std::size_t>(good)] += amount;
    m_message = "BOUGHT " + std::to_string(amount) + " " + goodInfo(good).name;
    return true;
}

bool ConquestSession::sell(Good good, unsigned amount) {
    if (m_send) return send({CommandKind::Sell, static_cast<std::int32_t>(good), static_cast<std::int32_t>(amount)});
    if (m_mode != Mode::Docked || amount == 0) return false;
    auto& held = m_cargo[static_cast<std::size_t>(good)];
    if (held < amount) return fail("NOT ENOUGH CARGO");
    auto* store = m_world.market(m_dock);
    const auto income = quote(*store, good, amount, false, priceFactor(false));
    m_credits += income;
    trade(static_cast<float>(income));
    store->add(good, amount);
    held -= amount;
    m_message = "SOLD " + std::to_string(amount) + " " + goodInfo(good).name;
    return true;
}

std::vector<std::size_t> ConquestSession::fieldedIndices() const {
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < m_ships.size(); ++i)
        if (i == 0 || hasCaptain(m_ships[i])) indices.push_back(i);
    return indices;
}

std::vector<OwnedShip> ConquestSession::fieldedShips() const {
    std::vector<OwnedShip> fielded;
    for (const auto i : fieldedIndices()) fielded.push_back(m_ships[i]);
    return fielded;
}

void ConquestSession::syncStrength() {
    const auto fleet = playerFleet();
    if (!fleet) return;
    const auto fielded = fieldedShips();
    // The fleet is as quick as its worst navigated ship.
    float pace = 1.0f;
    for (const auto& ship : fielded) pace = std::min(pace, crewOf(ship).mapSpeed);
    m_world.setShips(*fleet, fleetOf(fielded));
    m_world.setPace(*fleet, pace);
}

std::vector<std::uint8_t> ConquestSession::shipsForSale() const {
    const auto* node = m_mode == Mode::Docked ? m_world.node(m_dock) : nullptr;
    if (!node) return {};
    auto hulls = hullsOfFaction(majorFaction(ruler(*node)));
    const auto sells = [&](const std::string& kind) {
        const bool civil = kind == "Courier" || kind == "Freighter" || kind == "Miner";
        switch (node->base) {
        case BaseType::Yard: return true;
        case BaseType::Military: return kind != "Courier" && kind != "Freighter" && kind != "Miner";
        case BaseType::Settlement: return civil || kind == "Fighter" || kind == "Interceptor" || kind == "Gunship";
        case BaseType::Hub: return civil;
        default: return civil || kind == "Fighter";
        }
    };
    const float supply = workshops(*node);
    hulls.erase(std::remove_if(hulls.begin(), hulls.end(), [&](std::uint8_t hull) {
        const std::string kind = hullInfo(hull).archetype;
        if (!sells(kind)) return true;
        const bool civil = kind == "Courier" || kind == "Freighter" || kind == "Miner";
        if (supply < 0.3f && !civil && kind != "Fighter" && kind != "Interceptor") return true;
        return supply < 0.6f && kind == "Cruiser";
    }), hulls.end());
    return hulls;
}

bool ConquestSession::buyShip(std::uint8_t hull) {
    if (m_send) return send({CommandKind::BuyShip, hull});
    if (m_mode != Mode::Docked || hull >= HullCount) return false;
    const auto forSale = shipsForSale();
    if (std::find(forSale.begin(), forSale.end(), hull) == forSale.end())
        return fail("THIS YARD DOES NOT BUILD THAT HULL");
    if (!pay(hullBuyPrice(hull))) return false;
    m_ships.push_back(newShip(hull));
    m_ships.back().playerOwned = true;
    autoCrew();
    syncStrength();
    m_message = std::string("BOUGHT A ") + hullInfo(hull).name;
    return true;
}

bool ConquestSession::sellShip(std::size_t index) {
    if (m_send) return send({CommandKind::SellShip, static_cast<std::int32_t>(index)});
    if (m_mode != Mode::Docked || index >= m_ships.size()) return false;
    if (m_ships.size() == 1) return fail("KEEP AT LEAST ONE SHIP");
    const unsigned capacity = cargoCapacity() - hullInfo(m_ships[index].hull).cargo;
    if (cargoUsed() > capacity) return fail("SELL CARGO FIRST: THE HOLD WOULD OVERFLOW");
    m_credits += shipValue(m_ships[index]) / 2;
    // The crew stays with you and moves to another ship that needs them.
    m_reserve.insert(m_reserve.end(), m_ships[index].crew.begin(), m_ships[index].crew.end());
    m_ships.erase(m_ships.begin() + static_cast<std::ptrdiff_t>(index));
    autoCrew();
    syncStrength();
    m_message = "SHIP SOLD";
    return true;
}

namespace {
    struct Family {
        std::uint32_t faction;
        std::vector<const char*> weapons, shields;
        std::vector<gear::Mod> mods;
    };

    const Family& familyOf(std::uint32_t major) {
        using gear::Mod;
        static const std::vector<Family> families{
            {faction::Confederation, {"pulselaser", "pulselasermk2", "kineticrailgun", "disruptor"}, {"thinshield", "thinshieldmk2", "fluxshield"},
                {Mod::Overcharge, Mod::ColdStart, Mod::CapacitorBank, Mod::HardlightShield}},
            {faction::Alliance, {"heavyautocannon", "pulselaser", "plasmamortar", "barrage"}, {"bulwarkshield", "thinshieldmk2"},
                {Mod::BreakerRound, Mod::HollowPoint, Mod::SurgeCore, Mod::HardlightShield}},
            {faction::Outlaws, {"scattercannon", "pulselaser", "heavyautocannon", "plasmamortar", "barrage", "disruptor"}, {"thinshield", "fluxshield"},
                {Mod::Redline, Mod::HairTrigger, Mod::GamblersCore, Mod::SprintShield, Mod::Overcharge}}};
        for (const auto& family : families)
            if (family.faction == major) return family;
        return families.front();
    }

    std::uint32_t itemValue(const ConquestSession::Item& item) {
        using Item = ConquestSession::Item;
        switch (item.kind) {
        case Item::Weapon: return weaponPriceOf(item.id, item.mk);
        case Item::Shield: return shieldPriceOf(item.id, item.mk);
        case Item::Reactor: return reactorPriceOf(item.id, item.mk);
        case Item::Launcher: return rockets::launcherPrice(item.mk);
        default: return gear::modInfo(static_cast<gear::Mod>(item.id)).price;
        }
    }
}

namespace {
    // Highest Mk of rocket launcher and highest rocket tier a base type sells.
    unsigned launcherMaxMk(BaseType type) {
        switch (type) {
        case BaseType::Military: return 4;
        case BaseType::Yard: case BaseType::Settlement: return 3;
        case BaseType::Hub: return 2;
        default: return 1;
        }
    }
}

std::vector<std::uint8_t> ConquestSession::rocketStock() const {
    std::vector<std::uint8_t> stock;
    const auto* node = m_mode == Mode::Docked ? m_world.node(m_dock) : nullptr;
    if (!node) return stock;
    const unsigned maxTier = workshops(*node) < 0.3f ? std::min(2u, launcherMaxMk(node->base)) : launcherMaxMk(node->base);
    std::mt19937 random(static_cast<std::uint32_t>(m_seed * 2654435761u + node->id * 69069u + year() / 2));
    for (std::uint8_t id = 0; id < rockets::TypeCount; ++id) {
        const auto& rocket = rockets::type(id);
        if (rocket.foundOnly || rocket.tier > maxTier) continue;
        // A settlement's shelf rotates: the heavier rockets are not always there.
        const bool rotates = node->base == BaseType::Settlement && rocket.tier >= 3;
        const bool present = !rotates || random() % 100 < 70;
        if (present) stock.push_back(id);
    }
    return stock;
}

std::uint32_t ConquestSession::rocketBuyPrice(std::uint8_t type) const {
    return static_cast<std::uint32_t>(std::lround(rockets::type(type).price * priceFactor(true)));
}

std::uint32_t ConquestSession::rocketSellPrice(std::uint8_t type) const {
    return static_cast<std::uint32_t>(std::lround(rockets::type(type).price * 0.5f * priceFactor(false)));
}

bool ConquestSession::buyRocket(std::size_t ship, std::uint8_t type, unsigned count) {
    if (m_send) return send({CommandKind::BuyRocket, static_cast<std::int32_t>(ship), type, static_cast<std::int32_t>(count)});
    if (m_mode != Mode::Docked || ship >= m_ships.size() || count == 0 || count > 1000) return false;
    const auto stock = rocketStock();
    if (std::find(stock.begin(), stock.end(), type) == stock.end()) return fail("THIS BASE DOES NOT SELL THAT ROCKET");
    auto& target = m_ships[ship];
    if (!target.launcher) return fail("FIT A ROCKET LAUNCHER FIRST");
    const unsigned size = rockets::type(type).size, free = rocketCapacity(target) - rocketsUsed(target);
    count = std::min(count, free / size);
    if (count == 0) return fail("THE ROCKET BAY IS FULL");
    if (!pay(rocketBuyPrice(type) * count)) return false;
    bool merged = false;
    for (auto& stack : target.rocketStock)
        if (stack.type == type) { stack.count = static_cast<std::uint16_t>(stack.count + count); merged = true; }
    if (!merged) target.rocketStock.push_back({type, static_cast<std::uint16_t>(count)});
    m_message = "BOUGHT " + std::to_string(count) + " " + rockets::type(type).name;
    if (!rockets::fires(target.launcher, rockets::type(type))) m_message += " (LAUNCHER TOO LOW TO FIRE THEM)";
    return true;
}

bool ConquestSession::sellRocket(std::size_t ship, std::size_t stack, unsigned count) {
    if (m_send) return send({CommandKind::SellRocket, static_cast<std::int32_t>(ship), static_cast<std::int32_t>(stack), static_cast<std::int32_t>(count)});
    if (m_mode != Mode::Docked || ship >= m_ships.size() || stack >= m_ships[ship].rocketStock.size() || count == 0) return false;
    auto& entries = m_ships[ship].rocketStock;
    count = std::min<unsigned>(count, entries[stack].count);
    m_credits += rocketSellPrice(entries[stack].type) * count;
    entries[stack].count = static_cast<std::uint16_t>(entries[stack].count - count);
    if (entries[stack].count == 0) entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(stack));
    m_message = "ROCKETS SOLD";
    return true;
}

bool ConquestSession::moveRocket(std::size_t ship, std::size_t stack, int direction) {
    if (m_send) return send({CommandKind::MoveRocket, static_cast<std::int32_t>(ship), static_cast<std::int32_t>(stack), direction});
    if (m_mode != Mode::Docked || ship >= m_ships.size() || (direction != -1 && direction != 1)) return false;
    auto& entries = m_ships[ship].rocketStock;
    const auto other = static_cast<long>(stack) + direction;
    if (stack >= entries.size() || other < 0 || other >= static_cast<long>(entries.size())) return false;
    std::swap(entries[stack], entries[static_cast<std::size_t>(other)]);
    return true;
}

void ConquestSession::applyRocketsLeft(const std::vector<std::vector<rockets::Stack>>& left) {
    const auto indices = fieldedIndices();
    for (std::size_t i = 0; i < indices.size() && i < left.size(); ++i) m_ships[indices[i]].rocketStock = left[i];
}

std::vector<ConquestSession::Item> ConquestSession::armouryStock() const {
    std::vector<Item> stock;
    const auto* node = m_mode == Mode::Docked ? m_world.node(m_dock) : nullptr;
    if (!node) return stock;
    const auto& family = familyOf(majorFaction(ruler(*node)));
    const auto type = node->base;
    const float supply = workshops(*node);
    unsigned maxMk = type == BaseType::Military ? gear::MaxSoldMk : type == BaseType::Yard || type == BaseType::Settlement ? 3 : 2;
    if (supply < 0.6f) maxMk = std::min(maxMk, 3u);
    if (supply < 0.3f) maxMk = std::min(maxMk, 2u);
    // Stock rotates every two years and differs per base; everything is derived from shared state.
    std::mt19937 random(static_cast<std::uint32_t>(m_seed * 2654435761u + node->id * 40503u + year() / 2));
    const auto chance = [&random](unsigned percent) { return random() % 100 < percent; };
    // Share of the family's guns, shields and reactors on the shelf above Mk I.
    const unsigned weaponShare = type == BaseType::Military ? 90 : type == BaseType::Settlement ? 80 : type == BaseType::Yard ? 50 : 35;
    const unsigned partShare = type == BaseType::Yard ? 80 : type == BaseType::Settlement ? 70 : type == BaseType::Military ? 60 : 40;
    // Military bases sometimes sell mods of any tier, settlements the common and uncommon ones more often.
    if ((type == BaseType::Military && supply >= 0.6f) || type == BaseType::Settlement) {
        std::vector<gear::Mod> pool;
        for (const auto mod : family.mods) if (type == BaseType::Military || gear::modTier(mod) <= 2) pool.push_back(mod);
        const unsigned first = type == BaseType::Military ? 55 : 75, second = type == BaseType::Military ? 25 : 40;
        for (unsigned n = 0; n < 2 && !pool.empty() && chance(n ? second : first); ++n) {
            unsigned total = 0;
            for (const auto mod : pool) total += gear::modWeight(gear::modTier(mod));
            unsigned roll = random() % total;
            for (std::size_t i = 0; i < pool.size(); ++i) {
                const unsigned weight = gear::modWeight(gear::modTier(pool[i]));
                if (roll < weight) {
                    stock.push_back({Item::Mod, static_cast<std::uint8_t>(pool[i]), 1});
                    pool.erase(pool.begin() + static_cast<std::ptrdiff_t>(i));
                    break;
                }
                roll -= weight;
            }
        }
    }
    for (std::uint8_t mk = 1; mk <= (supply < 0.3f ? std::min(2u, launcherMaxMk(type)) : launcherMaxMk(type)); ++mk) stock.push_back({Item::Launcher, 0, mk});
    for (std::uint8_t mk = 1; mk <= maxMk; ++mk) {
        // The first of each kind is always on the shelf.
        for (const auto key : family.weapons)
            if (mk == 1 || key == family.weapons.front() || chance(weaponShare)) stock.push_back({Item::Weapon, catalogWeaponId(key), mk});
        for (const auto key : family.shields)
            if (mk == 1 || key == family.shields.front() || chance(partShare)) stock.push_back({Item::Shield, catalogShieldId(key), mk});
        for (std::uint8_t tier = 0; tier < EnergyTierCount; ++tier)
            if (mk == 1 || tier == 0 || chance(partShare)) stock.push_back({Item::Reactor, tier, mk});
    }
    return stock;
}

std::uint32_t ConquestSession::buyPriceOf(const Item& item) const {
    return static_cast<std::uint32_t>(std::lround(itemValue(item) * priceFactor(true)));
}

std::uint32_t ConquestSession::sellPriceOf(const Item& item) const {
    return static_cast<std::uint32_t>(std::lround(itemValue(item) * 0.5f * priceFactor(false)));
}

bool ConquestSession::buyGear(std::size_t stockIndex) {
    if (m_send) return send({CommandKind::BuyGear, static_cast<std::int32_t>(stockIndex)});
    const auto stock = armouryStock();
    if (stockIndex >= stock.size()) return false;
    if (!pay(buyPriceOf(stock[stockIndex]))) return false;
    m_items.push_back(stock[stockIndex]);
    m_message = "BOUGHT GEAR";
    return true;
}

bool ConquestSession::sellGear(std::size_t inventoryIndex) {
    if (m_send) return send({CommandKind::SellGear, static_cast<std::int32_t>(inventoryIndex)});
    if (m_mode != Mode::Docked || inventoryIndex >= m_items.size()) return false;
    m_credits += sellPriceOf(m_items[inventoryIndex]);
    m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
    m_message = "GEAR SOLD";
    return true;
}

bool ConquestSession::fitGear(std::size_t ship, int slot, std::size_t inventoryIndex) {
    if (m_send) return send({CommandKind::FitGear, static_cast<std::int32_t>(ship), slot, static_cast<std::int32_t>(inventoryIndex)});
    if (m_mode != Mode::Docked || ship >= m_ships.size() || inventoryIndex >= m_items.size()) return false;
    auto& target = m_ships[ship];
    target.normalize();
    const Item item = m_items[inventoryIndex];
    const bool weaponSlot = slot >= 0 && slot < static_cast<int>(target.weapons.size());
    if (slot == LauncherSlot) {
        if (item.kind != Item::Launcher) return fail("THAT IS NOT A ROCKET LAUNCHER");
        const std::string problem = whyNotLauncher(target, item.mk);
        if (!problem.empty()) return fail(problem.c_str());
        if (target.launcher) m_items.push_back({Item::Launcher, 0, target.launcher});
        target.launcher = item.mk;
        m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
        m_message = "FITTED";
        return true;
    }
    if (!weaponSlot && slot != ShieldSlot && slot != ReactorSlot) return fail("NO SUCH SLOT");

    // The part that gets replaced goes back to the armoury.
    std::vector<Item> returned;
    const auto giveBack = [&returned](std::uint8_t kind, std::uint8_t id, std::uint8_t mk) {
        if (id || kind == Item::Reactor) returned.push_back({kind, id, mk});
    };
    const auto giveBackMod = [&returned](std::uint8_t mod) {
        if (mod) returned.push_back({Item::Mod, mod, 1});
    };
    std::string why;
    if (item.kind == Item::Mod) {
        const auto slotKind = weaponSlot ? gear::ModSlot::Weapon : slot == ShieldSlot ? gear::ModSlot::Shield : gear::ModSlot::Reactor;
        if (!gear::validMod(item.id) || gear::modInfo(static_cast<gear::Mod>(item.id)).slot != slotKind)
            return fail("THAT MOD DOES NOT FIT THIS SLOT");
        const auto* here = m_world.node(m_dock);
        if (gear::modTier(static_cast<gear::Mod>(item.id)) >= 2 && !(here && (here->base == BaseType::Yard || here->base == BaseType::Military)))
            return fail("ONLY A SHIPYARD OR MILITARY BASE CAN FIT THAT MOD");
        Gear& g = weaponSlot ? target.weaponGear[slot] : slot == ShieldSlot ? target.shieldGear : target.energyGear;
        if (weaponSlot && !target.weapons[slot]) return fail("FIT A WEAPON FIRST");
        giveBackMod(g.mod);
        g.mod = item.id;
    } else if (weaponSlot) {
        if (item.kind != Item::Weapon) return fail("THAT IS NOT A WEAPON");
        why = whyNotWeapon(target, slot, item.id, item.mk, 0);
        if (!why.empty()) return fail(why.c_str());
        giveBack(Item::Weapon, target.weapons[slot], target.weaponGear[slot].mk);
        giveBackMod(target.weaponGear[slot].mod);
        target.weapons[slot] = item.id;
        target.weaponGear[slot] = Gear{item.mk, 0};
    } else if (slot == ShieldSlot) {
        if (item.kind != Item::Shield) return fail("THAT IS NOT A SHIELD");
        why = whyNotShield(target, item.mk, 0);
        if (!why.empty()) return fail(why.c_str());
        giveBack(Item::Shield, target.shield, target.shieldGear.mk);
        giveBackMod(target.shieldGear.mod);
        target.shield = item.id;
        target.shieldGear = Gear{item.mk, 0};
    } else {
        if (item.kind != Item::Reactor) return fail("THAT IS NOT A REACTOR");
        why = whyNotReactor(target, item.mk, 0);
        if (!why.empty()) return fail(why.c_str());
        giveBack(Item::Reactor, target.energy, target.energyGear.mk);
        giveBackMod(target.energyGear.mod);
        target.energy = item.id;
        target.energyGear = Gear{item.mk, 0};
    }
    m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
    m_items.insert(m_items.end(), returned.begin(), returned.end());
    m_message = "FITTED";
    return true;
}

bool ConquestSession::unfitGear(std::size_t ship, int slot, int what) {
    if (m_send) return send({CommandKind::UnfitGear, static_cast<std::int32_t>(ship), slot, what});
    if (m_mode != Mode::Docked || ship >= m_ships.size()) return false;
    auto& target = m_ships[ship];
    target.normalize();
    if (slot == LauncherSlot) {
        if (!target.launcher) return false;
        if (!target.rocketStock.empty()) return fail("SELL OR USE THE ROCKETS FIRST");
        m_items.push_back({Item::Launcher, 0, target.launcher});
        target.launcher = 0;
        m_message = "GEAR REMOVED";
        return true;
    }
    const bool weaponSlot = slot >= 0 && slot < static_cast<int>(target.weapons.size());
    if (!weaponSlot && slot != ShieldSlot && slot != ReactorSlot) return fail("NO SUCH SLOT");
    Gear& g = weaponSlot ? target.weaponGear[slot] : slot == ShieldSlot ? target.shieldGear : target.energyGear;
    if (what == 1) {
        if (!g.mod) return false;
        m_items.push_back({Item::Mod, g.mod, 1});
        g.mod = 0;
        m_message = "MOD REMOVED";
        return true;
    }
    if (slot == ReactorSlot) return fail("A SHIP NEEDS A REACTOR: FIT ANOTHER ONE");
    if (weaponSlot) {
        if (!target.weapons[slot]) return false;
        m_items.push_back({Item::Weapon, target.weapons[slot], g.mk});
        target.weapons[slot] = 0;
    } else {
        if (!target.shield) return false;
        m_items.push_back({Item::Shield, target.shield, g.mk});
        target.shield = 0;
    }
    if (g.mod) m_items.push_back({Item::Mod, g.mod, 1});
    g = Gear();
    m_message = "GEAR REMOVED";
    return true;
}

bool ConquestSession::refit(std::size_t ship) {
    if (m_send) return send({CommandKind::Refit, static_cast<std::int32_t>(ship)});
    if (m_mode != Mode::Docked || ship >= m_ships.size()) return false;
    auto& target = m_ships[ship];
    if (target.grade >= MaxGrade) return fail("THE HULL IS AT ITS HIGHEST GRADE");
    // Your own yard refits for free.
    const auto* base = m_world.node(m_dock);
    const bool own = base && base->owner == PlayerFaction;
    if (!base || (base->base != BaseType::Yard && !own)) return fail("ONLY A SHIPYARD CAN REFIT A HULL");
    if (!own && workshops(*base) < 0.6f && target.grade + 1 >= MaxGrade)
        return fail("THE YARD LACKS THE SUPPLIES FOR A TOP-GRADE REFIT. RELIEVE ITS SUPPLY LINES.");
    if (!own && !pay(static_cast<std::uint32_t>(std::lround(refitPrice(target.hull, target.grade) * priceFactor(true))))) return false;
    ++target.grade;
    m_message = "HULL REFITTED TO GRADE " + std::to_string(target.grade);
    return true;
}

unsigned ConquestSession::activeJobs() const {
    return static_cast<unsigned>(std::count_if(m_jobs.begin(), m_jobs.end(),
        [](const Job& job) { return job.accepted; }));
}

bool ConquestSession::acceptJob(std::uint32_t id) {
    if (m_send) return send({CommandKind::AcceptJob, static_cast<std::int32_t>(id)});
    const auto found = std::find_if(m_jobs.begin(), m_jobs.end(), [&](const Job& job) { return job.id == id; });
    if (m_mode != Mode::Docked || found == m_jobs.end() || found->accepted || found->offeredAt != m_dock)
        return false;
    if (activeJobs() >= MaxActiveJobs) return fail("TOO MANY ACTIVE JOBS");
    if (found->kind == JobKind::Deliver) {
        if (cargoUsed() + found->amount > cargoCapacity()) return fail("NOT ENOUGH CARGO SPACE FOR THE SHIPMENT");
        m_cargo[static_cast<std::size_t>(found->good)] += found->amount;
    }
    if (found->kind == JobKind::Escort) {
        if (m_world.escort(m_player)) return fail("YOU ARE ALREADY ESCORTING A CONVOY");
        if (!m_world.spawnWard(m_player, m_dock, found->destination)) return fail("NO CONVOY IS AVAILABLE");
        notify("THE CONVOY WAITS OUTSIDE FOR " + std::to_string(static_cast<int>(EscortWaitSeconds / 60)) + " MIN. FLY TO IT AND CHOOSE ESCORT.", 0);
    }
    found->accepted = true;
    m_message = "JOB ACCEPTED";
    // Goods already in the hold count straight away.
    deliverJobs();
    return true;
}

// Job pay grows with the player's net worth, so a rich fleet still finds work worth taking.
std::uint32_t ConquestSession::scaleReward(std::uint32_t reward) const {
    double worth = m_credits;
    for (const auto& ship : m_ships) worth += shipValue(ship);
    return static_cast<std::uint32_t>(std::lround(reward * std::clamp(std::sqrt(worth / 3000.0), 1.0, 6.0)));
}

void ConquestSession::refillOffers(NodeId node) {
    const auto* offerer = m_world.node(node);
    const FactionId issuer = offerer ? ruler(*offerer) : 0;
    std::vector<NodeId> traders;
    for (const auto& entry : m_world.nodes())
        if (entry.second.trades && entry.first != node) traders.push_back(entry.first);
    const auto offered = [&] {
        return static_cast<unsigned>(std::count_if(m_jobs.begin(), m_jobs.end(),
            [&](const Job& job) { return job.offeredAt == node && !job.accepted; }));
    };
    const auto type = offerer ? offerer->base : BaseType::Outpost;
    // Hubs post the most work, mostly hauling; military bases want hunters.
    const unsigned slots = type == BaseType::Hub ? 6 : type == BaseType::Settlement ? 4 : type == BaseType::Outpost ? 2 : OffersPerStation;
    const unsigned deliverShare = type == BaseType::Hub ? 85 : type == BaseType::Military ? 30 : 67;
    // Relief offers that outlived their cause are withdrawn.
    m_jobs.erase(std::remove_if(m_jobs.begin(), m_jobs.end(), [&](const Job& job) {
        if (job.accepted || job.offeredAt != node) return false;
        const auto* target = m_world.node(job.destination);
        return job.kind == JobKind::Blockade && (!target || !target->blockaded);
    }), m_jobs.end());
    // The base with the most strain among the others: relief and escort work goes there.
    NodeId strained = 0;
    float strain = 0.3f;
    for (const auto& entry : m_world.nodes())
        if (entry.second.trades && entry.first != node && entry.second.pressure >= strain) { strained = entry.first; strain = entry.second.pressure; }
    const auto sane = [](Good good, Good fallback) { return good == Good::Contraband ? fallback : good; };
    while (offered() < slots && !traders.empty()) {
        Job job;
        job.id = m_nextJob++;
        job.offeredAt = node;
        job.issuer = issuer;
        const auto* hot = strained ? m_world.node(strained) : nullptr;
        const bool blockaded = hot && hot->blockaded && !std::any_of(m_jobs.begin(), m_jobs.end(),
            [&](const Job& other) { return other.kind == JobKind::Blockade && other.destination == strained; });
        if (blockaded && !criminal(issuer) && m_random() % 100 < 50) {
            // Somebody has to break the blockade, and it pays a lot more than ordinary hunting.
            FactionId blockader = 0;
            for (const auto& entry : m_world.fleets())
                if (!entry.second.docked && glm::length(entry.second.position - hot->position) < 0.5f && !entry.second.player &&
                    m_world.atWar(hot->owner, entry.second.faction)) blockader = majorFaction(entry.second.faction);
            if (blockader) {
                job.kind = JobKind::Blockade;
                job.faction = blockader;
                job.destination = strained;
                job.amount = 1 + m_random() % 2;
                job.reward = scaleReward(static_cast<std::uint32_t>((job.amount * 150 + 100) * (2.0f + hot->pressure)));
                m_jobs.push_back(job);
                continue;
            }
        }
        if (hot && m_random() % 100 < 12) {
            // A risky run: the convoy pays for company.
            job.kind = JobKind::Escort;
            job.destination = strained;
            job.reward = scaleReward(static_cast<std::uint32_t>(220 + 400 * hot->pressure));
            m_jobs.push_back(job);
            continue;
        }
        if (m_random() % 100 < deliverShare) {
            job.good = static_cast<Good>(m_random() % LegalGoodCount);
            if (offerer && offerer->pressure >= 0.3f && m_random() % 100 < 60) job.good = sane(offerer->worst, job.good);
            if (m_random() % 100 < 30) {
                // Get X of Y: the goods can be bought elsewhere or looted from convoys.
                job.kind = JobKind::Collect;
                job.amount = 6 + m_random() % 7;
                job.destination = node;
                job.reward = scaleReward(job.amount * goodInfo(job.good).basePrice * 2 + 120);
                if (offerer) job.reward = static_cast<std::uint32_t>(job.reward * (1.0f + 1.5f * offerer->pressure));
            } else {
                job.kind = JobKind::Deliver;
                job.amount = 3 + m_random() % 5;
                job.destination = traders[m_random() % traders.size()];
                // Relief: goods for a strained base pay up to 2.5x.
                const auto* target = m_world.node(job.destination);
                if (strained && m_random() % 100 < 50) {
                    job.destination = strained;
                    target = hot;
                }
                if (target && target->pressure >= 0.3f && m_random() % 100 < 70) job.good = sane(target->worst, job.good);
                job.reward = scaleReward(job.amount * goodInfo(job.good).basePrice * 2 + 80);
                if (target) job.reward = static_cast<std::uint32_t>(job.reward * (1.0f + 1.5f * target->pressure));
            }
        } else if (criminal(issuer)) {
            // Outlaws want convoys of the lawful factions robbed.
            std::vector<FactionId> victims;
            for (const auto major : majorFactions())
                if (!criminal(major)) victims.push_back(major);
            job.kind = JobKind::Raid;
            job.faction = victims[m_random() % victims.size()];
            job.amount = 2 + m_random() % 2;
            job.reward = scaleReward(job.amount * 220 + 120);
        } else {
            // The issuer wants its enemies hunted; anybody may want criminals gone.
            std::vector<FactionId> enemies;
            for (const auto major : majorFactions())
                if (major != majorFaction(issuer) && hostileValue(factionRelation(issuer, major))) enemies.push_back(major);
            if (enemies.empty()) enemies = {faction::Outlaws};
            job.faction = enemies[m_random() % enemies.size()];
            if (criminal(job.faction)) {
                job.kind = JobKind::SearchDestroy;
                job.amount = 1 + m_random() % 2;
                job.reward = scaleReward(job.amount * 300 + 150);
            } else {
                job.kind = JobKind::Bounty;
                job.amount = 2 + m_random() % 3;
                job.reward = scaleReward(job.amount * 150 + 100);
            }
        }
        m_jobs.push_back(job);
    }
}

void ConquestSession::deliverJobs() {
    for (auto it = m_jobs.begin(); it != m_jobs.end();) {
        // The convoy sails on without a player who is docked; the job is over.
        if (it->accepted && it->kind == JobKind::Escort && !m_world.escort(m_player)) {
            const auto origin = it->offeredAt;
            it = m_jobs.erase(it);
            refillOffers(origin);
            continue;
        }
        auto& held = m_cargo[static_cast<std::size_t>(it->good)];
        const bool haul = it->kind == JobKind::Deliver || it->kind == JobKind::Collect;
        if (!it->accepted || !haul || it->destination != m_dock || held < it->amount) {
            ++it;
            continue;
        }
        held -= it->amount;
        m_credits += it->reward;
        m_world.adjustStanding(m_player, it->issuer, 4.0f);
        m_message = std::string(it->kind == JobKind::Collect ? "COLLECTION" : "DELIVERY") + " COMPLETE: +" + std::to_string(it->reward) + " CREDITS";
        const auto origin = it->offeredAt;
        it = m_jobs.erase(it);
        refillOffers(origin);
    }
}

void ConquestSession::zoomView(float factor) { setZoom(m_zoomTarget * factor); }

void ConquestSession::setZoom(float zoom) { m_zoomTarget = std::clamp(zoom, MinZoom, MaxZoom); }

void ConquestSession::panView(glm::vec2 delta) {
    m_pan = glm::clamp(m_pan + delta, glm::vec2(-1.5f), glm::vec2(1.5f));
}

void ConquestSession::resetView() {
    m_viewReady = true;
    m_pan = glm::vec2(0);
    m_viewZoom = m_zoomTarget = StartZoom;
    m_detailed = true;
    const auto fleet = playerFleet();
    m_viewCenter = fleet ? m_world.fleet(*fleet)->position : glm::vec2(0);
}

bool ConquestSession::nodeShown(const Node& node) const {
    const auto* parent = m_world.node(node.orbit.parent);
    return m_detailed || !parent || parent->kind != NodeKind::Planet;
}

float ConquestSession::sightRange(const Fleet& fleet) {
    return SightBase + SightPerRating * std::sqrt(fleetRating(fleet.ships));
}

float ConquestSession::revealOf(float distance, float range) {
    return std::clamp((1.0f - distance / range) / (1.0f - RevealFull), 0.0f, 1.0f);
}

float ConquestSession::fleetReveal(FleetId id) const {
    const auto own = playerFleet();
    const auto* fleet = m_world.fleet(id);
    if (!fleet) return 0.0f;
    if (!own || id == *own || id == m_contact) return 1.0f;
    for (const auto& combat : m_world.pendingCombats())
        if (combat.first == id || combat.second == id) return 1.0f;
    for (const auto& engagement : m_world.engagements())
        for (const auto& side : engagement.sides)
            for (const auto& member : side)
                if (member.fleet == id) return 1.0f;
    return revealOf(glm::length(fleet->position - m_world.fleet(*own)->position), sightRange(*fleet));
}

bool ConquestSession::fleetKnown(FleetId id) const {
    const auto own = playerFleet();
    const auto* fleet = m_world.fleet(id);
    if (!fleet || !own || id == *own || id == m_contact) return fleet != nullptr;
    for (const auto& combat : m_world.pendingCombats())
        if (combat.first == id || combat.second == id) return true;
    for (const auto& engagement : m_world.engagements())
        for (const auto& side : engagement.sides)
            for (const auto& member : side)
                if (member.fleet == id) return true;
    return glm::length(fleet->position - m_world.fleet(*own)->position) <= sightRange(*fleet) * KnownAt;
}

// Zoomed out the camera rests on the sun; zoomed in it follows the player's fleet.
void ConquestSession::updateView(float deltaSeconds) {
    const float k = std::min(1.0f, deltaSeconds * 4.0f);
    m_viewZoom *= std::pow(m_zoomTarget / m_viewZoom, k);
    if (!m_detailed && m_viewZoom > StationZoom + ZoomHysteresis) m_detailed = true;
    if (m_detailed && m_viewZoom < StationZoom - ZoomHysteresis) m_detailed = false;
    const auto fleet = playerFleet();
    const glm::vec2 ours = fleet ? m_world.fleet(*fleet)->position + m_pan : glm::vec2(0);
    const float follow = std::clamp((m_viewZoom - MinZoom) / (StationZoom - MinZoom), 0.0f, 1.0f);
    m_viewCenter = glm::mix(m_viewCenter, glm::mix(glm::vec2(0), ours, follow), k);
}

void ConquestSession::update(float deltaSeconds) {
    updateView(deltaSeconds);
    if (m_notice.remaining > 0) m_notice.remaining = std::max(0.0f, m_notice.remaining - deltaSeconds);
    if (m_mode != Mode::Map) return;
    if (m_send) {
        m_world.extrapolate(deltaSeconds);
        return;
    }
    advance(tickWorld(deltaSeconds));
}

std::vector<Event> ConquestSession::tickWorld(float deltaSeconds) {
    m_world.tick(std::min(deltaSeconds, MaxStepSeconds));
    return m_world.takeEvents();
}

const PendingCombat* ConquestSession::ownCombat() const {
    const auto fleet = playerFleet();
    if (!fleet) return nullptr;
    for (const auto& combat : m_world.pendingCombats())
        if (combat.first == *fleet || combat.second == *fleet) return &combat;
    return nullptr;
}

void ConquestSession::notify(std::string text, std::uint8_t kind) {
    m_notice = {std::move(text), kind, 6.0f};
}

const EscortMission* ConquestSession::escortMission() const {
    if (m_escortView) return &*m_escortView;
    return m_world.escort(m_player);
}

void ConquestSession::reinforce(unsigned hostiles) {
    if (!m_briefing) return;
    m_briefing->hostiles += hostiles;
    m_briefing->enemyStrength += hostiles;
}

bool ConquestSession::escortContact() {
    if (m_send) return send({CommandKind::Escort});
    const auto* mission = m_world.escort(m_player);
    if (m_mode != Mode::Contact || !mission || mission->ward != m_contact || mission->state != EscortState::Waiting) return false;
    if (!m_world.startEscort(m_player)) return fail("MOVE CLOSER TO THE CONVOY");
    m_mode = Mode::Map;
    m_contact = 0;
    return true;
}

// Escort missions end by events of the world, whatever the player is doing at that moment.
void ConquestSession::handleNotices(const std::vector<Event>& events) {
    const auto fleet = playerFleet();
    for (const auto& event : events) {
        if (event.kind < EventKind::EscortStarted || !fleet || event.fleet != *fleet) continue;
        const auto* node = m_world.node(event.node);
        const std::string place = node ? node->name : "THE DESTINATION";
        const auto job = std::find_if(m_jobs.begin(), m_jobs.end(), [&](const Job& candidate) {
            return candidate.accepted && candidate.kind == JobKind::Escort && candidate.destination == event.node;
        });
        if (event.kind == EventKind::EscortStarted) {
            notify("ESCORT STARTED: STAY WITH THE CONVOY TO " + place, 0);
            continue;
        }
        std::uint32_t pay = 0;
        std::string text;
        if (event.kind == EventKind::EscortCompleted) {
            pay = job == m_jobs.end() ? 0u : job->reward;
            m_credits += pay;
            m_world.adjustStanding(m_player, job == m_jobs.end() ? 0 : job->issuer, 3.0f);
            text = "ESCORT COMPLETE: +" + std::to_string(pay) + " CREDITS";
        } else if (event.kind == EventKind::EscortAborted) {
            text = "ESCORT ABORTED: YOU LEFT THE CONVOY. NO PAY.";
        } else {
            text = m_world.fleet(event.other) ? "ESCORT FAILED: YOU DID NOT TAKE THE CONVOY ON IN TIME." : "ESCORT FAILED: THE CONVOY WAS DESTROYED.";
        }
        notify(text, event.kind == EventKind::EscortCompleted ? 1 : 2);
        m_message = text;
        if (job != m_jobs.end()) {
            const auto origin = job->offeredAt;
            m_jobs.erase(job);
            refillOffers(origin);
        }
    }
}

void ConquestSession::advance(const std::vector<Event>& events) {
    if (!m_send) handleNotices(events);
    if (m_mode != Mode::Map || m_send) return;
    for (const auto now = year(); m_lastYear < now;) {
        ++m_lastYear;
        collectIncome();
        chargeYear();
    }
    handleEvents(events);
    const auto fleet = playerFleet();
    if (const auto* combat = ownCombat()) {
        const auto opponent = combat->first == *fleet ? combat->second : combat->first;
        const auto* enemy = m_world.fleet(opponent);
        const auto enemyShips = static_cast<unsigned>(enemy->ships.size());
        m_briefing = CombatBriefing{combat->id, combat->node, m_world.node(combat->node)->name,
            factionName(enemy->faction), enemy->faction, std::min(MaxWave, enemyShips), enemyShips,
            static_cast<unsigned>(fieldedIndices().size()) - 1,
            winChance(battleSide(fieldedShips(), fleetOf(fieldedShips())), battleSide(enemy->ships))};
        m_mode = Mode::Briefing;
    }
}

void ConquestSession::handleEvents(const std::vector<Event>& events) {
    const auto fleet = playerFleet();
    for (const auto& event : events) {
        if (event.kind == EventKind::Contact && fleet && event.fleet == *fleet && m_mode == Mode::Map &&
            !ownCombat()) {
            m_mode = Mode::Contact;
            m_contact = event.other;
            m_message = "YOU REACHED THE FLEET.";
        } else if (event.kind == EventKind::Discovered) {
            m_message = "SECRET BASE DISCOVERED: " + m_world.node(event.node)->name;
            ++m_layoutRevision;
        } else if (event.kind == EventKind::Arrived && fleet && event.fleet == *fleet) {
            if (canDock()) dock();
            else if (const auto* node = m_world.node(event.node); node && node->trades && m_world.hostileToPlayer(m_player, node->owner))
                m_message = std::string("DOCKING REFUSED AT ") + node->name + ": " + factionName(node->owner) + " IS HOSTILE TO YOU";
        }
    }
}

void ConquestSession::beginCombat() {
    // On a replica the server starts the fight and reports it through the next state.
    if (m_send) {
        send({CommandKind::BeginCombat});
        return;
    }
    if (m_mode == Mode::Briefing) m_mode = Mode::Combat;
}

std::vector<OwnedShip> ConquestSession::hostileWave() const {
    std::vector<OwnedShip> wave;
    const auto player = playerFleet();
    const auto* found = ownCombat();
    if (!player || !found) return wave;
    const auto& combat = *found;
    const auto* enemy = m_world.fleet(combat.first == *player ? combat.second : combat.first);
    for (std::size_t i = 0; enemy && i < enemy->ships.size() && i < MaxWave; ++i)
    {
        wave.push_back(newShip(enemy->ships[i].hull, enemy->ships[i].loadout));
        wave.back().condition = enemy->ships[i].health;
        armEnemy(wave.back());
    }
    return wave;
}

void ConquestSession::debugEndCombat(bool victory) {
    if (m_send) {
        send({CommandKind::DebugEndCombat, victory ? 1 : 0});
        return;
    }
    if (m_debugCommands && m_mode == Mode::Combat) m_forcedResult = victory;
}

void ConquestSession::setOptions(bool invulnerable, bool unlimitedFunds) {
    const std::int32_t flags = (invulnerable ? 1 : 0) | (unlimitedFunds ? 2 : 0);
    if (m_send) {
        if (m_sentOptions != flags && send({CommandKind::Options, flags})) m_sentOptions = flags;
        return;
    }
    m_invulnerable = invulnerable;
    m_unlimitedFunds = unlimitedFunds;
}

void ConquestSession::debugGrant(std::uint32_t credits) {
    if (m_send) {
        send({CommandKind::DebugGrant, static_cast<std::int32_t>(credits)});
        return;
    }
    if (m_debugCommands) m_credits += credits;
}

void ConquestSession::retreat() {
    if (m_send) {
        send({CommandKind::Retreat});
        if (m_mode == Mode::Briefing) m_mode = Mode::Map;
        return;
    }
    if (m_mode != Mode::Briefing || !m_briefing || !m_world.retreat(m_briefing->combatId)) return;
    m_mode = Mode::Map;
    m_message = "YOUR FLEET FELL BACK FROM " + m_briefing->place;
    m_briefing.reset();
}

void ConquestSession::endCombat(bool flagshipAlive, unsigned alliesLeft, unsigned hostilesLeft) {
    // Only the server that ran the fight reports its outcome.
    if (m_send) return;
    if (m_mode != Mode::Combat || !m_briefing) return;
    const auto player = *playerFleet();
    const auto& combat = *ownCombat();
    const auto opponent = combat.first == player ? combat.second : combat.first;
    const auto brief = *m_briefing;

    const unsigned destroyed = brief.hostiles - std::min(hostilesLeft, brief.hostiles);
    // The wave is the strongest ships of the fleet; the destroyed ones leave it, the rest fight on.
    auto enemyShips = m_world.fleet(opponent)->ships;
    const auto cut = enemyShips.begin() + std::min<std::size_t>(destroyed, enemyShips.size());
    const FleetShips destroyedShips(enemyShips.begin(), cut);
    enemyShips.erase(enemyShips.begin(), cut);

    // Lost allies are taken from the end of the fielded fleet; a lost flagship is the first ship.
    m_beforeCombat = {m_ships, m_reserve};
    const unsigned alliesLost = brief.allies - std::min(alliesLeft, brief.allies);
    auto fielded = fieldedIndices();
    std::vector<std::size_t> lost;
    for (unsigned i = 0; i < alliesLost && fielded.size() > 1; ++i) {
        lost.push_back(fielded.back());
        fielded.pop_back();
    }
    if (!flagshipAlive) lost.push_back(0);
    const unsigned dead = loseShips(lost);
    concludeCombat(brief, destroyedShips, enemyShips);
    if (dead && m_mode == Mode::Report) m_message += " " + std::to_string(dead) + " CREW LOST.";
}

bool ConquestSession::closeToFight(const ConquestSession& other) const {
    const auto own = playerFleet(), theirs = other.playerFleet();
    if (!own || !theirs) return false;
    const auto* mine = m_world.fleet(*own);
    const auto* fleet = m_world.fleet(*theirs);
    return mine && fleet && glm::length(mine->position - fleet->position) <= sightRange(*fleet) * 0.5f;
}

void ConquestSession::beginAssist(Assist kind) {
    if (m_send || m_mode != Mode::Map || kind == Assist::None) return;
    m_assist = kind;
    m_mode = Mode::Combat;
    m_message = kind == Assist::Fleet ? "YOU JOIN THE FIGHT WITH YOUR FLEET."
        : kind == Assist::Wingman ? "YOU TAKE OVER A WINGMAN." : "YOU WATCH THE FIGHT.";
}

void ConquestSession::endAssist(const std::vector<bool>& alive, const std::vector<std::vector<rockets::Stack>>& rockets) {
    if (m_send || m_assist == Assist::None) return;
    const auto kind = m_assist;
    m_assist = Assist::None;
    m_mode = Mode::Map;
    if (kind != Assist::Fleet) {
        m_message = "THE FIGHT IS OVER.";
        return;
    }
    m_beforeCombat = {m_ships, m_reserve};
    applyRocketsLeft(rockets);
    const auto fielded = fieldedIndices();
    std::vector<std::size_t> lost;
    for (std::size_t i = 0; i < fielded.size() && i < alive.size(); ++i)
        if (!alive[i]) lost.push_back(fielded[i]);
    const unsigned dead = loseShips(lost);
    syncStrength();
    if (m_ships.empty() && m_shared) {
        recoverFleet();
        m_message = "YOUR FLEET WAS ROUTED. THE SURVIVORS LIMPED HOME WITH BADLY DAMAGED SHIPS; CARGO AND CAPTIVES ARE LOST.";
        return;
    }
    if (m_ships.empty()) {
        m_mode = Mode::Ended;
        m_message = "YOUR FLEET WAS DESTROYED.";
        return;
    }
    m_message = "THE FIGHT IS OVER. " + std::to_string(m_ships.size()) + " SHIP(S) LEFT." +
        (dead ? " " + std::to_string(dead) + " CREW LOST." : std::string());
}

void ConquestSession::autoResolve() {
    if (m_send) {
        send({CommandKind::AutoResolve});
        return;
    }
    if (m_mode != Mode::Briefing || !m_briefing) return;
    const auto player = *playerFleet();
    const auto& combat = *ownCombat();
    const auto opponent = combat.first == player ? combat.second : combat.first;
    const auto brief = *m_briefing;
    const auto enemyBefore = m_world.fleet(opponent)->ships;
    m_beforeCombat = {m_ships, m_reserve};
    const auto fielded = fieldedIndices();
    const auto report = resolveBattle(battleSide(fieldedShips(), fleetOf(fieldedShips())), battleSide(enemyBefore), m_random);
    std::vector<std::size_t> lost;
    for (std::size_t i = 0; i < fielded.size(); ++i)
        if (report.first[i] <= 0) lost.push_back(fielded[i]);
    const unsigned dead = loseShips(lost);
    FleetShips destroyedShips;
    for (std::size_t i = 0; i < enemyBefore.size() && i < report.second.size(); ++i)
        if (report.second[i] <= 0) destroyedShips.push_back(enemyBefore[i]);
    // The wave size is only a combat concept; here the whole fleet fought.
    concludeCombat(brief, destroyedShips, survivors(enemyBefore, report.second));
    if (dead && m_mode == Mode::Report) m_message += " " + std::to_string(dead) + " CREW LOST.";
}

void ConquestSession::concludeCombat(const CombatBriefing& brief, const FleetShips& destroyedShips, const FleetShips& enemyShips) {
    const unsigned destroyed = static_cast<unsigned>(destroyedShips.size());
    const auto player = *playerFleet();
    const auto& combat = *ownCombat();
    const auto opponent = combat.first == player ? combat.second : combat.first;
    const unsigned enemyLeft = static_cast<unsigned>(enemyShips.size());
    // Salvage is a quarter of what the destroyed ships were worth.
    std::uint32_t before = 0, after = 0;
    for (const auto& ship : m_world.fleet(opponent)->ships) before += shipValue(newShip(ship.hull, ship.loadout));
    for (const auto& ship : enemyShips) after += shipValue(newShip(ship.hull, ship.loadout));
    const std::uint32_t salvage = before > after ? (before - after) / 4 : 0u;
    m_credits += salvage;
    // Shooting down a faction's ships costs its goodwill (police take it hardest) and pleases its enemies.
    if (destroyed) {
        const float perShip = factionRole(brief.faction) == Role::Police ? 6.0f : 4.0f;
        m_world.adjustStanding(m_player, brief.faction, -std::min(20.0f, perShip * destroyed));
    }

    rollLoot(destroyedShips, brief.faction);
    const float notoriety = m_world.fleet(opponent)->notoriety;
    const unsigned convoyLoad = m_world.fleet(opponent)->cargo;
    const Good convoyGood = m_world.fleet(opponent)->cargoGood;
    std::vector<FleetOutcome> outcomes{{player, fleetOf(fieldedShips())}, {opponent, enemyShips}};
    outcomes.insert(outcomes.end(), m_allyOutcomes.begin(), m_allyOutcomes.end());
    m_allyOutcomes.clear();
    m_world.completeCombat(brief.combatId, outcomes);
    handleNotices(m_world.takeEvents());
    syncStrength();

    std::string bounty = advanceJobs(JobKind::Bounty, majorFaction(brief.faction), destroyed);
    if (destroyed) bounty += advanceJobs(JobKind::Blockade, majorFaction(brief.faction), destroyed);
    if (destroyed && enemyLeft == 0 && convoyLoad) {
        const unsigned room = cargoCapacity() > cargoUsed() ? cargoCapacity() - cargoUsed() : 0;
        const unsigned taken = std::min(room, convoyLoad);
        if (taken) {
            m_cargo[static_cast<std::size_t>(convoyGood)] += taken;
            bounty += " LOOTED " + std::to_string(taken) + " " + goodInfo(convoyGood).name + ".";
        }
    }
    // A fleet that blockaded and robbed has a price on its head.
    if (destroyed && enemyLeft == 0 && notoriety >= 3.0f) {
        const auto reward = scaleReward(static_cast<std::uint32_t>(notoriety * 60.0f));
        m_credits += reward;
        bounty += " WANTED FLEET DESTROYED: +" + std::to_string(reward) + ".";
    }
    if (destroyed && enemyLeft == 0 && criminal(brief.faction)) bounty += advanceJobs(JobKind::SearchDestroy, majorFaction(brief.faction), 1);
    if (destroyed && convoyRole(brief.faction)) bounty += advanceJobs(JobKind::Raid, majorFaction(brief.faction), 1);

    // The cargo hold shrinks with the fleet; what no longer fits is lost.
    for (auto good = static_cast<std::size_t>(GoodCount); cargoUsed() > cargoCapacity() && good-- > 0;)
        m_cargo[good] -= std::min(m_cargo[good], cargoUsed() - cargoCapacity());
    // Captives are the first to be lost when the fleet cannot hold them.
    while (cargoUsed() > cargoCapacity() && !m_captives.empty()) {
        if (!--m_captives.begin()->second) m_captives.erase(m_captives.begin());
    }

    if (m_ships.empty() && m_shared) {
        recoverFleet();
        m_mode = Mode::Report;
        m_message = "YOUR FLEET WAS ROUTED AT " + brief.place + ". THE SURVIVORS LIMPED HOME WITH BADLY DAMAGED SHIPS; CARGO AND CAPTIVES ARE LOST.";
    } else if (m_ships.empty()) {
        m_mode = Mode::Ended;
        m_message = "YOUR FLEET WAS DESTROYED AT " + brief.place + ".";
    } else {
        m_mode = Mode::Report;
        m_message = std::string(enemyLeft ? "SURVIVED " : "VICTORY AT ") + brief.place + ". " +
            std::to_string(destroyed) + " DESTROYED (+" + std::to_string(salvage) + " SALVAGE)." +
            (enemyLeft ? " " + std::to_string(enemyLeft) + " HOSTILE(S) REMAIN." : std::string()) +
            " " + std::to_string(m_ships.size()) + " SHIP(S) LEFT." + bounty + m_loot;
    }
}

void ConquestSession::acknowledge() {
    if (m_send) {
        send({CommandKind::Acknowledge});
        if (m_mode == Mode::Report) m_mode = Mode::Map;
        return;
    }
    if (m_mode == Mode::Report) {
        m_mode = Mode::Map;
        m_briefing.reset();
    } else if (m_mode == Mode::Ended) {
        if (m_shared) {
            respawn();
        } else {
            ++m_generation;
            build();
        }
    }
}

namespace {
    // Who is looking for work at a bar depends on whose station it is: weights for captain, gunner,
    // engineer, navigator and tactician.
    std::array<unsigned, CrewRoleCount> barWeights(Role role) {
        switch (role) {
        case Role::Police: case Role::Military: return {1, 4, 1, 1, 2};
        case Role::Trader: return {2, 1, 1, 4, 1};
        case Role::Miner: return {1, 1, 4, 2, 1};
        case Role::Raider: case Role::Smuggler: case Role::Enforcer: return {3, 3, 1, 1, 1};
        default: return {2, 2, 2, 2, 1};
        }
    }

    constexpr unsigned BarSlots = 6, BarRotationYears = 2, MaxRescued = 8;
    constexpr unsigned CrewSurvivalPercent = 60;

    // The Mk of the gear a ship of this hull drops; the military carries better gear than raiders.
    unsigned lootTier(std::uint8_t hull, FactionId faction) {
        const std::string archetype = hullInfo(hull).archetype;
        unsigned tier = archetype == "Cruiser" ? 4 : archetype == "Frigate" ? 3 :
            archetype == "Gunship" || archetype == "Corvette" || archetype == "Freighter" ? 2 : 1;
        switch (factionRole(faction)) {
        case Role::Military: case Role::Police: return std::min(tier + 1, 4u);
        case Role::Trader: case Role::Miner: case Role::None: return std::max(tier - 1, 1u);
        default: return tier;
        }
    }

    std::string itemLabel(std::uint8_t kind, std::uint8_t id, unsigned mk) {
        static const char* numerals[]{"I", "II", "III", "IV", "V"};
        const std::string grade = std::string(" MK ") + numerals[gear::clampMk(mk) - 1];
        switch (kind) {
        case 0: return std::string(catalogWeapon(id).name) + grade;
        case 1: return std::string(catalogShield(id).name) + grade;
        case 2: return std::string(energyTier(id).name) + " REACTOR" + grade;
        case 4: return "ROCKET LAUNCHER" + grade;
        default: return std::string("MOD ") + gear::modInfo(static_cast<gear::Mod>(id)).name;
        }
    }
}

std::uint32_t ConquestSession::wageBillPerYear() const {
    std::uint32_t total = 0;
    for (const auto& ship : m_ships) total += wageBill(ship);
    for (const auto& member : m_reserve) total += yearlyWage(member, "");
    return total;
}

void ConquestSession::autoCrew() {
    if (m_ships.empty()) return;
    // The player flies the flagship; a captain on it is free to take another ship.
    auto& flagship = m_ships.front().crew;
    for (auto it = flagship.begin(); it != flagship.end();) {
        if (it->role == static_cast<std::uint8_t>(CrewRole::Captain)) {
            m_reserve.push_back(*it);
            it = flagship.erase(it);
        } else ++it;
    }
    // Captains first, so every ship can leave the hangar before anybody else is placed.
    for (std::size_t role = 0; role < CrewRoleCount; ++role) {
        for (std::size_t i = role == 0 ? 1 : 0; i < m_ships.size(); ++i) {
            auto& ship = m_ships[i];
            if (role != 0 && i > 0 && !hasCaptain(ship)) continue;
            const auto need = crewRequired(hullInfo(ship.hull).archetype)[role];
            auto have = crewCount(ship)[role];
            while (have < need) {
                const auto found = std::find_if(m_reserve.begin(), m_reserve.end(),
                    [role](const CrewMember& member) { return member.role == role; });
                if (found == m_reserve.end()) break;
                ship.crew.push_back(*found);
                m_reserve.erase(found);
                ++have;
            }
        }
    }
}

unsigned ConquestSession::loseShips(std::vector<std::size_t> lost) {
    std::sort(lost.begin(), lost.end(), std::greater<std::size_t>());
    lost.erase(std::unique(lost.begin(), lost.end()), lost.end());
    unsigned dead = 0;
    for (const auto index : lost) {
        if (index >= m_ships.size()) continue;
        for (const auto& member : m_ships[index].crew) {
            if (m_random() % 100 < CrewSurvivalPercent) m_reserve.push_back(member);
            else ++dead;
        }
        m_ships.erase(m_ships.begin() + static_cast<std::ptrdiff_t>(index));
    }
    autoCrew();
    return dead;
}

void ConquestSession::refreshOffers() {
    m_offers.clear();
    const auto* node = m_mode == Mode::Docked ? m_world.node(m_dock) : nullptr;
    if (!node) return;
    const auto epoch = year() / BarRotationYears;
    if (epoch != m_hiredEpoch) {
        m_hired.clear();
        m_hiredEpoch = epoch;
    }
    const auto weights = barWeights(factionRole(ruler(*node)));
    const unsigned total = weights[0] + weights[1] + weights[2] + weights[3] + weights[4];
    std::mt19937 random(m_seed * 2654435761u + m_generation * 97u + m_dock * 40503u + epoch * 1299709u);
    for (unsigned slot = 0; slot < BarSlots; ++slot) {
        CrewMember member;
        member.seed = (random() & 0x7fffffffu) | 1u;
        // The first place is always a captain, so a new ship can always be crewed.
        std::size_t role = 0;
        if (slot > 0) {
            unsigned roll = random() % total;
            while (roll >= weights[role]) roll -= weights[role++];
        }
        member.role = static_cast<std::uint8_t>(role);
        if (std::find(m_hired.begin(), m_hired.end(), member.seed) == m_hired.end()) m_offers.push_back({member, false});
    }
    for (const auto& member : m_rescued) m_offers.push_back({member, true});
}

std::uint32_t ConquestSession::hireFee(const Offer& offer) const {
    if (offer.rescued) return 0;
    return static_cast<std::uint32_t>(std::lround(signingFee(offer.member) * priceFactor(true)));
}

bool ConquestSession::hire(std::size_t offerIndex) {
    if (m_send) return send({CommandKind::Hire, static_cast<std::int32_t>(offerIndex)});
    if (m_mode != Mode::Docked || offerIndex >= m_offers.size()) return false;
    const auto offer = m_offers[offerIndex];
    if (!pay(hireFee(offer))) return false;
    m_reserve.push_back(offer.member);
    if (offer.rescued) m_rescued.erase(std::find(m_rescued.begin(), m_rescued.end(), offer.member));
    else m_hired.push_back(offer.member.seed);
    autoCrew();
    syncStrength();
    refreshOffers();
    m_message = "HIRED " + crewName(offer.member.seed) + " AS " + roleName(static_cast<CrewRole>(offer.member.role));
    return true;
}

bool ConquestSession::dismiss(std::size_t ship, std::size_t crewIndex) {
    if (m_send) return send({CommandKind::Dismiss, static_cast<std::int32_t>(ship), static_cast<std::int32_t>(crewIndex)});
    if (m_mode != Mode::Docked || ship > m_ships.size()) return false;
    auto& crew = ship == m_ships.size() ? m_reserve : m_ships[ship].crew;
    if (crewIndex >= crew.size()) return false;
    const auto name = crewName(crew[crewIndex].seed);
    crew.erase(crew.begin() + static_cast<std::ptrdiff_t>(crewIndex));
    // A place that opens up is taken by somebody waiting in the reserve.
    autoCrew();
    syncStrength();
    m_message = name + " LEFT YOUR SERVICE";
    return true;
}

void ConquestSession::payWages() {
    if (!m_debt) return;
    const auto paid = std::min(m_credits, m_debt);
    m_credits -= paid;
    m_debt -= paid;
    m_message += m_debt ? ". WAGES PAID " + std::to_string(paid) + " CR, STILL OWED " + std::to_string(m_debt) + " CR"
                        : ". WAGES PAID: " + std::to_string(paid) + " CR";
}

void ConquestSession::collectIncome() {
    const auto income = m_world.incomeOf(m_player);
    if (!income) return;
    m_credits += income;
    m_message = "YEAR " + std::to_string(m_lastYear) + ": YOUR BASES PAID " + std::to_string(income) + " CR.";
}

void ConquestSession::chargeYear() {
    const auto bill = wageBillPerYear();
    if (!bill) return;
    m_debt += bill;
    m_message = "YEAR " + std::to_string(m_lastYear) + " BEGINS. WAGES DUE: " + std::to_string(m_debt) + " CR, PAID AT THE NEXT DOCK.";
    if (m_debt <= bill * DebtYears) return;
    // Crew that has not been paid for years leave, the best paid first.
    CrewMember* best = nullptr;
    std::uint32_t bestWage = 0;
    std::vector<CrewMember>* from = nullptr;
    const auto consider = [&](std::vector<CrewMember>& crew, const char* archetype) {
        for (auto& member : crew) {
            const auto wage = yearlyWage(member, archetype);
            if (wage >= bestWage) { best = &member; bestWage = wage; from = &crew; }
        }
    };
    for (auto& ship : m_ships) consider(ship.crew, hullInfo(ship.hull).archetype);
    consider(m_reserve, "");
    if (!best) return;
    const auto name = crewName(best->seed);
    from->erase(from->begin() + (best - from->data()));
    autoCrew();
    syncStrength();
    m_message = name + " QUIT: " + std::to_string(m_debt) + " CR OF WAGES ARE OWED.";
}

const Node* ConquestSession::fleetNode() const {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return nullptr;
    const auto* ours = m_world.fleet(*fleet);
    return ours->state == FleetState::Idle && !ours->moving ? m_world.node(ours->at) : nullptr;
}

bool ConquestSession::canSalvage() const {
    const auto* node = fleetNode();
    return node && node->kind == NodeKind::Wreck && !node->looted && (!node->hidden || node->revealed);
}

bool ConquestSession::salvage() {
    if (m_send) return send({CommandKind::Salvage});
    if (!canSalvage()) return false;
    const auto* node = fleetNode();
    const auto id = node->id;
    const auto found = m_wrecks.find(id);
    if (found == m_wrecks.end()) return false;
    const auto fit = newShip(found->second, 0);
    std::vector<std::string> names;
    const auto give = [&](Item item) {
        m_items.push_back(item);
        names.push_back(itemLabel(item.kind, item.id, item.mk));
    };
    // What the hulk carried and the voxels around it never lost: its best gun and shield, and a mod.
    if (!fit.weapons.empty() && fit.weapons.front()) give({Item::Weapon, fit.weapons.front(), gear::MaxMk});
    give({Item::Shield, fit.shield, gear::MaxMk});
    give({Item::Mod, static_cast<std::uint8_t>(1 + m_random() % (gear::ModCount - 1)), 1});
    const auto scrap = shipValue(fit) / 4;
    m_credits += scrap;
    m_world.setLooted(id);
    m_message = "SALVAGED " + node->name + ": +" + std::to_string(scrap) + " CR";
    for (std::size_t i = 0; i < names.size(); ++i) m_message += (i ? ", " : ", ") + names[i];
    m_message += ".";
    return true;
}

bool ConquestSession::canClaim() const {
    const auto* node = fleetNode();
    return node && m_world.canClaim(m_player, node->id);
}

bool ConquestSession::claim() {
    if (m_send) return send({CommandKind::Claim});
    if (!canClaim()) return false;
    const auto* node = fleetNode();
    const auto id = node->id;
    const auto name = node->name;
    const auto owner = node->owner;
    m_beforeCombat = {m_ships, m_reserve};
    const auto fielded = fieldedIndices();
    const auto result = m_world.claimBase(m_player, id, battleSide(fieldedShips(), fleetOf(fieldedShips())));
    std::vector<std::size_t> lost;
    for (std::size_t i = 0; i < fielded.size() && i < result.health.size(); ++i)
        if (result.health[i] <= 0) lost.push_back(fielded[i]);
    const unsigned dead = loseShips(lost);
    // Storming a base that did not wage war on you costs the owner's goodwill.
    m_world.adjustStanding(m_player, owner, result.won ? -25.0f : -10.0f);
    if (m_ships.empty() && m_shared) {
        recoverFleet();
        m_mode = Mode::Report;
        m_message = "YOUR FLEET WAS ROUTED STORMING " + name + ". THE SURVIVORS LIMPED HOME WITH BADLY DAMAGED SHIPS; CARGO AND CAPTIVES ARE LOST.";
        return true;
    }
    if (m_ships.empty()) {
        m_mode = Mode::Ended;
        m_message = "YOUR FLEET WAS DESTROYED STORMING " + name + ".";
        return true;
    }
    rollLoot(result.destroyed, owner);
    syncStrength();
    m_message = std::string(result.won ? "YOU TOOK " : "THE ASSAULT ON ") + name + (result.won ? ". IT PAYS YOU EVERY YEAR." : " WAS REPELLED.") +
        " " + std::to_string(lost.size()) + " SHIP(S) LOST" + (dead ? ", " + std::to_string(dead) + " CREW." : ".") + m_loot;
    return true;
}

std::string ConquestSession::advanceJobs(JobKind kind, FactionId faction, unsigned count) {
    std::string paid;
    for (auto it = m_jobs.begin(); it != m_jobs.end();) {
        if (it->accepted && it->kind == kind && it->faction == faction) {
            it->progress += count;
            if (it->progress >= it->amount) {
                m_credits += it->reward;
                m_world.adjustStanding(m_player, it->issuer, 6.0f);
                paid += std::string(kind == JobKind::Raid ? " RAID PAID: +" : " BOUNTY PAID: +") + std::to_string(it->reward) + ".";
                const auto origin = it->offeredAt;
                it = m_jobs.erase(it);
                refillOffers(origin);
                continue;
            }
        }
        ++it;
    }
    return paid;
}

void ConquestSession::rollLoot(const FleetShips& destroyed, FactionId faction) {
    m_loot.clear();
    std::vector<std::string> found;
    unsigned rescued = 0;
    for (const auto& ship : destroyed) {
        const auto tier = lootTier(ship.hull, faction);
        const auto fit = newShip(ship.hull, ship.loadout);
        // Only what the ship carried can drop, and only if its parts survived the fight.
        const unsigned loss = 50 + m_random() % 51;
        const auto survives = [&] { return m_random() % 100 >= loss * 80 / 100; };
        const bool cruiser = hullInfo(ship.hull).archetype == std::string("Cruiser") && factionRole(faction) == Role::Military;
        const auto drop = [&](Item item, unsigned chance) {
            if (m_random() % 100 >= chance || !survives()) return;
            item.mk = static_cast<std::uint8_t>(std::max(1u, tier - m_random() % 2));
            if (cruiser && m_random() % 100 < 15) item.mk = gear::MaxMk;
            m_items.push_back(item);
            found.push_back(itemLabel(item.kind, item.id, item.mk));
        };
        for (const auto weapon : fit.weapons) if (weapon) drop({Item::Weapon, weapon, 1}, 20);
        if (fit.shield) drop({Item::Shield, fit.shield, 1}, 12);
        drop({Item::Reactor, fit.energy, 1}, 8);
        // Mods drop only from items that carried one.
        auto carried = [&](const Gear& g) {
            if (!g.mod || m_random() % 100 >= 25 || !survives()) return;
            m_items.push_back({Item::Mod, g.mod, 1});
            found.push_back(itemLabel(Item::Mod, g.mod, 1));
        };
        for (std::size_t i = 0; i < fit.weapons.size(); ++i) if (fit.weapons[i]) carried(fit.weaponGear[i]);
        carried(fit.shieldGear);
        carried(fit.energyGear);
        // A survivor of a wrecked ship asks to be taken on, without a fee.
        if (m_random() % 100 < 10 && m_rescued.size() < MaxRescued) {
            const auto need = crewRequired(hullInfo(ship.hull).archetype);
            std::vector<std::uint8_t> roles;
            for (std::size_t role = 0; role < CrewRoleCount; ++role) if (need[role]) roles.push_back(static_cast<std::uint8_t>(role));
            m_rescued.push_back({roles[m_random() % roles.size()], (m_random() & 0x7fffffffu) | 0x80000000u});
            ++rescued;
        }
    }
    // Convoys carry cargo that fits whatever room the hold has left; the hold is shared with the captives below.
    if (convoyRole(faction)) {
        for (const auto& ship : destroyed) {
            if (m_random() % 100 >= 75) continue;
            const auto good = static_cast<Good>(m_random() % LegalGoodCount);
            const unsigned room = cargoCapacity() > cargoUsed() ? cargoCapacity() - cargoUsed() : 0;
            const unsigned units = std::min(room, std::max(1u, hullInfo(ship.hull).cargo * (30 + m_random() % 31) / 100));
            if (!units) continue;
            m_cargo[static_cast<std::size_t>(good)] += units;
            found.push_back(std::to_string(units) + " " + goodInfo(good).name);
        }
    }
    // Survivors of the destroyed crews are taken prisoner, as many as the hold has room for.
    unsigned captured = 0, escaped = 0;
    if (majorFaction(faction) != PlayerFaction) {
        for (const auto& ship : destroyed) {
            if (m_random() % 100 >= 40) continue;
            const unsigned crew = hullInfo(ship.hull).cargo >= 30 ? 2u : 1u;
            for (unsigned i = 0; i < crew; ++i) {
                if (cargoCapacity() < cargoUsed() + CaptiveSpace) { ++escaped; continue; }
                ++m_captives[majorFaction(faction)];
                ++captured;
            }
        }
    }
    if (found.empty() && !rescued && !captured && !escaped) return;
    m_loot = " LOOT:";
    for (std::size_t i = 0; i < found.size(); ++i) m_loot += (i ? ", " : " ") + found[i];
    if (captured || escaped) {
        m_loot += std::string(found.empty() ? " " : ", ") + std::to_string(captured) + " CAPTIVE(S)";
        if (escaped) m_loot += " (" + std::to_string(escaped) + " ESCAPED: NO ROOM)";
    }
    if (rescued && (captured || escaped || !found.empty())) m_loot += ",";
    if (rescued) m_loot += std::string(" ") + std::to_string(rescued) + " SURVIVOR(S) OFFER TO JOIN AT THE BAR";
    m_loot += ".";
}

bool ConquestSession::execute(const Command& command) {
    if (m_send) return false;
    const auto count = [](std::int32_t value) { return static_cast<unsigned>(std::max(0, value)); };
    switch (command.kind) {
    case CommandKind::Travel: return travel(count(command.a));
    case CommandKind::TravelTo: return std::isfinite(command.x) && std::isfinite(command.y) && travelTo({command.x, command.y});
    case CommandKind::Dock: return dock();
    case CommandKind::Undock: undock(); return true;
    case CommandKind::Buy:
        return command.a >= 0 && command.a < static_cast<int>(GoodCount) && buy(static_cast<Good>(command.a), count(command.b));
    case CommandKind::Sell:
        return command.a >= 0 && command.a < static_cast<int>(GoodCount) && sell(static_cast<Good>(command.a), count(command.b));
    case CommandKind::BuyShip: return command.a >= 0 && command.a < static_cast<int>(HullCount) && buyShip(static_cast<std::uint8_t>(command.a));
    case CommandKind::SellShip: return sellShip(count(command.a));
    case CommandKind::BuyGear: return buyGear(count(command.a));
    case CommandKind::SellGear: return sellGear(count(command.a));
    case CommandKind::FitGear: return fitGear(count(command.a), command.b, count(command.c));
    case CommandKind::UnfitGear: return unfitGear(count(command.a), command.b, command.c);
    case CommandKind::Refit: return refit(count(command.a));
    case CommandKind::Hire: return hire(count(command.a));
    case CommandKind::Dismiss: return dismiss(count(command.a), count(command.b));
    case CommandKind::AcceptJob: return acceptJob(count(command.a));
    case CommandKind::BeginCombat: beginCombat(); return true;
    case CommandKind::Retreat: retreat(); return true;
    case CommandKind::AutoResolve: autoResolve(); return true;
    case CommandKind::Intercept: return command.a > 0 && intercept(static_cast<FleetId>(command.a));
    case CommandKind::Attack: return attackContact();
    case CommandKind::Escort: return escortContact();
    case CommandKind::LeaveContact: leaveContact(); return true;
    case CommandKind::Demand: return command.a == 2 ? scanContact() : demandContact(command.a != 0);
    case CommandKind::RansomCaptives: return command.a > 0 && ransomCaptives(static_cast<FactionId>(command.a), count(command.b));
    case CommandKind::Acknowledge: acknowledge(); return true;
    case CommandKind::JoinFight: return false;   // the host decides who may join
    case CommandKind::JoinEngagement:
        return command.a > 0 && (command.b == 0 || command.b == 1) &&
            joinEngagement(static_cast<std::uint32_t>(command.a), command.b == 0);
    case CommandKind::Salvage: return salvage();
    case CommandKind::Claim: return claim();
    case CommandKind::BuyRocket:
        return command.b >= 0 && command.b < rockets::TypeCount && command.c > 0 &&
            buyRocket(count(command.a), static_cast<std::uint8_t>(command.b), static_cast<unsigned>(command.c));
    case CommandKind::SellRocket: return command.c > 0 && sellRocket(count(command.a), count(command.b), static_cast<unsigned>(command.c));
    case CommandKind::MoveRocket: return moveRocket(count(command.a), count(command.b), command.c);
    case CommandKind::Options:
        setOptions((command.a & 1) != 0, (command.a & 2) != 0);
        return true;
    case CommandKind::DebugGrant:
        if (!m_debugCommands) return false;
        debugGrant(count(command.a));
        return true;
    case CommandKind::DebugEndCombat:
        if (!m_debugCommands) return false;
        debugEndCombat(command.a != 0);
        return true;
    }
    return false;
}

void ConquestSession::writeLayout(wire::Writer& out) const {
    out.put(m_layoutRevision);
    out.put(m_generation);
    m_world.writeLayout(out);
}

void ConquestSession::readLayout(wire::Reader& in) {
    m_layoutRevision = in.get<unsigned>();
    m_generation = in.get<unsigned>();
    m_world.readLayout(in);
}

void ConquestSession::writeState(wire::Writer& out) const {
    out.put(static_cast<std::uint8_t>(m_mode));
    out.put(m_contact);
    out.put(m_dock);
    out.put(m_message);
    out.put(m_notice.text);
    out.put(m_notice.kind);
    out.put(m_notice.remaining);
    const auto* mission = m_world.escort(m_player);
    out.put(mission != nullptr);
    if (mission) {
        out.put(mission->ward);
        out.put(static_cast<std::uint8_t>(mission->state));
        out.put(mission->from);
        out.put(mission->to);
        out.put(mission->timer);
        out.put(mission->outside);
    }
    out.put(m_credits);
    out.put(static_cast<std::uint8_t>((m_invulnerable ? 1 : 0) | (m_unlimitedFunds ? 2 : 0)));
    for (const auto amount : m_cargo) out.put(amount);
    putCaptives(out, m_captives);
    putShips(out, m_ships);
    putItems(out, m_items);
    putJobs(out, m_jobs);
    putCrew(out, m_reserve);
    out.put(m_debt);
    out.put(m_loot);
    out.put(static_cast<std::uint8_t>(m_offers.size()));
    for (const auto& offer : m_offers) {
        out.put(offer.member.role);
        out.put(offer.member.seed);
        out.put(offer.rescued);
    }
    out.put(m_briefing.has_value());
    if (m_briefing) {
        out.put(m_briefing->combatId);
        out.put(m_briefing->node);
        out.put(m_briefing->place);
        out.put(m_briefing->enemy);
        out.put(m_briefing->faction);
        out.put(m_briefing->hostiles);
        out.put(m_briefing->enemyStrength);
        out.put(m_briefing->allies);
        out.put(m_briefing->odds);
    }
    m_world.writeState(out, m_player);
    m_world.writeMarket(out, m_mode == Mode::Docked ? m_dock : 0);
}

void ConquestSession::readState(wire::Reader& in) {
    m_mode = static_cast<Mode>(in.get<std::uint8_t>());
    m_contact = in.get<FleetId>();
    m_dock = in.get<NodeId>();
    m_message = in.getString();
    m_notice.text = in.getString();
    m_notice.kind = in.get<std::uint8_t>();
    m_notice.remaining = in.get<float>();
    m_escortView.reset();
    if (in.getBool()) {
        EscortMission mission;
        mission.player = m_player;
        mission.ward = in.get<FleetId>();
        mission.state = static_cast<EscortState>(in.get<std::uint8_t>());
        mission.from = in.get<NodeId>();
        mission.to = in.get<NodeId>();
        mission.timer = in.get<float>();
        mission.outside = in.get<float>();
        m_escortView = mission;
    }
    m_credits = in.get<std::uint32_t>();
    const auto options = in.get<std::uint8_t>();
    m_invulnerable = (options & 1) != 0;
    m_unlimitedFunds = (options & 2) != 0;
    for (auto& amount : m_cargo) amount = in.get<unsigned>();
    getCaptives(in, m_captives);
    getShips(in, m_ships);
    getItems(in, m_items);
    getJobs(in, m_jobs);
    getCrew(in, m_reserve);
    m_debt = in.get<std::uint32_t>();
    m_loot = in.getString();
    m_offers.assign(in.get<std::uint8_t>(), Offer());
    for (auto& offer : m_offers) {
        offer.member.role = in.get<std::uint8_t>();
        offer.member.seed = in.get<std::uint32_t>();
        offer.rescued = in.getBool();
        if (offer.member.role >= CrewRoleCount) throw std::runtime_error("bad offer");
    }
    m_briefing.reset();
    if (in.getBool()) {
        CombatBriefing briefing;
        briefing.combatId = in.get<std::uint32_t>();
        briefing.node = in.get<NodeId>();
        briefing.place = in.getString();
        briefing.enemy = in.getString();
        briefing.faction = in.get<FactionId>();
        briefing.hostiles = in.get<unsigned>();
        briefing.enemyStrength = in.get<unsigned>();
        briefing.allies = in.get<unsigned>();
        briefing.odds = in.get<float>();
        m_briefing = briefing;
    }
    m_world.readState(in, m_player);
    m_world.readMarket(in);
    // A replica opens on the home fleet like a local session does.
    if (!m_viewReady) { resetView(); m_viewReady = true; }
}

void ConquestSession::savePlayer(wire::Writer& out) const {
    const auto fleet = playerFleet();
    const auto* flagship = m_world.fleet(*fleet);
    out.put(m_credits);
    for (const auto amount : m_cargo) out.put(amount);
    putCaptives(out, m_captives);
    putShips(out, m_ships);
    putItems(out, m_items);
    putJobs(out, m_jobs);
    putCrew(out, m_reserve);
    out.put(m_debt);
    out.put(m_hiredEpoch);
    out.put(static_cast<std::uint32_t>(m_hired.size()));
    for (const auto seed : m_hired) out.put(seed);
    putCrew(out, m_rescued);
    out.put(m_nextJob);
    // Where the fleet is; a fleet in open space is put at the base closest to it.
    out.put(flagship->at ? flagship->at : m_world.nearestNode(flagship->position));
    std::ostringstream random;
    random << m_random;
    out.put(random.str());
}

bool ConquestSession::loadPlayer(wire::Reader& in) {
    try {
        resetPlayer();
        m_credits = in.get<std::uint32_t>();
        for (auto& amount : m_cargo) amount = in.get<unsigned>();
        getCaptives(in, m_captives);
        getShips(in, m_ships);
        getItems(in, m_items);
        getJobs(in, m_jobs);
        getCrew(in, m_reserve);
        m_debt = in.get<std::uint32_t>();
        m_hiredEpoch = in.get<std::uint32_t>();
        const auto hired = in.get<std::uint32_t>();
        if (hired > 100000) throw std::runtime_error("bad save");
        m_hired.clear();
        for (std::uint32_t i = 0; i < hired; ++i) m_hired.push_back(in.get<std::uint32_t>());
        getCrew(in, m_rescued);
        m_nextJob = in.get<std::uint32_t>();
        const auto at = in.get<NodeId>();
        std::istringstream random(in.getString());
        random >> m_random;
        if (m_ships.empty() || !m_world.node(at) || random.fail()) throw std::runtime_error("bad save");
        m_world.removePlayer(m_player);
        m_world.addPlayer(m_player, fleetOf(fieldedShips()), at);
        syncStrength();
        m_lastYear = yearOf(m_world.time());
        resetView();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool ConquestSession::save(wire::Writer& out) const {
    if (m_send || !playerFleet()) return false;
    out.put(m_seed);
    out.put(m_generation);
    m_world.save(out);
    savePlayer(out);
    return true;
}

bool ConquestSession::load(wire::Reader& in, float awaySeconds) {
    try {
        m_seed = in.get<std::uint32_t>();
        m_generation = in.get<unsigned>();
        build();
        m_world.removePlayer(m_player);
        if (!m_world.load(in)) throw std::runtime_error("bad save");
        // The time the game was not played is made up for before the player is back on the map.
        m_world.catchUp(awaySeconds);
        if (!loadPlayer(in)) throw std::runtime_error("bad save");
        return true;
    } catch (const std::exception&) {
        m_generation = 0;
        build();
        return false;
    }
}

}
