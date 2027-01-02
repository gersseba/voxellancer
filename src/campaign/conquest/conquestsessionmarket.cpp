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
}

namespace {
    // How well supplied the workshops of a shipyard or military base are (1 elsewhere): below 0.6 the top gear,
    // top grade and big hulls are not made, below 0.3 not even warships and heavy rockets.
    float workshops(const Node& node) {
        return node.base == BaseType::Yard || node.base == BaseType::Military ? node.readiness : 1.0f;
    }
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
    return static_cast<std::uint32_t>(std::lround(newShipPrice(hull) * (1.0f + (market() ? market()->premium : 0.0f))));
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

unsigned ConquestSession::spaceOf(const Item& item) {
    switch (item.kind) {
    case Item::Weapon: case Item::Launcher: return CargoScale / 10;
    case Item::Mod: return 1;
    default: return item.voxels;
    }
}

unsigned ConquestSession::cargoLoad() const {
    unsigned load = (captiveCount() * CaptiveSpace + crewInHold()) * CargoScale;
    for (const auto amount : m_cargo) load += amount * CargoScale;
    for (const auto& item : m_items) load += spaceOf(item);
    return load;
}

unsigned ConquestSession::cargoUsed() const { return (cargoLoad() + CargoScale - 1) / CargoScale; }

unsigned ConquestSession::cargoFree() const {
    if (m_virtualBase) return 1u << 20;
    const unsigned capacity = cargoCapacity() * CargoScale, load = cargoLoad();
    return capacity > load ? capacity - load : 0;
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
    if (m_mode != Mode::Docked || amount == 0) return false;
    if (wantedHere(good)) return fail("THIS BASE COLLECTS THAT GOOD ITSELF AND SELLS NONE");
    auto* store = m_world.market(m_dock);
    if (store->available(good) < amount) return fail("NOT ENOUGH STOCK");
    if (amount * CargoScale > cargoFree()) return fail("CARGO HOLD FULL");
    const auto cost = quote(*store, good, amount, true, priceFactor(true));
    if (!pay(cost)) return false;
    trade(static_cast<float>(cost));
    store->take(good, amount);
    m_cargo[static_cast<std::size_t>(good)] += amount;
    m_message = "BOUGHT " + std::to_string(amount) + " " + goodInfo(good).name;
    return true;
}

bool ConquestSession::sell(Good good, unsigned amount) {
    if (m_mode != Mode::Docked || amount == 0) return false;
    auto& held = m_cargo[static_cast<std::size_t>(good)];
    if (held < amount) return fail("NOT ENOUGH CARGO");
    if (sellable(good) < amount) return fail("THAT CARGO BELONGS TO A DELIVERY JOB. GIVE THE JOB UP TO RETURN IT");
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
    // The flagship always sails; the others follow in fleet order as far as the player's command reaches.
    std::vector<std::size_t> indices;
    float command = 0;
    for (std::size_t i = 0; i < m_ships.size(); ++i) {
        const float power = shipPower(m_ships[i].hull);
        if (i && (!hasCaptain(m_ships[i]) || command + power > commandLimit() + 0.001f)) continue;
        command += power;
        indices.push_back(i);
    }
    return indices;
}

float ConquestSession::commandUsed() const {
    float used = 0;
    for (const auto i : fieldedIndices()) used += shipPower(m_ships[i].hull);
    return used;
}

void ConquestSession::earnRenown(float amount) {
    const auto before = commandRank();
    m_renown += std::max(0.0f, amount);
    // A promotion waits for the end of the battle the player is in: who is fielded must not change during it.
    if (ownCombat() && before + 1 < CommandRanks.size())
        m_renown = std::min(m_renown, CommandRanks[before + 1].renown - 0.01f);
    if (commandRank() > before) {
        notify("RENOWN: YOU NOW COMMAND FLEETS OF UP TO " + std::to_string(static_cast<int>(commandLimit())) + " POINTS", 0);
        syncStrength();
    }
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
        // Only yards build the big combat hulls; military bases arm fighters and frigates.
        case BaseType::Military: return kind == "Fighter" || kind == "HeavyFighter" || kind == "Bomber";
        case BaseType::Settlement: return civil || kind == "Fighter";
        case BaseType::Hub: return civil;
        default: return civil || kind == "Fighter";
        }
    };
    const float supply = workshops(*node);
    hulls.erase(std::remove_if(hulls.begin(), hulls.end(), [&](std::uint8_t hull) {
        const std::string kind = hullInfo(hull).archetype;
        if (!sells(kind)) return true;
        const bool civil = kind == "Courier" || kind == "Freighter" || kind == "Miner";
        if (supply < 0.3f && !civil && kind != "Fighter") return true;
        return supply < 0.6f && kind == "Battleship";
    }), hulls.end());
    return hulls;
}

