#include "conquesteconomy.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

#include "conquestfactions.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    constexpr GoodInfo Goods[GoodCount]{
        {"ORE", 20}, {"FUEL", 35}, {"FOOD", 25}, {"ELECTRONICS", 90}, {"MEDICINE", 120},
        {"ALLOYS", 55}, {"MUNITIONS", 70}, {"LUXURIES", 160}, {"CONTRABAND", 220}};
    constexpr auto Con = faction::Confederation, Ali = faction::Alliance, Out = faction::Outlaws;
    constexpr HullInfo Hulls[HullCount]{
        {"swift", "FIGHTER: SWIFT", Con, "Fighter", 700, 6, 2},
        {"lance", "INTERCEPTOR: LANCE", Con, "Interceptor", 900, 4, 2},
        {"guardian", "GUNSHIP: GUARDIAN", Con, "Gunship", 1500, 10, 4},
        {"shuttle", "COURIER: SHUTTLE", Con, "Courier", 500, 14, 2},
        {"warden", "CORVETTE: WARDEN", Con, "Corvette", 2200, 16, 5},
        {"atlas", "FREIGHTER: ATLAS", Con, "Freighter", 1400, 40, 2},
        {"helio", "MINER: HELIO", Con, "Miner", 1100, 24, 2},
        {"rampart", "FRIGATE: RAMPART", Con, "Frigate", 5000, 30, 8},
        {"sentinel", "FRIGATE: SENTINEL", Con, "Frigate", 5000, 30, 6},
        {"capital", "CRUISER: CAPITAL", Con, "Cruiser", 12000, 60, 10},
        {"bolt", "FIGHTER: BOLT", Ali, "Fighter", 700, 6, 2},
        {"talon", "INTERCEPTOR: TALON", Ali, "Interceptor", 900, 4, 2},
        {"hammer", "GUNSHIP: HAMMER", Ali, "Gunship", 1500, 10, 4},
        {"crate", "COURIER: CRATE", Ali, "Courier", 500, 14, 2},
        {"bulwark", "CORVETTE: BULWARK", Ali, "Corvette", 2200, 16, 4},
        {"hauler", "FREIGHTER: HAULER", Ali, "Freighter", 1400, 40, 2},
        {"borer", "MINER: BORER", Ali, "Miner", 1100, 24, 2},
        {"anvil", "FRIGATE: ANVIL", Ali, "Frigate", 5000, 30, 6},
        {"ironclad", "FRIGATE: IRONCLAD", Ali, "Frigate", 5000, 30, 4},
        {"dreadnought", "CRUISER: DREADNOUGHT", Ali, "Cruiser", 12000, 60, 10},
        {"scrapper", "FIGHTER: SCRAPPER", Out, "Fighter", 700, 6, 2},
        {"needle", "INTERCEPTOR: NEEDLE", Out, "Interceptor", 900, 4, 2},
        {"cutlass", "GUNSHIP: CUTLASS", Out, "Gunship", 1500, 10, 3},
        {"dray", "COURIER: DRAY", Out, "Courier", 500, 14, 2},
        {"marauder", "CORVETTE: MARAUDER", Out, "Corvette", 2200, 16, 4},
        {"barge", "FREIGHTER: BARGE", Out, "Freighter", 1400, 40, 2},
        {"rigger", "MINER: RIGGER", Out, "Miner", 1100, 24, 2},
        {"liberator", "FRIGATE: LIBERATOR", Out, "Frigate", 5000, 30, 4},
        {"reaver", "FRIGATE: REAVER", Out, "Frigate", 5000, 30, 4},
        {"warlord", "CRUISER: WARLORD", Out, "Cruiser", 12000, 60, 10}};

    constexpr EnergyTier EnergyTiers[EnergyTierCount]{
        {"STANDARD", 1.0f, 1.0f}, {"RESERVE", 1.35f, 0.9f}, {"OVERCLOCKED", 0.9f, 1.35f}};

    // Loadouts by archetype, limited to what the hulls of that archetype can mount. The
    // first one is the plain starter fit; the others trade shield, guns and energy.
    using Loadouts = std::vector<Loadout>;
    const Loadouts& loadoutsOf(const std::string& archetype) {
        static const std::map<std::string, Loadouts> sets{
            {"Fighter", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"SKIRMISHER", {"pulselasermk2"}, "fluxshield", 2},
                {"BRAWLER", {"scattercannon", "pulselaser"}, "thinshieldmk2", 1}}},
            {"Interceptor", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"HUNTER", {"pulselasermk2"}, "fluxshield", 2},
                {"STINGER", {"scattercannon"}, "thinshieldmk2", 0}}},
            {"Gunship", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"ASSAULT", {"heavyautocannon", "pulselasermk2"}, "thinshieldmk2", 0},
                {"BREACHER", {"scattercannon", "heavyautocannon"}, "bulwarkshield", 1}}},
            {"Courier", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"ARMED", {"pulselasermk2"}, "thinshieldmk2", 0},
                {"RUNNER", {"pulselaser"}, "fluxshield", 2}}},
            {"Corvette", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"BALANCED", {"heavyautocannon", "pulselasermk2"}, "thinshieldmk2", 0},
                {"SNIPER", {"kineticrailgun", "pulselasermk2"}, "fluxshield", 1}}},
            {"Freighter", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"ARMED", {"pulselasermk2"}, "thinshieldmk2", 0},
                {"HARDENED", {"pulselaser"}, "bulwarkshield", 1}}},
            {"Miner", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"ARMED", {"pulselasermk2"}, "thinshieldmk2", 0},
                {"HARDENED", {"pulselaser"}, "bulwarkshield", 1}}},
            {"Frigate", {{"STANDARD", {"pulselasermk2"}, "thinshield", 0},
                {"BROADSIDE", {"heavyautocannon", "pulselasermk2"}, "bulwarkshield", 0},
                {"SIEGE", {"kineticrailgun", "plasmamortar"}, "bulwarkshield", 1},
                {"BREAKER", {"plasmamortar", "pulselasermk2"}, "thinshieldmk2", 2}}},
            {"Cruiser", {{"STANDARD", {"pulselasermk2"}, "thinshield", 0},
                {"BROADSIDE", {"heavyautocannon", "pulselasermk2"}, "bulwarkshield", 0},
                {"SIEGE", {"kineticrailgun", "plasmamortar"}, "bulwarkshield", 1},
                {"BREAKER", {"plasmamortar", "pulselasermk2"}, "thinshieldmk2", 2}}}};
        return sets.at(archetype);
    }
}

