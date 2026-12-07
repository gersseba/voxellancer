#include "conquestsession.h"

#include <algorithm>
#include <cmath>

#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    constexpr float CombatTimeoutSeconds = 600.0f;
    // The detail view opens within DetailEnter of a planet and closes beyond DetailExit.
    constexpr float DetailEnter = 0.45f, DetailExit = 1.3f, DetailZoom = 3.5f;

    unsigned shipCount(float strength) {
        return static_cast<unsigned>(std::max(1L, std::lround(strength)));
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

    Market makeMarket(std::initializer_list<std::pair<Good, float>> produced,
        std::initializer_list<std::pair<Good, float>> needed) {
        Market market;
        market.target.fill(45.0f);
        for (const auto& entry : produced) market.target[static_cast<std::size_t>(entry.first)] = entry.second;
        for (const auto& entry : needed) market.target[static_cast<std::size_t>(entry.first)] = entry.second;
        market.stock = market.target;
        return market;
    }
}

ConquestSession::ConquestSession(std::uint32_t seed):
    m_world(seed, CombatTimeoutSeconds), m_seed(seed), m_random(seed) {
    build();
}

ConquestSession::ConquestSession(CommandSink send):
    m_world(1, CombatTimeoutSeconds), m_seed(1), m_random(1), m_send(std::move(send)) {
}

bool ConquestSession::send(const Command& command) const {
    m_send(command);
    return true;
}