bool ConquestSession::buyShip(std::uint8_t hull) {
    if (m_mode != Mode::Docked || hull >= hullCount()) return false;
    const auto forSale = shipsForSale();
    if (std::find(forSale.begin(), forSale.end(), hull) == forSale.end())
        return fail("THIS YARD DOES NOT BUILD THAT HULL");
    if (shipPower(hull) > commandLimit()) return fail("YOUR COMMAND DOES NOT COVER A SHIP THIS BIG: EARN MORE RENOWN");
    if (!pay(hullBuyPrice(hull))) return false;
    m_ships.push_back(newShip(hull));
    m_ships.back().playerOwned = true;
    syncStrength();
    m_message = std::string("BOUGHT A ") + hullInfo(hull).name + ": IT COMES WITHOUT CREW";
    return true;
}

bool ConquestSession::sellShip(std::size_t index) {
    if (m_mode != Mode::Docked || index >= m_ships.size()) return false;
    if (m_ships.size() == 1) return fail("KEEP AT LEAST ONE SHIP");
    const unsigned capacity = cargoCapacity() - hullInfo(m_ships[index].hull).cargo;
    // The crew of the ship moves into the hold; only the player rides along for free.
    const auto crew = static_cast<unsigned>(std::count_if(m_ships[index].crew.begin(), m_ships[index].crew.end(),
        [](const CrewMember& member) { return !isPlayer(member); }));
    // The player moves on to another ship, and if all of them have captains one of those makes room.
    bool replaced = hasPlayer(m_ships[index]);
    for (std::size_t i = 0; i < m_ships.size(); ++i) replaced = replaced && (i == index || hasCaptain(m_ships[i]));
    if (cargoLoad() + (crew + replaced) * CargoScale > capacity * CargoScale) return fail("SELL CARGO FIRST: THE HOLD WOULD OVERFLOW");
    m_credits += shipValue(m_ships[index]) / 2;
    for (auto member : m_ships[index].crew) {
        member.station = NoStation;
        m_reserve.push_back(member);
    }
    const bool flown = hasPlayer(m_ships[index]);
    m_ships.erase(m_ships.begin() + static_cast<std::ptrdiff_t>(index));
    if (flown) ensurePlayer();
    syncStrength();
    m_message = flown ? std::string("SHIP SOLD. YOU NOW FLY THE ") + hullInfo(m_ships.front().hull).name : "SHIP SOLD";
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
            {faction::Federation, {"pulselaser", "pulselasermk2", "kineticrailgun", "disruptor"}, {"thinshield", "thinshieldmk2", "fluxshield"},
                {Mod::Overcharge, Mod::ColdStart, Mod::CapacitorBank, Mod::HardlightShield, Mod::LongBurn, Mod::Painter,
                    Mod::IonWarhead, Mod::ReactorSeeker, Mod::ShieldSeeker}},
            {faction::Alliance, {"heavyautocannon", "pulselaser", "plasmamortar", "barrage"}, {"bulwarkshield", "thinshieldmk2"},
                {Mod::BreakerRound, Mod::HollowPoint, Mod::SurgeCore, Mod::HardlightShield, Mod::LongBurn, Mod::Painter,
                    Mod::BurrowFuse, Mod::GunSeeker}},
            {faction::Outlaws, {"scattercannon", "pulselaser", "heavyautocannon", "plasmamortar", "barrage", "disruptor"}, {"thinshield", "fluxshield"},
                {Mod::Redline, Mod::HairTrigger, Mod::GamblersCore, Mod::SprintShield, Mod::Overcharge, Mod::FieldShunt,
                    Mod::FlashBurn, Mod::Corrosive, Mod::DriveScrambler, Mod::DriveSeeker}}};
        for (const auto& family : families)
            if (family.faction == major) return family;
        return families.front();
    }

    std::uint32_t itemValue(const ConquestSession::Item& item) {
        using Item = ConquestSession::Item;
        switch (item.kind) {
        case Item::Weapon: return weaponPriceOf(item.id, item.mk) + (item.modSlot ? modSlotPrice(weaponPriceOf(item.id, item.mk)) : 0);
        case Item::Shield: return shieldPriceOf(item.id, item.mk, item.voxels);
        case Item::Reactor: return reactorPriceOf(item.id, item.mk, item.voxels);
        case Item::Thruster: return thrusterPriceOf(item.id, item.mk, item.voxels);
        case Item::Launcher: return rockets::launcherPrice(item.mk) + (item.modSlot ? modSlotPrice(rockets::launcherPrice(item.mk)) : 0);
        case Item::Rocket: return rockets::type(item.id).price * item.voxels;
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
    if (m_virtualBase) {
        for (std::uint8_t id = 0; id < rockets::TypeCount; ++id) stock.push_back(id);
        return stock;
    }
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

std::uint32_t ConquestSession::rocketBuyPrice(std::uint8_t type, unsigned launcherMk) const {
    return static_cast<std::uint32_t>(std::lround(rockets::type(type).price * gear::rocketCost(launcherMk) * priceFactor(true)));
}

std::uint32_t ConquestSession::rocketSellPrice(std::uint8_t type, unsigned launcherMk) const {
    return static_cast<std::uint32_t>(std::lround(rockets::type(type).price * gear::rocketCost(launcherMk) * 0.5f * priceFactor(false)));
}

bool ConquestSession::buyRocket(std::size_t ship, std::uint8_t type, unsigned count) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || count == 0 || count > 1000) return false;
    const auto stock = rocketStock();
    if (std::find(stock.begin(), stock.end(), type) == stock.end()) return fail("THIS BASE DOES NOT SELL THAT ROCKET");
    auto& target = m_ships[ship];
    if (!target.launcher) return fail("FIT A ROCKET LAUNCHER FIRST");
    const unsigned size = rockets::type(type).size, free = rocketCapacity(target) - rocketsUsed(target);
    count = std::min(count, free / size);
    if (count == 0) return fail("THE ROCKET BAY IS FULL");
    if (!pay(rocketBuyPrice(type, target.launcher) * count)) return false;
    bool merged = false;
    for (auto& stack : target.rocketStock)
        if (stack.type == type) { stack.count = static_cast<std::uint16_t>(stack.count + count); merged = true; }
    if (!merged) target.rocketStock.push_back({type, static_cast<std::uint16_t>(count)});
    m_message = "BOUGHT " + std::to_string(count) + " " + rockets::type(type).name;
    if (!rockets::fires(target.launcher, rockets::type(type))) m_message += " (LAUNCHER TOO LOW TO FIRE THEM)";
    return true;
}