const GoodInfo& goodInfo(Good good) { return Goods[static_cast<std::size_t>(good)]; }

const HullInfo& hullInfo(std::uint8_t hull) {
    if (hull >= HullCount) throw std::out_of_range("Unknown hull.");
    return Hulls[hull];
}

float Market::curve(float stock) {
    const float s = std::clamp(stock, 0.0f, MaxStock) / MaxStock;
    if (s <= 0.5f) {
        const float t = 1.0f - 2.0f * s;
        return 1.0f + 1.2f * t * t;
    }
    return 1.0f - 0.45f * (2.0f * s - 1.0f);
}

float Market::priceFactor(Good good) const {
    const auto i = static_cast<std::size_t>(good);
    float factor = curve(stock[i]) * (1.0f + premium);
    if (good == Good::Contraband && lawful) factor *= ContrabandFactor;
    return factor;
}

float Market::shortage(Good good) const {
    const auto i = static_cast<std::size_t>(good);
    if (target[i] <= 1.0f) return 0.0f;
    return std::clamp((target[i] - stock[i]) / target[i], 0.0f, 1.0f);
}

std::uint32_t Market::buyPrice(Good good) const {
    return static_cast<std::uint32_t>(std::lround(Goods[static_cast<std::size_t>(good)].basePrice * priceFactor(good)));
}

std::uint32_t Market::sellPrice(Good good) const {
    return static_cast<std::uint32_t>(std::lround(buyPrice(good) * 0.9f));
}

unsigned Market::available(Good good) const {
    return static_cast<unsigned>(std::max(0.0f, std::floor(stock[static_cast<std::size_t>(good)])));
}

void Market::add(Good good, unsigned amount) {
    auto& value = stock[static_cast<std::size_t>(good)];
    value = std::min(MaxStock, value + static_cast<float>(amount));
}

bool Market::take(Good good, unsigned amount) {
    if (available(good) < amount) return false;
    stock[static_cast<std::size_t>(good)] -= static_cast<float>(amount);
    return true;
}

std::uint8_t hullByKey(const std::string& key) {
    for (std::uint8_t i = 0; i < HullCount; ++i)
        if (key == Hulls[i].key) return i;
    return HullCount;
}

std::vector<std::uint8_t> hullsOfFaction(std::uint32_t major) {
    std::vector<std::uint8_t> result;
    for (std::uint8_t i = 0; i < HullCount; ++i)
        if (Hulls[i].faction == major) result.push_back(i);
    return result;
}