void ConquestSession::build() {
    m_world = ConquestWorld(m_seed + m_generation, CombatTimeoutSeconds);
    m_random.seed(m_seed + m_generation);
    m_mode = Mode::Map;
    m_tab = Tab::Market;
    m_briefing.reset();
    m_dock = 0;
    m_focus = m_suppressed = 0;
    m_viewCenter = glm::vec2(0);
    m_viewZoom = 1.0f;
    m_credits = StartCredits;
    m_cargo.fill(0);
    m_ships = {newShip(0)};
    m_jobs.clear();
    m_nextJob = 1;
    // Orbits are ellipses wider than tall so the system fills a widescreen map. Periods are in
    // seconds; the outer bodies need many minutes for a lap.
    constexpr float Wide = 2.0f;
    auto orbit = [&](NodeId parent, float radius, float phase, float period, float stretch = Wide) {
        return Orbit{parent, radius * stretch, radius, phase, period};
    };
    // Five planets circle the sun, each held by one faction. Stations, yards and moons orbit
    // their planet and only show once the map zooms in on it. A few bases belong to somebody
    // else than their planet: the Helios refinery at Joven, a Marshals post at Crimson Hold,
    // and a secret smugglers' nest in Cinder's asteroid belt.
    using namespace faction;
    const auto sun = m_world.addNode("SUN", NodeKind::Sun, 0);
    const auto haven = m_world.addNode("HAVEN", NodeKind::Planet, Concord, orbit(sun, 0.32f, 3.2f, 420));
    const auto home = m_world.addNode("HAVEN STATION", NodeKind::Station, Concord, orbit(haven, 0.36f, 0.4f, 240, 1.7f));
    const auto yard = m_world.addNode("HAVEN SHIPYARD", NodeKind::Station, Aegis, orbit(haven, 0.30f, 3.9f, 200, 1.6f));
    const auto arsenal = m_world.addNode("FLEET ARSENAL", NodeKind::Station, FleetCommand, orbit(haven, 0.42f, 5.4f, 320, 1.6f));
    m_world.addNode("LUNA", NodeKind::Moon, 0, orbit(haven, 0.23f, 2.2f, 150, 1.5f));
    const auto joven = m_world.addNode("JOVEN", NodeKind::Planet, Orion, orbit(sun, 0.52f, 5.2f, 900));
    const auto exchange = m_world.addNode("ORION EXCHANGE", NodeKind::Station, Orion, orbit(joven, 0.36f, 0.3f, 300, 1.7f));
    const auto refinery = m_world.addNode("HELIOS REFINERY", NodeKind::Station, Helios, orbit(joven, 0.29f, 2.0f, 260, 1.6f));
    m_world.addNode("EUROPA", NodeKind::Moon, 0, orbit(joven, 0.26f, 4.0f, 180, 1.5f));
    const auto cinder = m_world.addNode("CINDER", NodeKind::Planet, Deepcore, orbit(sun, 0.70f, 1.7f, 1100));
    const auto prime = m_world.addNode("DEEPCORE PRIME", NodeKind::Station, Deepcore, orbit(cinder, 0.34f, 1.1f, 260, 1.7f));
    const auto belt = m_world.addNode("CINDER BELT", NodeKind::Belt, Deepcore, orbit(cinder, 0.28f, 3.0f, 400, 1.9f));
    const auto nest = m_world.addNode("SMUGGLERS' NEST", NodeKind::Station, Smugglers, orbit(cinder, 0.28f, 3.45f, 400, 1.9f));
    m_world.setHidden(nest, true);
    const auto hold = m_world.addNode("CRIMSON HOLD", NodeKind::Planet, Crimson, orbit(sun, 0.86f, 0.3f, 1600));
    const auto den = m_world.addNode("CRIMSON DEN", NodeKind::Station, Crimson, orbit(hold, 0.34f, 2.4f, 280, 1.7f));
    const auto raiderYard = m_world.addNode("RAIDER YARDS", NodeKind::Station, Raiders, orbit(hold, 0.28f, 4.6f, 240, 1.6f));
    const auto post = m_world.addNode("MARSHAL LISTENING POST", NodeKind::Moon, Marshals, orbit(hold, 0.23f, 1.0f, 170, 1.5f));
    const auto obsidian = m_world.addNode("OBSIDIAN", NodeKind::Planet, BlackSun, orbit(sun, 0.97f, 2.6f, 2000));
    const auto onyx = m_world.addNode("ONYX EXCHANGE", NodeKind::Station, BlackSun, orbit(obsidian, 0.34f, 5.0f, 300, 1.7f));
    const auto enforcerYard = m_world.addNode("OBSIDIAN YARDS", NodeKind::Station, Enforcers, orbit(obsidian, 0.27f, 1.8f, 250, 1.6f));
    m_world.setMarket(home, makeMarket({{Good::Ore, 85}, {Good::Fuel, 70}}, {{Good::Electronics, 15}, {Good::Medicine, 20}}));
    m_world.setMarket(haven, makeMarket({{Good::Food, 80}}, {{Good::Fuel, 25}, {Good::Ore, 30}}));
    m_world.setMarket(yard, makeMarket({{Good::Electronics, 60}}, {{Good::Ore, 40}, {Good::Fuel, 30}}));
    m_world.setMarket(arsenal, makeMarket({{Good::Fuel, 55}}, {{Good::Electronics, 25}, {Good::Medicine, 25}}));
    m_world.setMarket(exchange, makeMarket({{Good::Electronics, 80}, {Good::Medicine, 75}}, {{Good::Ore, 15}, {Good::Food, 20}}));
    m_world.setMarket(joven, makeMarket({{Good::Fuel, 90}, {Good::Food, 60}}, {{Good::Ore, 25}, {Good::Electronics, 20}}));
    m_world.setMarket(refinery, makeMarket({{Good::Fuel, 95}}, {{Good::Ore, 20}}));
    m_world.setMarket(prime, makeMarket({{Good::Ore, 95}}, {{Good::Food, 20}, {Good::Medicine, 25}}));
    m_world.setMarket(cinder, makeMarket({{Good::Ore, 70}, {Good::Fuel, 40}}, {{Good::Electronics, 25}}));
    m_world.setMarket(nest, makeMarket({{Good::Medicine, 90}, {Good::Electronics, 55}}, {{Good::Food, 10}}));
    m_world.setMarket(hold, makeMarket({{Good::Ore, 90}}, {{Good::Medicine, 10}, {Good::Food, 15}}));
    m_world.setMarket(den, makeMarket({{Good::Medicine, 50}}, {{Good::Ore, 20}, {Good::Fuel, 20}}));
    m_world.setMarket(raiderYard, makeMarket({{Good::Fuel, 50}}, {{Good::Electronics, 20}}));
    m_world.setMarket(obsidian, makeMarket({{Good::Electronics, 85}}, {{Good::Fuel, 10}, {Good::Food, 12}}));
    m_world.setMarket(onyx, makeMarket({{Good::Fuel, 60}}, {{Good::Electronics, 15}}));
    m_world.setMarket(enforcerYard, makeMarket({{Good::Medicine, 40}}, {{Good::Food, 20}}));
    m_world.addPlayer(LocalPlayer, 1, home);
    updateFocus();
    m_message.clear();
    if (m_focus) {
        m_viewCenter = m_world.node(m_focus)->position;
        m_viewZoom = DetailZoom;
    }
    // Who patrols and trades where; losses are replaced from time to time.
    m_world.addPatrol(Marshals, 3, home, 2);
    m_world.addPatrol(Marshals, 3, exchange, 1);
    m_world.addPatrol(Marshals, 2, post, 1);
    m_world.addPatrol(FleetCommand, 14, arsenal, 2);
    m_world.addPatrol(Aegis, 3, yard, 1);
    m_world.addPatrol(Helios, 3, refinery, 1);
    m_world.addPatrol(OrionFreight, 3, exchange, 2);
    m_world.addPatrol(OrionEscorts, 6, exchange, 1);
    m_world.addPatrol(Haulers, 3, prime, 1);
    m_world.addPatrol(Prospectors, 2, belt, 2);
    m_world.addPatrol(Raiders, 5, den, 2);
    m_world.addPatrol(Raiders, 4, raiderYard, 1);
    m_world.addPatrol(Raiders, 4, belt, 1);
    m_world.addPatrol(Smugglers, 3, nest, 1);
    m_world.addPatrol(Enforcers, 7, enforcerYard, 2);
    m_world.addPatrol(Runners, 3, onyx, 1);
    for (const auto& entry : m_world.nodes())
        if (entry.second.trades) refillOffers(entry.first);
    m_message = "CLICK A PLANET TO SET COURSE. NEAR IT THE MAP ZOOMS IN. D DOCKS. F SHOWS YOUR STANDING.";
    ++m_layoutRevision;
}