bool ConquestSession::sellRocket(std::size_t ship, std::size_t stack, unsigned count) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || stack >= m_ships[ship].rocketStock.size() || count == 0) return false;
    auto& entries = m_ships[ship].rocketStock;
    count = std::min<unsigned>(count, entries[stack].count);
    m_credits += rocketSellPrice(entries[stack].type, m_ships[ship].launcher) * count;
    entries[stack].count = static_cast<std::uint16_t>(entries[stack].count - count);
    if (entries[stack].count == 0) entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(stack));
    m_message = "ROCKETS SOLD";
    return true;
}

bool ConquestSession::moveRocket(std::size_t ship, std::size_t stack, int direction) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || (direction != -1 && direction != 1)) return false;
    auto& entries = m_ships[ship].rocketStock;
    const auto other = static_cast<long>(stack) + direction;
    if (stack >= entries.size() || other < 0 || other >= static_cast<long>(entries.size())) return false;
    std::swap(entries[stack], entries[static_cast<std::size_t>(other)]);
    return true;
}

std::vector<ConquestSession::Item> ConquestSession::armouryStock() const {
    std::vector<Item> stock;
    if (m_virtualBase) {
        for (std::uint8_t mk = 1; mk <= gear::MaxMk; ++mk) {
            stock.push_back({Item::Launcher, 0, mk});
            for (std::uint8_t id = 1; id <= WeaponCatalogSize; ++id) stock.push_back({Item::Weapon, id, mk});
            for (std::uint8_t id = 1; id <= ShieldCatalogSize; ++id) stock.push_back({Item::Shield, id, mk});
            for (std::uint8_t tier = 0; tier < energyTierCount(); ++tier) stock.push_back({Item::Reactor, tier, mk});
            for (std::uint8_t tier = 0; tier < thrusterTierCount(); ++tier) stock.push_back({Item::Thruster, tier, mk});
        }
        for (std::size_t mod = 1; mod < gear::ModCount; ++mod) stock.push_back({Item::Mod, static_cast<std::uint8_t>(mod), 1});
        for (std::uint8_t type = 0; type < rockets::TypeCount; ++type) stock.push_back({Item::Rocket, type, 1, 1});
        return stock;
    }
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
        for (std::uint8_t tier = 0; tier < energyTierCount(); ++tier)
            if (mk == 1 || tier == 0 || chance(partShare)) stock.push_back({Item::Reactor, tier, mk});
        for (std::uint8_t tier = 0; tier < thrusterTierCount(); ++tier)
            if (mk == 1 || tier == 0 || chance(partShare)) stock.push_back({Item::Thruster, tier, mk});
    }
    // A military base lets customers it trusts buy from its own arsenal, one Mk above the shops.
    if (type == BaseType::Military && supply >= 0.6f && m_world.standing(m_player, node->owner) >= ArsenalStanding) {
        constexpr std::uint8_t mk = gear::MaxSoldMk + 1;
        for (const auto key : family.weapons) if (chance(50)) stock.push_back({Item::Weapon, catalogWeaponId(key), mk});
        for (const auto key : family.shields) if (chance(50)) stock.push_back({Item::Shield, catalogShieldId(key), mk});
        if (chance(50)) stock.push_back({Item::Reactor, 0, mk});
    }
    for (const auto type : rocketStock()) stock.push_back({Item::Rocket, type, 1, 1});
    return stock;
}