const EnergyTier& energyTier(std::uint8_t tier) {
    if (tier >= EnergyTierCount) throw std::out_of_range("Unknown energy tier.");
    return EnergyTiers[tier];
}

const std::vector<Loadout>& loadouts(std::uint8_t hull) { return loadoutsOf(hullInfo(hull).archetype); }

OwnedShip newShip(std::uint8_t hull, std::size_t loadout) {
    const auto& options = loadouts(hull);
    const auto& chosen = options[loadout % options.size()];
    OwnedShip ship;
    ship.hull = hull;
    for (unsigned i = 0; i < hullInfo(hull).hardpoints; ++i)
        ship.weapons.push_back(catalogWeaponId(chosen.guns[i % chosen.guns.size()]));
    ship.shield = catalogShieldId(chosen.shield);
    ship.energy = chosen.energy;
    ship.normalize();
    return ship;
}

CrewNeeds crewCount(const OwnedShip& ship) {
    CrewNeeds count{};
    for (const auto& member : ship.crew) ++count[std::min<std::size_t>(member.role, CrewRoleCount - 1)];
    return count;
}

CrewEffects crewOf(const OwnedShip& ship) {
    return ship.playerOwned ? crewEffects(hullInfo(ship.hull).archetype, crewCount(ship)) : CrewEffects();
}

bool hasCaptain(const OwnedShip& ship) { return crewCount(ship)[static_cast<std::size_t>(CrewRole::Captain)] > 0; }

std::uint32_t wageBill(const OwnedShip& ship) {
    std::uint32_t total = 0;
    for (const auto& member : ship.crew)
        total += yearlyWage(member, hullInfo(ship.hull).archetype);
    return total;
}

std::uint8_t maxMk(std::uint8_t grade) { return gear::clampMk(std::clamp<unsigned>(grade, 1, MaxGrade) + 1u); }

unsigned weaponClass(std::uint8_t weapon) {
    const std::string key = catalogWeaponKey(weapon);
    return key == "heavyautocannon" || key == "plasmamortar" || key == "kineticrailgun" ? 2u : 1u;
}

unsigned mountClass(std::uint8_t hull) {
    const std::string archetype = hullInfo(hull).archetype;
    return archetype == "Gunship" || archetype == "Corvette" || archetype == "Frigate" || archetype == "Cruiser" ? 2u : 1u;
}

std::uint32_t energyBasePrice(std::uint8_t tier) { return tier == 0 ? 100u : 150u; }

std::uint32_t weaponPriceOf(std::uint8_t weapon, unsigned mk) {
    return weapon ? gear::price(catalogWeapon(weapon).price, mk) : 0u;
}

std::uint32_t shieldPriceOf(std::uint8_t shield, unsigned mk) {
    // The basic shield is free as a Mk I but its upgrades are not.
    const auto base = catalogShield(shield).price;
    return mk <= 1 ? base : gear::price(std::max(base, 60u), mk);
}

std::uint32_t reactorPriceOf(std::uint8_t tier, unsigned mk) { return gear::price(energyBasePrice(tier), mk); }

std::uint32_t refitPrice(std::uint8_t hull, std::uint8_t grade) {
    return static_cast<std::uint32_t>(std::lround(hullInfo(hull).price * 0.3 * std::pow(2.0, grade - 1) / 5.0) * 5);
}

float powerSupply(const OwnedShip& ship) {
    return (1.5f * hullInfo(ship.hull).hardpoints + 1.5f) * gear::power(ship.energyGear.mk) *
        (1.0f + 0.1f * (ship.grade - 1));
}

float powerLoad(const OwnedShip& ship) {
    float load = 0;
    for (std::size_t i = 0; i < ship.weapons.size(); ++i)
        if (ship.weapons[i]) load += (weaponClass(ship.weapons[i]) == 2 ? 1.5f : 1.0f) *
            (0.5f + 0.5f * ship.weaponGearAt(i).mk);
    return load + 0.5f + 0.5f * ship.shieldGear.mk;
}

float powerRatio(const OwnedShip& ship) {
    const float load = powerLoad(ship);
    return load <= 0 ? 1.0f : std::clamp(powerSupply(ship) / load, 0.4f, 1.0f);
}