bool ConquestSession::fail(const char* reason) {
    m_message = reason;
    return false;
}

bool ConquestSession::pay(std::uint32_t amount) {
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

bool ConquestSession::canDock() const {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return false;
    const auto* ours = m_world.fleet(*fleet);
    const auto* node = m_world.node(ours->at);
    return ours->state == FleetState::Idle && !ours->moving && node && node->trades &&
        !m_world.hostileToPlayer(LocalPlayer, node->owner);
}

bool ConquestSession::dock() {
    if (m_send) return send({CommandKind::Dock});
    if (!canDock()) {
        const auto fleet = playerFleet();
        const auto* node = fleet && m_mode == Mode::Map ? m_world.node(m_world.fleet(*fleet)->at) : nullptr;
        if (node && node->trades) return fail("DOCKING REFUSED: THE OWNERS OF THIS STATION ARE HOSTILE TO YOU");
        return false;
    }
    m_dock = m_world.fleet(*playerFleet())->at;
    m_mode = Mode::Docked;
    m_tab = Tab::Market;
    m_message = "DOCKED AT " + m_world.node(m_dock)->name;
    deliverJobs();
    return true;
}

void ConquestSession::undock() {
    if (m_send) { send({CommandKind::Undock}); return; }
    if (m_mode != Mode::Docked) return;
    m_mode = Mode::Map;
    m_message = "UNDOCKED. CLICK A SYSTEM TO SET COURSE.";
}

const Market* ConquestSession::market() const {
    return m_mode == Mode::Docked && m_world.node(m_dock) ? &m_world.node(m_dock)->market : nullptr;
}

// The station owner's attitude: a friendly owner sells cheaper and pays better.
float ConquestSession::priceFactor(bool buying) const {
    const auto* node = m_world.node(m_dock);
    if (!node || !majorFaction(node->owner) || majorFaction(node->owner) == PlayerFaction) return 1.0f;
    const float attitude = m_world.standing(LocalPlayer, node->owner) / MaxStanding * PriceSwing;
    return buying ? 1.0f - attitude : 1.0f + attitude;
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
        m_world.adjustStanding(LocalPlayer, node->owner, std::min(2.0f, value / 1000.0f));
}

unsigned ConquestSession::cargoUsed() const {
    unsigned used = 0;
    for (const auto amount : m_cargo) used += amount;
    return used;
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

void ConquestSession::syncStrength() {
    if (const auto fleet = playerFleet()) m_world.setStrength(*fleet, static_cast<float>(m_ships.size()));
}

bool ConquestSession::buyShip(std::uint8_t hull) {
    if (m_send) return send({CommandKind::BuyShip, hull});
    if (m_mode != Mode::Docked || hull >= HullCount) return false;
    if (m_ships.size() >= MaxShips) return fail("FLEET IS FULL");
    if (!pay(hullInfo(hull).price)) return false;
    m_ships.push_back(newShip(hull));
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
    m_ships.erase(m_ships.begin() + static_cast<std::ptrdiff_t>(index));
    syncStrength();
    m_message = "SHIP SOLD";
    return true;
}

bool ConquestSession::setWeapon(std::size_t ship, std::size_t slot, std::uint8_t weapon) {
    if (m_send) return send({CommandKind::SetWeapon, static_cast<std::int32_t>(ship), static_cast<std::int32_t>(slot), weapon});
    if (m_mode != Mode::Docked || ship >= m_ships.size() || slot >= m_ships[ship].weapons.size() ||
        weapon > WeaponCatalogSize) return false;
    auto& current = m_ships[ship].weapons[slot];
    if (current == weapon) return false;
    const std::uint32_t refund = current ? catalogWeapon(current).price / 2 : 0u;
    const std::uint32_t price = weapon ? catalogWeapon(weapon).price : 0u;
    if (price > refund && !pay(price - refund)) return false;
    if (refund > price) m_credits += refund - price;
    current = weapon;
    m_message = weapon ? "FITTED " + catalogWeapon(weapon).name : "WEAPON REMOVED";
    return true;
}

bool ConquestSession::setShield(std::size_t ship, std::uint8_t shield) {
    if (m_send) return send({CommandKind::SetShield, static_cast<std::int32_t>(ship), shield});
    if (m_mode != Mode::Docked || ship >= m_ships.size() || shield > ShieldCatalogSize) return false;
    auto& current = m_ships[ship].shield;
    if (current == shield) return false;
    const std::uint32_t refund = catalogShield(current).price / 2;
    const std::uint32_t price = catalogShield(shield).price;
    if (price > refund && !pay(price - refund)) return false;
    if (refund > price) m_credits += refund - price;
    current = shield;
    m_message = "FITTED " + catalogShield(shield).name;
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
    found->accepted = true;
    m_message = "JOB ACCEPTED";
    return true;
}

void ConquestSession::refillOffers(NodeId node) {
    const auto* offerer = m_world.node(node);
    const FactionId issuer = offerer ? offerer->owner : 0;
    std::vector<NodeId> traders;
    for (const auto& entry : m_world.nodes())
        if (entry.second.trades && entry.first != node) traders.push_back(entry.first);
    const auto offered = [&] {
        return static_cast<unsigned>(std::count_if(m_jobs.begin(), m_jobs.end(),
            [&](const Job& job) { return job.offeredAt == node && !job.accepted; }));
    };
    while (offered() < OffersPerStation && !traders.empty()) {
        Job job;
        job.id = m_nextJob++;
        job.offeredAt = node;
        job.issuer = issuer;
        if (m_random() % 3 != 0) {
            job.kind = JobKind::Deliver;
            job.good = static_cast<Good>(m_random() % GoodCount);
            job.amount = 3 + m_random() % 5;
            job.destination = traders[m_random() % traders.size()];
            job.reward = job.amount * goodInfo(job.good).basePrice * 2 + 80;
        } else {
            job.kind = JobKind::Bounty;
            // The issuer wants its enemies hunted; anybody may want criminals gone.
            std::vector<FactionId> enemies;
            for (const auto major : majorFactions())
                if (major != majorFaction(issuer) && hostileValue(factionRelation(issuer, major))) enemies.push_back(major);
            if (enemies.empty()) enemies = {faction::Crimson, faction::BlackSun};
            job.faction = enemies[m_random() % enemies.size()];
            job.amount = 2 + m_random() % 3;
            job.reward = job.amount * 150 + 100;
        }
        m_jobs.push_back(job);
    }
}

void ConquestSession::deliverJobs() {
    for (auto it = m_jobs.begin(); it != m_jobs.end();) {
        auto& held = m_cargo[static_cast<std::size_t>(it->good)];
        if (!it->accepted || it->kind != JobKind::Deliver || it->destination != m_dock || held < it->amount) {
            ++it;
            continue;
        }
        held -= it->amount;
        m_credits += it->reward;
        m_world.adjustStanding(LocalPlayer, it->issuer, 4.0f);
        m_message = "DELIVERY COMPLETE: +" + std::to_string(it->reward) + " CREDITS";
        const auto origin = it->offeredAt;
        it = m_jobs.erase(it);
        refillOffers(origin);
    }
}

bool ConquestSession::leaveFocus() {
    if (m_send) return send({CommandKind::LeaveFocus});
    const auto fleet = playerFleet();
    if (!m_focus || m_mode != Mode::Map || !fleet) return false;
    const auto* planet = m_world.node(m_focus);
    const auto* ours = m_world.fleet(*fleet);
    if (ours->state == FleetState::InCombat) return false;
    // Head outward, away from the sun, so the system view does not pull the fleet right back in.
    const float length = glm::length(planet->position);
    const glm::vec2 outward = length > 1e-4f ? planet->position / length : glm::vec2(1, 0);
    m_suppressed = m_focus;
    m_focus = 0;
    m_world.orderTo(*fleet, planet->position + outward * (DetailEnter + 0.6f));
    m_message = "BACK IN THE SOLAR SYSTEM. CLICK A PLANET TO SAIL THERE.";
    return true;
}

void ConquestSession::updateFocus() {
    const auto fleet = playerFleet();
    if (!fleet) { m_focus = 0; return; }
    const auto position = m_world.fleet(*fleet)->position;
    const auto distance = [&](NodeId id) { return glm::length(m_world.node(id)->position - position); };
    if (m_suppressed && distance(m_suppressed) > DetailEnter + 0.1f) m_suppressed = 0;
    if (m_focus) {
        if (distance(m_focus) > DetailExit) m_focus = 0;
        else if (distance(m_focus) < DetailEnter) return;
    }
    // A fleet stationed at a planet's station or moon is in that planet's detail view.
    if (const auto* here = m_world.node(m_world.fleet(*fleet)->at); here && here->orbit.parent &&
        m_world.node(here->orbit.parent)->kind == NodeKind::Planet && here->orbit.parent != m_suppressed) {
        m_focus = here->orbit.parent;
        return;
    }
    for (const auto& entry : m_world.nodes())
        if (entry.second.kind == NodeKind::Planet && entry.first != m_suppressed && entry.first != m_focus && distance(entry.first) < DetailEnter) {
            m_focus = entry.first;
            m_message = entry.second.name + ": STATIONS AND MOONS IN VIEW. USE THE BUTTON OR L TO LEAVE.";
            return;
        }
}

void ConquestSession::updateView(float deltaSeconds) {
    const bool focused = m_focus && m_world.node(m_focus);
    const glm::vec2 center = focused ? m_world.node(m_focus)->position : glm::vec2(0);
    const float zoom = focused ? DetailZoom : 1.0f;
    const float k = std::min(1.0f, deltaSeconds * 3.0f);
    m_viewCenter = glm::mix(m_viewCenter, center, k);
    m_viewZoom += (zoom - m_viewZoom) * k;
}

void ConquestSession::update(float deltaSeconds) {
    updateView(deltaSeconds);
    if (m_mode != Mode::Map) return;
    if (m_send) {
        m_world.extrapolate(deltaSeconds);
        return;
    }
    m_world.tick(std::min(deltaSeconds, MaxStepSeconds));
    updateFocus();
    handleEvents();
    const auto fleet = playerFleet();
    if (fleet && !m_world.pendingCombats().empty()) {
        const auto& combat = m_world.pendingCombats().front();
        const auto opponent = combat.first == *fleet ? combat.second : combat.first;
        const auto* enemy = m_world.fleet(opponent);
        m_briefing = CombatBriefing{combat.id, combat.node, m_world.node(combat.node)->name,
            factionName(enemy->faction), enemy->faction, std::min(MaxWave, shipCount(enemy->strength)),
            shipCount(enemy->strength), static_cast<unsigned>(m_ships.size()) - 1};
        m_mode = Mode::Briefing;
    }
}

void ConquestSession::handleEvents() {
    const auto fleet = playerFleet();
    for (const auto& event : m_world.takeEvents()) {
        if (event.kind == EventKind::Discovered) {
            m_message = "SECRET BASE DISCOVERED: " + m_world.node(event.node)->name;
            ++m_layoutRevision;
        } else if (event.kind == EventKind::Arrived && fleet && event.fleet == *fleet) {
            if (canDock()) dock();
            else if (const auto* node = m_world.node(event.node); node && node->trades && m_world.hostileToPlayer(LocalPlayer, node->owner))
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

void ConquestSession::debugEndCombat(bool victory) {
    if (m_send) {
        send({CommandKind::DebugEndCombat, victory ? 1 : 0});
        return;
    }
    if (m_debugCommands && m_mode == Mode::Combat) m_forcedResult = victory;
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
    const auto& combat = m_world.pendingCombats().front();
    const auto opponent = combat.first == player ? combat.second : combat.first;
    const auto brief = *m_briefing;

    const unsigned destroyed = brief.hostiles - std::min(hostilesLeft, brief.hostiles);
    // A wave stands for part of a bigger fleet; every destroyed ship takes one off its strength.
    const unsigned enemyLeft = brief.enemyStrength - std::min(destroyed, brief.enemyStrength);
    const std::uint32_t salvage = destroyed * SalvagePerShip;
    m_credits += salvage;
    // Shooting down a faction's ships costs its goodwill (police take it hardest) and pleases its enemies.
    if (destroyed) {
        const float perShip = factionRole(brief.faction) == Role::Police ? 6.0f : 4.0f;
        m_world.adjustStanding(LocalPlayer, brief.faction, -std::min(20.0f, perShip * destroyed));
    }

    // Lost allies are taken from the end of the fleet; a lost flagship is the first ship.
    const unsigned alliesLost = brief.allies - std::min(alliesLeft, brief.allies);
    for (unsigned i = 0; i < alliesLost && m_ships.size() > 1; ++i) m_ships.pop_back();
    if (!flagshipAlive) m_ships.erase(m_ships.begin());

    m_world.completeCombat(brief.combatId, {
        {player, static_cast<float>(m_ships.size())}, {opponent, static_cast<float>(enemyLeft)}});
    m_world.takeEvents();

    std::string bounty;
    for (auto it = m_jobs.begin(); it != m_jobs.end();) {
        if (it->accepted && it->kind == JobKind::Bounty && it->faction == majorFaction(brief.faction)) {
            it->progress += destroyed;
            if (it->progress >= it->amount) {
                m_credits += it->reward;
                m_world.adjustStanding(LocalPlayer, it->issuer, 6.0f);
                bounty += " BOUNTY PAID: +" + std::to_string(it->reward) + ".";
                const auto origin = it->offeredAt;
                it = m_jobs.erase(it);
                refillOffers(origin);
                continue;
            }
        }
        ++it;
    }

    // The cargo hold shrinks with the fleet; what no longer fits is lost.
    for (auto good = static_cast<std::size_t>(GoodCount); cargoUsed() > cargoCapacity() && good-- > 0;)
        m_cargo[good] -= std::min(m_cargo[good], cargoUsed() - cargoCapacity());

    if (m_ships.empty()) {
        m_mode = Mode::Ended;
        m_message = "YOUR FLEET WAS DESTROYED AT " + brief.place + ".";
    } else {
        m_mode = Mode::Report;
        m_message = std::string(enemyLeft ? "SURVIVED " : "VICTORY AT ") + brief.place + ". " +
            std::to_string(destroyed) + " DESTROYED (+" + std::to_string(salvage) + " SALVAGE)." +
            (enemyLeft ? " " + std::to_string(enemyLeft) + " HOSTILE(S) REMAIN." : std::string()) +
            " " + std::to_string(m_ships.size()) + " SHIP(S) LEFT." + bounty;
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
        ++m_generation;
        build();
    }
}

bool ConquestSession::execute(const Command& command) {
    if (m_send) return false;
    const auto count = [](std::int32_t value) { return static_cast<unsigned>(std::max(0, value)); };
    switch (command.kind) {
    case CommandKind::Travel: return travel(count(command.a));
    case CommandKind::TravelTo: return std::isfinite(command.x) && std::isfinite(command.y) && travelTo({command.x, command.y});
    case CommandKind::LeaveFocus: return leaveFocus();
    case CommandKind::Dock: return dock();
    case CommandKind::Undock: undock(); return true;
    case CommandKind::Buy:
        return command.a >= 0 && command.a < static_cast<int>(GoodCount) && buy(static_cast<Good>(command.a), count(command.b));
    case CommandKind::Sell:
        return command.a >= 0 && command.a < static_cast<int>(GoodCount) && sell(static_cast<Good>(command.a), count(command.b));
    case CommandKind::BuyShip: return command.a >= 0 && command.a < static_cast<int>(HullCount) && buyShip(static_cast<std::uint8_t>(command.a));
    case CommandKind::SellShip: return sellShip(count(command.a));
    case CommandKind::SetWeapon:
        return command.c >= 0 && command.c <= 255 && setWeapon(count(command.a), count(command.b), static_cast<std::uint8_t>(command.c));
    case CommandKind::SetShield:
        return command.b >= 0 && command.b <= 255 && setShield(count(command.a), static_cast<std::uint8_t>(command.b));
    case CommandKind::AcceptJob: return acceptJob(count(command.a));
    case CommandKind::BeginCombat: beginCombat(); return true;
    case CommandKind::Retreat: retreat(); return true;
    case CommandKind::Acknowledge: acknowledge(); return true;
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
    out.put(m_dock);
    out.put(m_focus);
    out.put(m_message);
    out.put(m_credits);
    for (const auto amount : m_cargo) out.put(amount);
    out.put(static_cast<std::uint8_t>(m_ships.size()));
    for (const auto& ship : m_ships) {
        out.put(ship.hull);
        out.put(ship.shield);
        out.put(static_cast<std::uint8_t>(ship.weapons.size()));
        for (const auto weapon : ship.weapons) out.put(weapon);
    }
    out.put(static_cast<std::uint8_t>(m_jobs.size()));
    for (const auto& job : m_jobs) {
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
    }
    m_world.writeState(out, LocalPlayer);
    m_world.writeMarket(out, m_mode == Mode::Docked ? m_dock : 0);
}

void ConquestSession::readState(wire::Reader& in) {
    m_mode = static_cast<Mode>(in.get<std::uint8_t>());
    m_dock = in.get<NodeId>();
    m_focus = in.get<NodeId>();
    m_message = in.getString();
    m_credits = in.get<std::uint32_t>();
    for (auto& amount : m_cargo) amount = in.get<unsigned>();
    m_ships.assign(in.get<std::uint8_t>(), OwnedShip());
    for (auto& ship : m_ships) {
        ship.hull = in.get<std::uint8_t>();
        ship.shield = in.get<std::uint8_t>();
        ship.weapons.assign(in.get<std::uint8_t>(), 0);
        for (auto& weapon : ship.weapons) weapon = in.get<std::uint8_t>();
    }
    m_jobs.assign(in.get<std::uint8_t>(), Job());
    for (auto& job : m_jobs) {
        job.id = in.get<std::uint32_t>();
        job.kind = static_cast<JobKind>(in.get<std::uint8_t>());
        job.offeredAt = in.get<std::uint32_t>();
        job.good = static_cast<Good>(in.get<std::uint8_t>());
        job.amount = in.get<unsigned>();
        job.destination = in.get<std::uint32_t>();
        job.faction = in.get<std::uint32_t>();
        job.issuer = in.get<std::uint32_t>();
        job.reward = in.get<std::uint32_t>();
        job.accepted = in.getBool();
        job.progress = in.get<unsigned>();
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
        m_briefing = briefing;
    }
    m_world.readState(in, LocalPlayer);
    m_world.readMarket(in);
}

}