std::uint32_t ConquestSession::buyPriceOf(const Item& item) const {
    return static_cast<std::uint32_t>(std::lround(itemValue(item) * priceFactor(true)));
}

std::uint32_t ConquestSession::sellPriceOf(const Item& item) const {
    return static_cast<std::uint32_t>(std::lround(itemValue(item) * 0.5f * priceFactor(false)));
}

ConquestSession::Item ConquestSession::sizedFor(Item item, std::uint8_t hull) {
    if (item.kind == Item::Shield) item.voxels = static_cast<std::uint16_t>(voxelsFor(hull, gear::ModSlot::Shield));
    else if (item.kind == Item::Reactor) item.voxels = static_cast<std::uint16_t>(voxelsFor(hull, gear::ModSlot::Reactor));
    else if (item.kind == Item::Thruster) item.voxels = static_cast<std::uint16_t>(voxelsFor(hull, gear::ModSlot::Thruster));
    return item;
}

namespace {
    ConquestSession::Item gunItem(std::uint8_t kind, std::uint8_t id, std::uint8_t mk, bool modSlot) {
        ConquestSession::Item item{kind, id, mk};
        item.modSlot = modSlot;
        return item;
    }

    // A tuned mod is work for a shipyard or a military base.
    bool canFitMod(std::uint8_t mod, const Node* base) {
        return gear::modTier(static_cast<gear::Mod>(mod)) < 2 ||
            (base && (base->base == BaseType::Yard || base->base == BaseType::Military));
    }
    constexpr const char* NeedsModSlot = "BUY THE MOD SLOT FIRST";

    // Adds an item to the inventory, merging it into a stack of the same part.
    void addItem(std::vector<ConquestSession::Item>& items, ConquestSession::Item item) {
        if (item.stacks())
            for (auto& held : items)
                if (held.kind == item.kind && held.id == item.id && held.mk == item.mk) {
                    held.voxels = static_cast<std::uint16_t>(held.voxels + item.voxels);
                    return;
                }
        items.push_back(item);
    }
}

bool ConquestSession::buyGear(std::size_t stockIndex, std::size_t forShip) {
    const auto stock = armouryStock();
    if (stockIndex >= stock.size()) return false;
    const auto item = forShip < m_ships.size() ? sizedFor(stock[stockIndex], m_ships[forShip].hull) : stock[stockIndex];
    if (!pay(buyPriceOf(item))) return false;
    m_items.push_back(item);
    m_message = "BOUGHT GEAR";
    return true;
}

bool ConquestSession::sellGear(std::size_t inventoryIndex) {
    if (m_mode != Mode::Docked || inventoryIndex >= m_items.size()) return false;
    m_credits += sellPriceOf(m_items[inventoryIndex]);
    m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
    m_message = "GEAR SOLD";
    return true;
}