namespace {
    std::string tierProblem(const OwnedShip& ship, unsigned mk, unsigned mod, gear::ModSlot slot) {
        if (mk < 1 || mk > gear::MaxMk) return "UNKNOWN TIER";
        if (mk > maxMk(ship.grade)) return "NEEDS A HIGHER HULL GRADE (REFIT)";
        if (!gear::validMod(mod)) return "UNKNOWN MOD";
        if (mod && gear::modInfo(static_cast<gear::Mod>(mod)).slot != slot) return "MOD DOES NOT FIT THIS SLOT";
        return "";
    }
}

std::string whyNotWeapon(const OwnedShip& ship, std::size_t slot, std::uint8_t weapon, unsigned mk, unsigned mod) {
    if (slot >= ship.weapons.size()) return "NO SUCH HARDPOINT";
    if (weapon > WeaponCatalogSize) return "UNKNOWN WEAPON";
    if (weapon && weaponClass(weapon) > mountClass(ship.hull)) return "TOO LARGE FOR THIS HULL";
    return tierProblem(ship, mk, mod, gear::ModSlot::Weapon);
}

std::string whyNotShield(const OwnedShip& ship, unsigned mk, unsigned mod) {
    return tierProblem(ship, mk, mod, gear::ModSlot::Shield);
}

std::string whyNotReactor(const OwnedShip& ship, unsigned mk, unsigned mod) {
    return tierProblem(ship, mk, mod, gear::ModSlot::Reactor);
}

unsigned rocketCapacity(const OwnedShip& ship) {
    return ship.launcher ? rockets::capacity(hullInfo(ship.hull).archetype, ship.launcher) : 0;
}

unsigned rocketsUsed(const OwnedShip& ship) {
    unsigned used = 0;
    for (const auto& stack : ship.rocketStock) used += stack.count * rockets::type(stack.type).size;
    return used;
}

std::string whyNotLauncher(const OwnedShip& ship, unsigned mk) {
    if (mk < 1 || mk > gear::MaxMk) return "UNKNOWN TIER";
    if (mk > maxMk(ship.grade)) return "NEEDS A HIGHER HULL GRADE (REFIT)";
    if (rockets::capacity(hullInfo(ship.hull).archetype, mk) < rocketsUsed(ship)) return "TOO MANY ROCKETS ABOARD";
    return "";
}

void armEnemy(OwnedShip& ship) {
    struct Load { const char* archetype; std::vector<std::pair<const char*, unsigned>> rockets; };
    static const std::vector<Load> loads{
        {"Fighter", {{"dart", 2}, {"stinger", 2}}},
        {"Interceptor", {{"stinger", 4}, {"barrage", 8}}},
        {"Gunship", {{"dart", 4}, {"barrage", 12}}},
        {"Corvette", {{"dart", 6}, {"hydra", 2}}},
        {"Frigate", {{"dart", 8}, {"seeker", 4}}},
        {"Cruiser", {{"seeker", 6}, {"torpedo", 3}}}};
    for (const auto& load : loads) {
        if (load.archetype != std::string(hullInfo(ship.hull).archetype)) continue;
        ship.launcher = 1;
        ship.rocketStock.clear();
        for (const auto& entry : load.rockets) {
            const auto id = rockets::idOf(entry.first);
            ship.launcher = std::max<std::uint8_t>(ship.launcher, rockets::type(id).tier);
            ship.rocketStock.push_back({id, static_cast<std::uint16_t>(entry.second)});
        }
        return;
    }
}

std::uint32_t shipValue(const OwnedShip& ship) {
    std::uint32_t value = hullInfo(ship.hull).price + shieldPriceOf(ship.shield, ship.shieldGear.mk);
    for (std::size_t i = 0; i < ship.weapons.size(); ++i) {
        const Gear g = ship.weaponGearAt(i);
        if (ship.weapons[i]) value += weaponPriceOf(ship.weapons[i], g.mk) + gear::modInfo(static_cast<gear::Mod>(g.mod)).price;
    }
    // The starter reactor is part of the hull price.
    value += std::max(100u, reactorPriceOf(ship.energy, ship.energyGear.mk)) - 100u;
    value += gear::modInfo(static_cast<gear::Mod>(ship.shieldGear.mod)).price +
        gear::modInfo(static_cast<gear::Mod>(ship.energyGear.mod)).price;
    for (std::uint8_t g = 1; g < ship.grade; ++g) value += refitPrice(ship.hull, g);
    if (ship.launcher) value += rockets::launcherPrice(ship.launcher);
    for (const auto& stack : ship.rocketStock) value += stack.count * rockets::type(stack.type).price;
    return value;
}

}
