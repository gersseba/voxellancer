#include "conquestsession.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <sstream>
#include <stdexcept>

#include "conquestbattle.h"
#include "conquestsessiondetail.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    constexpr float CombatTimeoutSeconds = 600.0f;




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

ConquestSession::ConquestSession(ReplicaTag):
    m_ownWorld(1, CombatTimeoutSeconds), m_world(m_ownWorld), m_wrecks(m_ownWrecks), m_seed(1), m_random(1) {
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
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return false;
    const bool ordered = m_world.order(*fleet, destination);
    if (ordered) m_message = "COURSE SET: " + m_world.node(destination)->name;
    return ordered;
}

bool ConquestSession::travelTo(glm::vec2 point) {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return false;
    const bool ordered = m_world.orderTo(*fleet, point);
    if (ordered) m_message = "COURSE SET. CLICK A SYSTEM OR ANY POINT TO CHANGE IT.";
    return ordered;
}

bool ConquestSession::intercept(FleetId target) {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet || !m_world.orderFleet(*fleet, target)) return false;
    m_message = "CLOSING IN ON THE FLEET";
    return true;
}

bool ConquestSession::joinEngagement(std::uint32_t engagement, bool firstSide) {
    if (m_mode != Mode::Map) return false;
    const auto fleet = playerFleet();
    if (!fleet || !m_world.joinEngagement(*fleet, engagement, firstSide))
        return fail("THAT FIGHT IS NO LONGER HAPPENING");
    advance({});
    return m_mode == Mode::Briefing;
}

bool ConquestSession::attackContact() {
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
    if (m_mode != Mode::Contact) return;
    m_mode = Mode::Map;
    m_contact = 0;
    m_message = "YOU LEFT THE FLEET ALONE. CLICK A SYSTEM TO SET COURSE.";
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
    if (m_mode != Mode::Docked) return;
    m_mode = Mode::Map;
    const auto grounded = m_ships.size() - fieldedIndices().size();
    m_message = grounded ? std::to_string(grounded) + " SHIP(S) STAY IN THE HANGAR: NO CAPTAIN. CLICK A SYSTEM TO SET COURSE."
                         : "UNDOCKED. CLICK A SYSTEM TO SET COURSE.";
}




void ConquestSession::update(float deltaSeconds) {
    updateView(deltaSeconds);
    if (m_notice.remaining > 0) m_notice.remaining = std::max(0.0f, m_notice.remaining - deltaSeconds);
    if (m_mode != Mode::Map) return;
    advanceWorld(deltaSeconds);
}

void ConquestSession::advanceWorld(float deltaSeconds) {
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
    handleNotices(events);
    if (m_mode != Mode::Map) return;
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
    if (m_debugCommands && m_mode == Mode::Combat) m_forcedResult = victory;
}

void ConquestSession::requestEndCombat() {
    if (canEndCombat()) m_endRequested = true;
}

void ConquestSession::setOptions(bool invulnerable, bool unlimitedFunds) {
    m_invulnerable = invulnerable;
    m_unlimitedFunds = unlimitedFunds;
}

void ConquestSession::debugGrant(std::uint32_t credits) {
    if (m_debugCommands) m_credits += credits;
}

void ConquestSession::retreat() {
    if (m_mode != Mode::Briefing || !m_briefing || !m_world.retreat(m_briefing->combatId)) return;
    m_mode = Mode::Map;
    m_message = "YOUR FLEET FELL BACK FROM " + m_briefing->place;
    m_briefing.reset();
}

void ConquestSession::endCombat(bool flagshipAlive, unsigned alliesLeft, unsigned hostilesLeft) {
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
    if (m_mode != Mode::Map || kind == Assist::None) return;
    m_assist = kind;
    m_mode = Mode::Combat;
    m_message = kind == Assist::Fleet ? "YOU JOIN THE FIGHT WITH YOUR FLEET."
        : kind == Assist::Wingman ? "YOU TAKE OVER A WINGMAN." : "YOU WATCH THE FIGHT.";
}

void ConquestSession::endAssist(const std::vector<bool>& alive, const std::vector<std::vector<rockets::Stack>>& rockets) {
    if (m_assist == Assist::None) return;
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

}