bool ConquestSession::fitGear(std::size_t ship, int slot, std::size_t inventoryIndex) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || inventoryIndex >= m_items.size()) return false;
    auto& target = m_ships[ship];
    target.normalize();
    const Item item = m_items[inventoryIndex];
    const bool weaponSlot = slot >= 0 && slot < static_cast<int>(target.weapons.size());
    if (slot == LauncherSlot && item.kind == Item::Mod) {
        const std::string problem = whyNotLauncherMod(target, item.id);
        if (!problem.empty()) return fail(problem.c_str());
        if (!target.launcherModSlot) return fail(NeedsModSlot);
        if (!m_virtualBase && !canFitMod(item.id, m_world.node(m_dock))) return fail("ONLY A SHIPYARD OR MILITARY BASE CAN FIT THAT MOD");
        m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
        if (target.launcherMod) m_items.push_back({Item::Mod, target.launcherMod, 1});
        target.launcherMod = item.id;
        m_message = "FITTED";
        return true;
    }
    if (slot == LauncherSlot) {
        if (item.kind != Item::Launcher) return fail("THAT IS NOT A ROCKET LAUNCHER");
        const std::string problem = whyNotLauncher(target, item.mk);
        if (!problem.empty()) return fail(problem.c_str());
        if (target.launcher) m_items.push_back(gunItem(Item::Launcher, 0, target.launcher, target.launcherModSlot));
        if (target.launcherMod) m_items.push_back({Item::Mod, target.launcherMod, 1});
        target.launcher = item.mk;
        target.launcherMod = 0;
        target.launcherModSlot = item.modSlot;
        m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
        m_message = "FITTED";
        return true;
    }
    if (!weaponSlot && slot != ShieldSlot && slot != ReactorSlot && slot != ThrusterSlot) return fail("NO SUCH SLOT");

    // The part that gets replaced goes back to the armoury, made for the ship it came from.
    std::vector<Item> returned;
    // A refit of a whole slot returns its parts as they were mixed.
    const auto giveBackMix = [&returned, &target](std::uint8_t kind, std::uint8_t id, gear::ModSlot slotKind) {
        const auto mix = partMix(target, slotKind);
        for (std::size_t i = 0; i < mix.size(); ++i)
            if (mix[i] && (id || kind != Item::Shield))
                returned.push_back({kind, id, static_cast<std::uint8_t>(i + 1), static_cast<std::uint16_t>(mix[i])});
    };
    unsigned used = 1;
    const auto kitProblem = [&target](const Item& kit, gear::ModSlot slotKind) {
        return kit.voxels < voxelsFor(target.hull, slotKind) ? "THAT KIT IS TOO SMALL FOR THIS SHIP: BUY ONE FOR IT" : "";
    };
    const auto giveBackMod = [&returned](std::uint8_t mod) {
        if (mod) returned.push_back({Item::Mod, mod, 1});
    };
    std::string why;
    if (item.kind == Item::Mod) {
        const auto slotKind = weaponSlot ? gear::ModSlot::Weapon : slot == ShieldSlot ? gear::ModSlot::Shield : gear::ModSlot::Reactor;
        if (slot == ThrusterSlot || !gear::validMod(item.id) || gear::modInfo(static_cast<gear::Mod>(item.id)).slot != slotKind)
            return fail("THAT MOD DOES NOT FIT THIS SLOT");
        if (!m_virtualBase && !canFitMod(item.id, m_world.node(m_dock)))
            return fail("ONLY A SHIPYARD OR MILITARY BASE CAN FIT THAT MOD");
        Gear& g = weaponSlot ? target.weaponGear[slot] : slot == ShieldSlot ? target.shieldGear : target.energyGear;
        if (weaponSlot && !target.weapons[slot]) return fail("FIT A WEAPON FIRST");
        why = weaponSlot ? whyNotWeapon(target, static_cast<std::size_t>(slot), target.weapons[slot], g.mk, item.id) :
            slot == ShieldSlot ? whyNotShield(target, g.mk, item.id) : whyNotReactor(target, g.mk, item.id);
        if (!why.empty()) return fail(why.c_str());
        if (weaponSlot && !g.modSlot) return fail(NeedsModSlot);
        giveBackMod(g.mod);
        g.mod = item.id;
    } else if (weaponSlot) {
        if (item.kind != Item::Weapon) return fail("THAT IS NOT A WEAPON");
        why = whyNotWeapon(target, slot, item.id, item.mk, 0);
        if (!why.empty()) return fail(why.c_str());
        if (target.weapons[slot])
            returned.push_back(gunItem(Item::Weapon, target.weapons[slot], target.weaponGear[slot].mk, target.weaponGear[slot].modSlot));
        giveBackMod(target.weaponGear[slot].mod);
        target.weapons[slot] = item.id;
        target.weaponGear[slot] = Gear{item.mk, 0, item.modSlot};
    } else if (slot == ShieldSlot) {
        if (item.kind != Item::Shield) return fail("THAT IS NOT A SHIELD");
        why = whyNotShield(target, item.mk, 0);
        if (why.empty()) why = kitProblem(item, gear::ModSlot::Shield);
        if (!why.empty()) return fail(why.c_str());
        giveBackMix(Item::Shield, target.shield, gear::ModSlot::Shield);
        giveBackMod(target.shieldGear.mod);
        used = voxelsFor(target.hull, gear::ModSlot::Shield);
        target.shield = item.id;
        target.shieldGear = Gear{item.mk, 0};
        target.shieldMix.clear();
    } else if (slot == ThrusterSlot) {
        if (item.kind != Item::Thruster) return fail("THAT IS NOT A THRUSTER");
        why = whyNotThruster(target, item.mk);
        if (why.empty()) why = kitProblem(item, gear::ModSlot::Thruster);
        if (!why.empty()) return fail(why.c_str());
        giveBackMix(Item::Thruster, target.thruster, gear::ModSlot::Thruster);
        used = voxelsFor(target.hull, gear::ModSlot::Thruster);
        target.thruster = item.id;
        target.thrusterGear = Gear{item.mk, 0};
        target.thrusterMix.clear();
    } else {
        if (item.kind != Item::Reactor) return fail("THAT IS NOT A REACTOR");
        why = whyNotReactor(target, item.mk, 0);
        if (why.empty()) why = kitProblem(item, gear::ModSlot::Reactor);
        if (!why.empty()) return fail(why.c_str());
        giveBackMix(Item::Reactor, target.energy, gear::ModSlot::Reactor);
        giveBackMod(target.energyGear.mod);
        used = voxelsFor(target.hull, gear::ModSlot::Reactor);
        target.energy = item.id;
        target.energyGear = Gear{item.mk, 0};
        target.energyMix.clear();
    }
    if (item.stacks() && item.voxels > used) m_items[inventoryIndex].voxels = static_cast<std::uint16_t>(item.voxels - used);
    else m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
    for (const auto& part : returned) addItem(m_items, part);
    m_message = "FITTED";
    return true;
}

bool ConquestSession::buyItems(std::size_t stockIndex, unsigned count) {
    const auto stock = armouryStock();
    if (m_mode != Mode::Docked || stockIndex >= stock.size() || count == 0 || count > 10000) return false;
    Item item = stock[stockIndex];
    const unsigned units = item.stacks() ? 1 : count;
    if (item.stacks()) item.voxels = static_cast<std::uint16_t>(count);
    if (spaceOf(item) * units > cargoFree()) return fail("CARGO HOLD FULL");
    if (!pay(buyPriceOf(item) * units)) return false;
    for (unsigned i = 0; i < units; ++i) addItem(m_items, item);
    m_message = "BOUGHT GEAR";
    return true;
}

bool ConquestSession::sellItems(std::size_t inventoryIndex, unsigned count) {
    if (m_mode != Mode::Docked || inventoryIndex >= m_items.size() || count == 0) return false;
    Item& held = m_items[inventoryIndex];
    if (!held.stacks()) {
        // Individual items of the same kind are sold from the first one on.
        const Item item = held;
        unsigned sold = 0;
        for (std::size_t i = 0; i < m_items.size() && sold < count;) {
            if (m_items[i] == item) {
                m_credits += sellPriceOf(item);
                m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(i));
                ++sold;
            } else ++i;
        }
        m_message = "GEAR SOLD";
        return sold > 0;
    }
    count = std::min<unsigned>(count, held.voxels);
    Item sold = held;
    sold.voxels = static_cast<std::uint16_t>(count);
    m_credits += sellPriceOf(sold);
    held.voxels = static_cast<std::uint16_t>(held.voxels - count);
    if (held.voxels == 0) m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
    m_message = "GEAR SOLD";
    return true;
}

bool ConquestSession::assignParts(std::size_t ship, int slot, std::size_t inventoryIndex, unsigned count) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || inventoryIndex >= m_items.size() || count == 0) return false;
    auto& target = m_ships[ship];
    const Item item = m_items[inventoryIndex];
    const auto slotKind = slot == ShieldSlot ? gear::ModSlot::Shield : slot == ReactorSlot ? gear::ModSlot::Reactor : gear::ModSlot::Thruster;
    const auto kind = slot == ShieldSlot ? Item::Shield : slot == ReactorSlot ? Item::Reactor : Item::Thruster;
    if (slot != ShieldSlot && slot != ReactorSlot && slot != ThrusterSlot) return fail("NO SUCH SLOT");
    if (item.kind != kind) return fail("THOSE PARTS DO NOT FIT THIS SLOT");
    const std::string why = slot == ShieldSlot ? whyNotShield(target, item.mk, 0) : slot == ReactorSlot ?
        whyNotReactor(target, item.mk, 0) : whyNotThruster(target, item.mk);
    if (!why.empty()) return fail(why.c_str());
    count = std::min<unsigned>(count, item.voxels);
    auto mix = partMix(target, slotKind);
    // Upgrading replaces the weakest voxels, downgrading the strongest.
    bool upgrade = false;
    for (unsigned mk = 1; mk < item.mk; ++mk) upgrade = upgrade || mix[mk - 1];
    unsigned given = 0;
    std::vector<Item> returned;
    const std::uint8_t oldType = slot == ShieldSlot ? target.shield : slot == ReactorSlot ? target.energy : target.thruster;
    for (unsigned step = 0; step < mix.size() && given < count; ++step) {
        const unsigned mk = upgrade ? step + 1 : static_cast<unsigned>(mix.size()) - step;
        if (mk == item.mk || !mix[mk - 1]) continue;
        const unsigned taken = std::min(count - given, mix[mk - 1]);
        mix[mk - 1] -= taken;
        given += taken;
        if (oldType || slot != ShieldSlot)
            returned.push_back({kind, oldType, static_cast<std::uint8_t>(mk), static_cast<std::uint16_t>(taken)});
    }
    if (given == 0) return fail("NOTHING TO REPLACE: PARTS MIX BY MK, PICK ANOTHER MK");
    mix[item.mk - 1] += given;
    setPartMix(target, slotKind, mix);
    if (slot == ShieldSlot) target.shield = item.id;
    else if (slot == ReactorSlot) target.energy = item.id;
    else target.thruster = item.id;
    // Gear that fell below the Mk its mod needs gives the mod back.
    if (slot != ThrusterSlot) {
        Gear& g = slot == ShieldSlot ? target.shieldGear : target.energyGear;
        if (g.mod && g.mk < gear::modMinMk(static_cast<gear::Mod>(g.mod))) {
            returned.push_back({Item::Mod, g.mod, 1});
            g.mod = 0;
        }
    }
    Item& held = m_items[inventoryIndex];
    held.voxels = static_cast<std::uint16_t>(held.voxels - given);
    if (held.voxels == 0) m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
    for (const auto& part : returned) addItem(m_items, part);
    m_message = "FITTED " + std::to_string(given) + " PARTS";
    return true;
}

bool ConquestSession::loadRockets(std::size_t ship, std::size_t inventoryIndex, unsigned count) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || inventoryIndex >= m_items.size() || count == 0) return false;
    auto& target = m_ships[ship];
    const Item item = m_items[inventoryIndex];
    if (item.kind != Item::Rocket) return fail("THAT IS NOT A ROCKET");
    if (!target.launcher) return fail("FIT A ROCKET LAUNCHER FIRST");
    const unsigned size = rockets::type(item.id).size, free = rocketCapacity(target) - std::min(rocketCapacity(target), rocketsUsed(target));
    count = std::min({count, static_cast<unsigned>(item.voxels), free / size});
    if (count == 0) return fail("THE ROCKET BAY IS FULL");
    bool merged = false;
    for (auto& stack : target.rocketStock)
        if (stack.type == item.id) { stack.count = static_cast<std::uint16_t>(stack.count + count); merged = true; }
    if (!merged) target.rocketStock.push_back({item.id, static_cast<std::uint16_t>(count)});
    Item& held = m_items[inventoryIndex];
    held.voxels = static_cast<std::uint16_t>(held.voxels - count);
    if (held.voxels == 0) m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(inventoryIndex));
    m_message = "LOADED " + std::to_string(count) + " " + rockets::type(item.id).name;
    if (!rockets::fires(target.launcher, rockets::type(item.id))) m_message += " (LAUNCHER TOO LOW TO FIRE THEM)";
    return true;
}

bool ConquestSession::unloadRockets(std::size_t ship, std::size_t stack, unsigned count) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || stack >= m_ships[ship].rocketStock.size() || count == 0) return false;
    auto& entries = m_ships[ship].rocketStock;
    count = std::min<unsigned>(count, entries[stack].count);
    if (count > cargoFree()) return fail("NO ROOM IN THE HOLD");
    addItem(m_items, {Item::Rocket, entries[stack].type, 1, static_cast<std::uint16_t>(count)});
    entries[stack].count = static_cast<std::uint16_t>(entries[stack].count - count);
    if (entries[stack].count == 0) entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(stack));
    m_message = "ROCKETS UNLOADED";
    return true;
}

std::uint32_t ConquestSession::modSlotPriceOf(const OwnedShip& ship, int slot) const {
    std::uint32_t host = 0;
    unsigned mk = 0;
    if (slot == LauncherSlot && ship.launcher && !ship.launcherModSlot) {
        mk = ship.launcher;
        host = rockets::launcherPrice(mk);
    } else if (slot >= 0 && slot < static_cast<int>(ship.weapons.size()) && ship.weapons[slot] && !ship.weaponGearAt(slot).modSlot) {
        mk = ship.weaponGearAt(slot).mk;
        host = weaponPriceOf(ship.weapons[slot], mk);
    }
    // Rarer mods ask for more, but none works below this.
    if (mk < gear::modMinMk(gear::Mod::HollowPoint)) return 0;
    return std::max(1u, static_cast<unsigned>(std::lround(modSlotPrice(host) * priceFactor(true))));
}

bool ConquestSession::buyModSlot(std::size_t ship, int slot) {
    if (m_mode != Mode::Docked || ship >= m_ships.size()) return false;
    auto& target = m_ships[ship];
    target.normalize();
    const auto price = modSlotPriceOf(target, slot);
    if (price == 0) return fail("NO MOD SLOT TO BUY HERE: IT TAKES A GUN OR LAUNCHER OF MK III OR BETTER");
    if (!pay(price)) return false;
    (slot == LauncherSlot ? target.launcherModSlot : target.weaponGear[static_cast<std::size_t>(slot)].modSlot) = true;
    m_message = "MOD SLOT BOUGHT";
    return true;
}

bool ConquestSession::unfitGear(std::size_t ship, int slot, int what) {
    if (m_mode != Mode::Docked || ship >= m_ships.size()) return false;
    auto& target = m_ships[ship];
    target.normalize();
    if (slot == LauncherSlot) {
        if (!target.launcher) return false;
        if (what == 1) {
            if (!target.launcherMod) return false;
            m_items.push_back({Item::Mod, target.launcherMod, 1});
            target.launcherMod = 0;
            m_message = "MOD REMOVED";
            return true;
        }
        if (!target.rocketStock.empty()) return fail("SELL OR USE THE ROCKETS FIRST");
        m_items.push_back(gunItem(Item::Launcher, 0, target.launcher, target.launcherModSlot));
        if (target.launcherMod) m_items.push_back({Item::Mod, target.launcherMod, 1});
        target.launcher = target.launcherMod = 0;
        target.launcherModSlot = false;
        m_message = "GEAR REMOVED";
        return true;
    }
    const bool weaponSlot = slot >= 0 && slot < static_cast<int>(target.weapons.size());
    if (!weaponSlot && slot != ShieldSlot && slot != ReactorSlot && slot != ThrusterSlot) return fail("NO SUCH SLOT");
    if (slot == ThrusterSlot) return fail("A SHIP NEEDS THRUSTERS: FIT ANOTHER SET");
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
        m_items.push_back(gunItem(Item::Weapon, target.weapons[slot], g.mk, g.modSlot));
        target.weapons[slot] = 0;
    } else {
        if (!target.shield) return false;
        const auto mix = partMix(target, gear::ModSlot::Shield);
        for (std::size_t i = 0; i < mix.size(); ++i)
            if (mix[i]) addItem(m_items, {Item::Shield, target.shield, static_cast<std::uint8_t>(i + 1), static_cast<std::uint16_t>(mix[i])});
        target.shield = 0;
        target.shieldMix.clear();
    }
    if (g.mod) m_items.push_back({Item::Mod, g.mod, 1});
    g = Gear();
    m_message = "GEAR REMOVED";
    return true;
}

}
