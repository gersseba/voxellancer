#include "conquesteconomy.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>

#include "conquestdata.h"
#include "conquestfactions.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    // `type` of the voxels in data/voxels.ini
    constexpr std::uint32_t ShieldVoxelType = 0x2, HardpointVoxelType = 0x4, EngineVoxelType = 0x5, EnergyVoxelType = 0x7, CargoVoxelType = 0x9,
        CrewVoxelType = 0x8;

    constexpr GoodInfo Goods[GoodCount]{
        {"ORE", 20}, {"FUEL", 35}, {"FOOD", 25}, {"ELECTRONICS", 90}, {"MEDICINE", 120},
        {"ALLOYS", 55}, {"MUNITIONS", 70}, {"LUXURIES", 160}, {"CONTRABAND", 220}};
    // The reactor and thruster variants, read from data/equipment/{energy,thruster}.ini with the roster.
    std::vector<EnergyTier> EnergyTiers;
    std::vector<ThrusterTier> ThrusterTiers;

    // Alternative fits by archetype for the fleets to pick from; they trade shield, guns and energy. The first
    // entry is a placeholder: each hull's own default fit comes from the [loadout] of its conquest.ini.
    using Loadouts = std::vector<Loadout>;
    const Loadouts& loadoutsOf(const std::string& archetype) {
        static const std::map<std::string, Loadouts> sets{
            {"Fighter", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"SKIRMISHER", {"pulselasermk2"}, "fluxshield", 2},
                {"BRAWLER", {"scattercannon", "pulselaser"}, "thinshieldmk2", 1}}},
            {"HeavyFighter", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"ASSAULT", {"heavyautocannon", "pulselasermk2"}, "thinshieldmk2", 0},
                {"BRAWLER", {"scattercannon", "pulselaser"}, "bulwarkshield", 1}}},
            {"Bomber", {{"STANDARD", {"pulselaser"}, "thinshield", 0},
                {"GUNNER", {"barrage", "pulselasermk2"}, "thinshieldmk2", 0},
                {"BREAKER", {"plasmamortar"}, "bulwarkshield", 1}}},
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
            {"Battleship", {{"STANDARD", {"pulselasermk2"}, "thinshield", 0},
                {"BROADSIDE", {"heavyautocannon", "pulselasermk2"}, "bulwarkshield", 0},
                {"SIEGE", {"kineticrailgun", "plasmamortar"}, "bulwarkshield", 1},
                {"BREAKER", {"plasmamortar", "pulselasermk2"}, "thinshieldmk2", 2}}}};
        return sets.at(archetype);
    }
}

const GoodInfo& goodInfo(Good good) { return Goods[static_cast<std::size_t>(good)]; }

namespace {
    struct Roster {
        std::vector<HullInfo> hulls;
        std::deque<std::string> text;   // owns the strings the hulls point to
        std::vector<std::vector<Loadout>> loadouts;   // per hull: its default fit, then the fits of its class
    };

    void loadEquipmentCurves() {
        gear::Curves curves;
        bool found = false;
        EnergyTiers.clear();
        ThrusterTiers.clear();
        for (const auto& section : readIniFile("equipment.ini")) {
            if (section.name == "curves") {
                found = true;
                curves.gunDamage = section.number_of("gunDamage");
                curves.gunEnergy = section.number_of("gunEnergy");
                curves.rocketDamage = section.number_of("rocketDamage");
                curves.rocketRange = section.number_of("rocketRange");
                curves.rocketHoming = section.number_of("rocketHoming");
                curves.rocketCost = section.number_of("rocketCost");
                curves.price = section.number_of("price");
                if (curves.gunDamage < curves.gunEnergy) section.fail("gun damage must grow at least as fast as gun energy");
                if (curves.rocketCost < curves.rocketDamage) section.fail("rocket cost must grow at least as fast as rocket damage");
            } else if (section.name == "shop") {
                if (section.count_of("maxSoldTier") != gear::MaxSoldMk) section.fail("maxSoldTier does not match the game");
            } else if (section.name == "voxel") {
                curves.cargoPerVoxel = section.number_of("cargo");
                curves.voxelPrice = section.number_of("price");
            } else {
                section.fail("unknown section");
            }
        }
        if (!found) throw std::runtime_error("equipment.ini has no [curves] section.");
        // Shields, reactors and thrusters share one layout: [tiers] growth, [base] per voxel (not thrusters), [variant]s.
        for (const auto& section : readIniPath("data/equipment/shield.ini")) {
            if (section.name == "tiers") curves.shieldGrowth = section.number_of("growth");
            else if (section.name == "base") {
                curves.shieldPerVoxel = section.number_of("capacity");
                curves.shieldRegenPerVoxel = section.number_of("regeneration");
            } else if (section.name != "variant") section.fail("unknown section");
        }
        for (const auto& section : readIniPath("data/equipment/energy.ini")) {
            if (section.name == "tiers") curves.energyGrowth = section.number_of("growth");
            else if (section.name == "base") {
                curves.energyPerVoxel = section.number_of("capacity");
                curves.energyRegenPerVoxel = section.number_of("regeneration");
                curves.energyBulkFrom = section.number_of("bulkFrom");
                curves.energyBulkLoss = section.number_of("bulkLoss");
            } else if (section.name == "variant")
                EnergyTiers.push_back({section.text("name"), section.number_of("capacity"), section.number_of("regeneration")});
            else section.fail("unknown section");
        }
        for (const auto& section : readIniPath("data/equipment/thruster.ini")) {
            if (section.name == "tiers") curves.thruster = section.number_of("growth");
            else if (section.name == "variant")
                ThrusterTiers.push_back({section.text("name"), section.number_of("speed"),
                    section.number_of("acceleration"), section.number_of("turn")});
            else section.fail("unknown section");
        }
        if (curves.shieldGrowth < 1 || curves.energyGrowth < 1 || curves.thruster < 1)
            throw std::runtime_error("data/equipment: tier growth must be at least 1.");
        if (curves.shieldPerVoxel <= 0 || curves.shieldRegenPerVoxel <= 0 || curves.energyPerVoxel <= 0 || curves.energyRegenPerVoxel <= 0)
            throw std::runtime_error("data/equipment: per-voxel base values must be positive.");
        if (curves.energyBulkFrom < 1 || curves.energyBulkLoss < 0 || curves.energyBulkLoss >= 1)
            throw std::runtime_error("data/equipment/energy.ini: bulkFrom must be at least 1 and bulkLoss in [0, 1).");
        if (EnergyTiers.empty() || ThrusterTiers.empty()) throw std::runtime_error("data/equipment needs energy and thruster variants.");
        if (EnergyTiers.size() > 255 || ThrusterTiers.size() > 255) throw std::runtime_error("data/equipment has too many variants.");
        gear::setCurves(curves);
    }

    struct ModelStats {
        unsigned voxels = 0, hardpoints = 0, shield = 0, energy = 0, cargo = 0, engine = 0;
        CrewNeeds crew{};
    };

    // Counts the voxels and the weapon mounts of a run-length coded .vxl model (see ClusterLoader::readVxl).
    ModelStats modelStats(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto* bytes = reinterpret_cast<const unsigned char*>(content.data());
        const auto fail = [&] { throw std::runtime_error(path + ": not a readable typed .vxl model"); };
        if (content.size() < 11 || content.compare(0, 4, "VXL1") != 0 || !bytes[10]) fail();
        std::size_t pos = 11;
        const auto varint = [&] {
            std::uint32_t value = 0;
            for (int shift = 0; shift < 35; shift += 7) {
                if (pos >= content.size()) fail();
                const unsigned char byte = bytes[pos++];
                value |= static_cast<std::uint32_t>(byte & 127) << shift;
                if (byte < 128) return value;
            }
            fail();
            return 0u;
        };
        std::vector<std::uint32_t> palette(varint());
        for (auto& code : palette) {
            if (pos + 4 > content.size()) fail();
            code = bytes[pos] | bytes[pos + 1] << 8 | bytes[pos + 2] << 16 | static_cast<std::uint32_t>(bytes[pos + 3]) << 24;
            pos += 4;
        }
        const std::uint64_t total = static_cast<std::uint64_t>(bytes[4] | bytes[5] << 8) * (bytes[6] | bytes[7] << 8) * (bytes[8] | bytes[9] << 8);
        ModelStats stats;
        for (std::uint64_t cell = 0; cell < total;) {
            const auto index = varint(), run = varint();
            if (index >= palette.size() || !run || cell + run > total) fail();
            cell += run;
            if (!palette[index]) continue;
            stats.voxels += run;
            switch (palette[index] >> 28) {
            case HardpointVoxelType: stats.hardpoints += run; break;
            case ShieldVoxelType: stats.shield += run; break;
            case EnergyVoxelType: stats.energy += run; break;
            case CargoVoxelType: stats.cargo += run; break;
            case EngineVoxelType: stats.engine += run; break;
            case CrewVoxelType: stats.crew[std::min<std::size_t>(palette[index] >> 24 & 15, CrewRoleCount - 1)] += run; break;
            default: break;
            }
        }
        return stats;
    }

    std::vector<std::string> readRosterKeys() {
        const std::string path = "data/campaign/roster.txt";
        std::ifstream in(path);
        if (!in) throw std::runtime_error("Campaign data file not readable: " + path);
        std::vector<std::string> keys;
        std::string text;
        while (std::getline(in, text)) {
            text = splitOn(text, '#').front();
            if (!text.empty()) keys.push_back(text);
        }
        return keys;
    }

    Roster loadRoster() {
        loadEquipmentCurves();
        Roster roster;
        for (const auto& key : readRosterKeys()) {
            if (roster.hulls.size() >= 255) throw std::runtime_error("roster.txt: too many hulls");
            if (std::any_of(roster.hulls.begin(), roster.hulls.end(), [&](const HullInfo& other) { return key == other.key; }))
                throw std::runtime_error("roster.txt: duplicate hull '" + key + "'");
            const std::string folder = "data/worldobjects/ships/" + key + "/", path = folder + key + ".ini";
            const IniSection* general = nullptr;
            const auto sections = readIniPath(path);
            for (const auto& section : sections)
                if (section.name == "general") general = &section;
            if (!general) throw std::runtime_error(path + ": no [general] section");
            // The game-mode data of a ship lives apart from the ship, in conquest.ini beside it.
            const std::string conquestPath = folder + "conquest.ini";
            const IniSection *conquest = nullptr, *start = nullptr;
            const auto modeSections = readIniPath(conquestPath);
            for (const auto& section : modeSections) {
                if (section.name == "conquest") conquest = &section;
                else if (section.name == "loadout") start = &section;
            }
            if (!conquest) throw std::runtime_error(conquestPath + ": no [conquest] section");
            if (!start) throw std::runtime_error(conquestPath + ": no [loadout] section");
            const auto& section = *conquest;
            const auto keep = [&](const std::string& value) { roster.text.push_back(value); return roster.text.back().c_str(); };
            const auto id = factionByKey(general->text("faction"));
            if (!id) general->fail("unknown faction '" + general->text("faction") + "'");
            const auto& archetype = general->text("archetype");
            try { loadoutsOf(archetype); } catch (const std::out_of_range&) { general->fail("unknown class '" + archetype + "'"); }
            const auto model = modelStats(folder + general->text("voxelcluster"));
            const auto weapon = section.range_of("weaponTier"), shield = section.range_of("shieldTier"),
                reactor = section.range_of("reactorTier"), thruster = section.range_of("thrusterTier");
            HullInfo hull{keep(key), keep(section.text("name")), id, keep(archetype), section.count_of("price"),
                static_cast<unsigned>(std::lround(model.cargo * gear::curves().cargoPerVoxel)), model.hardpoints,
                section.count_of("variant"), model.energy * gear::curves().energyPerVoxel,
                model.shield * gear::curves().shieldPerVoxel, general->number_of("maxSpeed"),
                general->number_of("turnRate"), model.voxels, {weapon.first, weapon.second}, {shield.first, shield.second},
                {reactor.first, reactor.second}, {thruster.first, thruster.second}, model.shield, model.energy, model.engine};
            if (!hull.hardpoints) section.fail("a hull needs at least one hardpoint");
            for (const auto& range : {hull.weapon, hull.shieldTier, hull.reactor, hull.thruster})
                if (range.low < 1 || range.high > gear::MaxMk) section.fail("tiers must lie within Mk 1-" + std::to_string(gear::MaxMk));
            if (!hull.engineVoxels) section.fail("a hull needs engine voxels");
            if (model.crew != crewRequired(archetype)) section.fail("the crew stations of the model do not fit a " + archetype);
            roster.hulls.push_back(hull);

            Loadout fit{"STANDARD", {}, keep(start->text("shield")), 0};
            for (const auto& gun : splitOn(start->text("guns"), ',')) fit.guns.push_back(keep(gun));
            if (fit.guns.empty()) start->fail("a loadout needs a gun");
            const auto& energyName = start->text("energy");
            while (fit.energy < EnergyTiers.size() && energyName != EnergyTiers[fit.energy].name) ++fit.energy;
            if (fit.energy >= EnergyTiers.size()) start->fail("unknown energy tier '" + energyName + "'");
            const auto& thrusterName = start->text("thruster");
            while (fit.thruster < ThrusterTiers.size() && thrusterName != ThrusterTiers[fit.thruster].name) ++fit.thruster;
            if (fit.thruster >= ThrusterTiers.size()) start->fail("unknown thruster tier '" + thrusterName + "'");
            std::vector<Loadout> fits{fit};
            const auto& classFits = loadoutsOf(archetype);
            for (auto alternative = classFits.begin() + 1; alternative != classFits.end(); ++alternative) {
                fits.push_back(*alternative);
                fits.back().thruster = fit.thruster;   // the thrusters belong to the role of the hull
            }
            roster.loadouts.push_back(fits);
        }
        if (roster.hulls.empty()) throw std::runtime_error("The roster has no hulls.");
        return roster;
    }

    const Roster& roster() {
        static const Roster loaded = loadRoster();
        return loaded;
    }
}

std::size_t hullCount() { return roster().hulls.size(); }

const HullInfo& hullInfo(std::uint8_t hull) {
    if (hull >= hullCount()) throw std::out_of_range("Unknown hull.");
    return roster().hulls[hull];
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
    const auto& hulls = roster().hulls;
    for (std::size_t i = 0; i < hulls.size(); ++i)
        if (key == hulls[i].key) return static_cast<std::uint8_t>(i);
    return static_cast<std::uint8_t>(hulls.size());
}

std::vector<std::uint8_t> hullsOfFaction(std::uint32_t major) {
    std::vector<std::uint8_t> result;
    for (std::size_t i = 0; i < hullCount(); ++i)
        if (roster().hulls[i].faction == major) result.push_back(static_cast<std::uint8_t>(i));
    return result;
}

std::size_t thrusterTierCount() { roster(); return ThrusterTiers.size(); }

std::size_t energyTierCount() { roster(); return EnergyTiers.size(); }

const ThrusterTier& thrusterTier(std::uint8_t tier) {
    roster();
    if (tier >= ThrusterTiers.size()) throw std::out_of_range("Unknown thruster tier.");
    return ThrusterTiers[tier];
}

const EnergyTier& energyTier(std::uint8_t tier) {
    roster();
    if (tier >= EnergyTiers.size()) throw std::out_of_range("Unknown energy tier.");
    return EnergyTiers[tier];
}

const std::vector<Loadout>& loadouts(std::uint8_t hull) {
    hullInfo(hull);
    return roster().loadouts[hull];
}

OwnedShip newShip(std::uint8_t hull, std::size_t loadout) {
    const auto& options = loadouts(hull);
    const auto& chosen = options[loadout % options.size()];
    OwnedShip ship;
    ship.hull = hull;
    for (unsigned i = 0; i < hullInfo(hull).hardpoints; ++i)
        ship.weapons.push_back(catalogWeaponId(chosen.guns[i % chosen.guns.size()]));
    ship.shield = catalogShieldId(chosen.shield);
    ship.energy = chosen.energy;
    ship.thruster = chosen.thruster;
    ship.normalize();
    const auto& info = hullInfo(hull);
    for (auto& gun : ship.weaponGear) gun.mk = static_cast<std::uint8_t>(info.weapon.low);
    ship.shieldGear.mk = static_cast<std::uint8_t>(info.shieldTier.low);
    ship.energyGear.mk = static_cast<std::uint8_t>(info.reactor.low);
    ship.thrusterGear.mk = static_cast<std::uint8_t>(info.thruster.low);
    return ship;
}

CrewNeeds crewCount(const OwnedShip& ship) {
    CrewNeeds count{};
    for (const auto& member : ship.crew) ++count[std::min<std::size_t>(member.role, CrewRoleCount - 1)];
    return count;
}

CrewEffects crewOf(const OwnedShip& ship) {
    return ship.playerOwned || !ship.crew.empty() ? crewEffects(hullInfo(ship.hull).archetype, crewCount(ship)) : CrewEffects();
}

bool hasCaptain(const OwnedShip& ship) { return crewCount(ship)[static_cast<std::size_t>(CrewRole::Captain)] > 0; }

const CrewMember* memberAt(const OwnedShip& ship, std::size_t station) {
    const auto found = std::find_if(ship.crew.begin(), ship.crew.end(), [&](const CrewMember& member) { return member.station == station; });
    return found == ship.crew.end() ? nullptr : &*found;
}

bool stationLost(const OwnedShip& ship, std::size_t station) { return station < 32 && (ship.stationsLost >> station & 1u); }

const OwnedShip::HeldStation* heldStation(const OwnedShip& ship, std::size_t station) {
    const auto found = std::find_if(ship.held.begin(), ship.held.end(), [&](const auto& held) { return held.station == station; });
    return found == ship.held.end() ? nullptr : &*found;
}

std::optional<std::size_t> openStation(const OwnedShip& ship, CrewRole role) {
    const std::string archetype = hullInfo(ship.hull).archetype;
    const auto first = firstStation(archetype, role);
    for (std::size_t station = first; station < first + crewRequired(archetype)[static_cast<std::size_t>(role)]; ++station)
        if (!memberAt(ship, station) && !stationLost(ship, station) && !heldStation(ship, station)) return station;
    return std::nullopt;
}

void board(OwnedShip& ship, CrewMember member, std::size_t station) {
    member.station = static_cast<std::uint8_t>(station);
    ship.held.erase(std::remove_if(ship.held.begin(), ship.held.end(),
        [&](const auto& held) { return held.station == station || held.seed == member.seed; }), ship.held.end());
    ship.crew.push_back(member);
}

void crewUp(OwnedShip& ship, PilotRank captain, std::uint32_t seed) {
    std::mt19937 random(seed * 2654435761u + 97u);
    const std::string archetype = hullInfo(ship.hull).archetype;
    for (std::size_t station = 0; station < stationCount(archetype); ++station) {
        if (memberAt(ship, station)) continue;
        const auto role = stationRole(archetype, station);
        CrewMember member{static_cast<std::uint8_t>(role), (static_cast<std::uint32_t>(random()) & 0x7fffffffu) | 1u, captain};
        if (role == CrewRole::Gunner) {
            // Half of them match the captain, the others are a rank better or worse.
            const int step = static_cast<int>(random() % 4) - 1;
            member.rank = static_cast<PilotRank>(std::clamp(static_cast<int>(captain) + (step > 1 ? 0 : step), 0, static_cast<int>(PilotRankCount) - 1));
        }
        board(ship, member, station);
    }
}

PilotRank pilotOf(const OwnedShip& ship) {
    for (const auto& member : ship.crew)
        if (static_cast<CrewRole>(member.role) == CrewRole::Captain && !isPlayer(member)) return member.rank;
    return PilotRank::Regular;
}

bool hasPlayer(const OwnedShip& ship) {
    return std::any_of(ship.crew.begin(), ship.crew.end(), [](const CrewMember& member) { return isPlayer(member); });
}

bool fullyCrewed(const OwnedShip& ship) { return missingCrew(ship).empty(); }

std::string missingCrew(const OwnedShip& ship) {
    const auto need = crewRequired(hullInfo(ship.hull).archetype);
    auto have = crewCount(ship);
    for (const auto& held : ship.held) ++have[static_cast<std::size_t>(stationRole(hullInfo(ship.hull).archetype, held.station))];
    std::string text;
    for (std::size_t role = 0; role < CrewRoleCount; ++role) {
        if (have[role] >= need[role]) continue;
        const auto missing = need[role] - have[role];
        text += (text.empty() ? "" : ", ") + std::to_string(missing) + " " + roleName(static_cast<CrewRole>(role)) + (missing > 1 ? "S" : "");
    }
    return text;
}

std::uint32_t wageBill(const OwnedShip& ship) {
    std::uint32_t total = 0;
    for (const auto& member : ship.crew)
        total += yearlyWage(member, hullInfo(ship.hull).archetype);
    return total;
}

unsigned maxMk(std::uint8_t hull, gear::ModSlot slot) {
    const auto& info = hullInfo(hull);
    return (slot == gear::ModSlot::Weapon || slot == gear::ModSlot::Launcher ? info.weapon : slot == gear::ModSlot::Shield ? info.shieldTier :
        slot == gear::ModSlot::Thruster ? info.thruster : info.reactor).high;
}

std::uint32_t energyBasePrice(std::uint8_t tier) { return tier == 0 ? 100u : 150u; }

unsigned voxelsFor(std::uint8_t hull, gear::ModSlot slot) {
    const auto& info = hullInfo(hull);
    return slot == gear::ModSlot::Shield ? info.shieldVoxels : slot == gear::ModSlot::Thruster ? info.engineVoxels : info.energyVoxels;
}

std::uint32_t weaponPriceOf(std::uint8_t weapon, unsigned mk) {
    return weapon ? gear::price(catalogWeapon(weapon).price, mk) : 0u;
}

std::uint32_t shieldPriceOf(std::uint8_t shield, unsigned mk, unsigned voxels) {
    // The basic shield is free as a Mk I but its upgrades are not.
    const auto base = catalogShield(shield).price;
    return mk <= 1 ? gear::priceForVoxels(base, 1, voxels) : gear::priceForVoxels(std::max(base, 60u), mk, voxels);
}

std::uint32_t reactorPriceOf(std::uint8_t tier, unsigned mk, unsigned voxels) {
    return gear::priceForVoxels(energyBasePrice(tier), mk, voxels);
}

std::uint32_t thrusterPriceOf(std::uint8_t tier, unsigned mk, unsigned voxels) {
    return gear::priceForVoxels(tier == 0 ? 80u : 120u, mk, voxels);
}

// A reactor reserve is meant to cover this many volleys of the guns at once; fewer slow the regeneration.
constexpr float VolleysInReserve = 10.0f;

namespace {
    Gear& gearOf(OwnedShip& ship, gear::ModSlot slot) {
        return slot == gear::ModSlot::Shield ? ship.shieldGear : slot == gear::ModSlot::Reactor ? ship.energyGear : ship.thrusterGear;
    }
    std::vector<std::uint16_t>& mixOf(OwnedShip& ship, gear::ModSlot slot) {
        return slot == gear::ModSlot::Shield ? ship.shieldMix : slot == gear::ModSlot::Reactor ? ship.energyMix : ship.thrusterMix;
    }
    float powerOf(gear::ModSlot slot, unsigned mk) {
        return slot == gear::ModSlot::Shield ? gear::shieldPower(mk) : slot == gear::ModSlot::Reactor ? gear::reactorPower(mk) :
            gear::thrusterPower(mk);
    }
}

PartMix partMix(const OwnedShip& ship, gear::ModSlot slot) {
    PartMix mix{};
    const auto& stored = slot == gear::ModSlot::Shield ? ship.shieldMix : slot == gear::ModSlot::Reactor ? ship.energyMix : ship.thrusterMix;
    const Gear& fitted = slot == gear::ModSlot::Shield ? ship.shieldGear : slot == gear::ModSlot::Reactor ? ship.energyGear : ship.thrusterGear;
    unsigned total = 0;
    for (std::size_t i = 0; i < stored.size() && i < mix.size(); ++i) total += mix[i] = stored[i];
    const unsigned voxels = voxelsFor(ship.hull, slot);
    if (total != voxels) {
        mix = {};
        mix[gear::clampMk(fitted.mk) - 1] = voxels;
    }
    return mix;
}

void setPartMix(OwnedShip& ship, gear::ModSlot slot, const PartMix& mix) {
    unsigned used = 0, best = 1;
    for (std::size_t i = 0; i < mix.size(); ++i)
        if (mix[i]) { ++used; best = static_cast<unsigned>(i + 1); }
    auto& stored = mixOf(ship, slot);
    gearOf(ship, slot).mk = static_cast<std::uint8_t>(best);
    if (used <= 1) stored.clear();
    else stored.assign(mix.begin(), mix.end());
}

float partPower(const OwnedShip& ship, gear::ModSlot slot) {
    const auto mix = partMix(ship, slot);
    float sum = 0;
    unsigned total = 0;
    for (std::size_t i = 0; i < mix.size(); ++i) { sum += mix[i] * powerOf(slot, static_cast<unsigned>(i + 1)); total += mix[i]; }
    return total ? sum / static_cast<float>(total) : 1.0f;
}

std::uint32_t partsValue(const OwnedShip& ship, gear::ModSlot slot) {
    const auto mix = partMix(ship, slot);
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < mix.size(); ++i) {
        if (!mix[i]) continue;
        const auto mk = static_cast<unsigned>(i + 1);
        value += slot == gear::ModSlot::Shield ? shieldPriceOf(ship.shield, mk, mix[i]) :
            slot == gear::ModSlot::Reactor ? reactorPriceOf(ship.energy, mk, mix[i]) : thrusterPriceOf(ship.thruster, mk, mix[i]);
    }
    return value;
}

float powerSupply(const OwnedShip& ship) { return hullInfo(ship.hull).energy * partPower(ship, gear::ModSlot::Reactor); }

float powerLoad(const OwnedShip& ship) {
    float load = 0;
    for (std::size_t i = 0; i < ship.weapons.size(); ++i)
        if (ship.weapons[i]) load += catalogWeapon(ship.weapons[i]).energyCost * gear::gunEnergy(ship.weaponGearAt(i).mk);
    return load * VolleysInReserve;
}

float powerRatio(const OwnedShip& ship) {
    const float load = powerLoad(ship);
    return load <= 0 ? 1.0f : std::clamp(powerSupply(ship) / load, 0.4f, 1.0f);
}

namespace {
    std::string tierProblem(const OwnedShip& ship, unsigned mk, unsigned mod, gear::ModSlot slot) {
        if (mk < 1 || mk > gear::MaxMk) return "UNKNOWN TIER";
        if (mk > maxMk(ship.hull, slot)) return "ABOVE THE TIER CAP OF THIS HULL";
        if (!gear::validMod(mod)) return "UNKNOWN MOD";
        if (mod && (slot == gear::ModSlot::Thruster || gear::modInfo(static_cast<gear::Mod>(mod)).slot != slot))
            return "MOD DOES NOT FIT THIS SLOT";
        if (mk < gear::modMinMk(static_cast<gear::Mod>(mod)))
            return gear::modMinMk(static_cast<gear::Mod>(mod)) >= 5 ? "THIS MOD NEEDS MK V GEAR OR BETTER" : "THIS MOD NEEDS MK III GEAR OR BETTER";
        return "";
    }
}

std::string whyNotWeapon(const OwnedShip& ship, std::size_t slot, std::uint8_t weapon, unsigned mk, unsigned mod) {
    if (slot >= ship.weapons.size()) return "NO SUCH HARDPOINT";
    if (weapon > WeaponCatalogSize) return "UNKNOWN WEAPON";
    return tierProblem(ship, mk, mod, gear::ModSlot::Weapon);
}

std::string whyNotShield(const OwnedShip& ship, unsigned mk, unsigned mod) {
    return tierProblem(ship, mk, mod, gear::ModSlot::Shield);
}

std::string whyNotReactor(const OwnedShip& ship, unsigned mk, unsigned mod) {
    return tierProblem(ship, mk, mod, gear::ModSlot::Reactor);
}

std::string whyNotThruster(const OwnedShip& ship, unsigned mk) {
    return tierProblem(ship, mk, 0, gear::ModSlot::Thruster);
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
    if (mk > hullInfo(ship.hull).weapon.high) return "ABOVE THE TIER CAP OF THIS HULL";
    if (rockets::capacity(hullInfo(ship.hull).archetype, mk) < rocketsUsed(ship)) return "TOO MANY ROCKETS ABOARD";
    return "";
}

std::string whyNotLauncherMod(const OwnedShip& ship, unsigned mod) {
    if (!ship.launcher) return "FIT A ROCKET LAUNCHER FIRST";
    return tierProblem(ship, ship.launcher, mod, gear::ModSlot::Launcher);
}

std::uint32_t modSlotPrice(std::uint32_t hostPrice) { return hostPrice / 2; }

void armEnemy(OwnedShip& ship) {
    struct Load { const char* archetype; std::vector<std::pair<const char*, unsigned>> rockets; };
    static const std::vector<Load> loads{
        {"Fighter", {{"dart", 2}, {"stinger", 2}}},
        {"HeavyFighter", {{"dart", 4}, {"stinger", 4}}},
        {"Bomber", {{"stinger", 8}, {"seeker", 4}}},
        {"Gunship", {{"dart", 4}, {"barrage", 12}}},
        {"Corvette", {{"dart", 6}, {"hydra", 2}}},
        {"Battleship", {{"seeker", 6}, {"torpedo", 3}}}};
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

unsigned commandRankOf(float renown) {
    unsigned rank = 0;
    while (rank + 1 < CommandRanks.size() && renown >= CommandRanks[rank + 1].renown) ++rank;
    return rank;
}

float commandLimitOf(unsigned rank) { return CommandRanks[std::min<std::size_t>(rank, CommandRanks.size() - 1)].limit; }

std::uint32_t newShipPrice(std::uint8_t hull) { return shipValue(newShip(hull)); }

std::uint32_t shipValue(const OwnedShip& ship) {
    const auto& hull = hullInfo(ship.hull);
    std::uint32_t value = hull.price + partsValue(ship, gear::ModSlot::Shield);
    for (std::size_t i = 0; i < ship.weapons.size(); ++i) {
        const Gear g = ship.weaponGearAt(i);
        if (ship.weapons[i]) value += weaponPriceOf(ship.weapons[i], g.mk) + gear::modInfo(static_cast<gear::Mod>(g.mod)).price +
            (g.modSlot ? modSlotPrice(weaponPriceOf(ship.weapons[i], g.mk)) : 0);
    }
    // The starter reactor is part of the hull price.
    const auto starterReactor = reactorPriceOf(0, 1, hull.energyVoxels);
    value += std::max(starterReactor, partsValue(ship, gear::ModSlot::Reactor)) - starterReactor;
    // Likewise the balanced Mk I thrusters.
    const auto starterThruster = thrusterPriceOf(0, 1, hull.engineVoxels);
    value += std::max(starterThruster, partsValue(ship, gear::ModSlot::Thruster)) - starterThruster;
    value += gear::modInfo(static_cast<gear::Mod>(ship.shieldGear.mod)).price +
        gear::modInfo(static_cast<gear::Mod>(ship.energyGear.mod)).price;
    if (ship.launcher) value += rockets::launcherPrice(ship.launcher) + gear::modInfo(static_cast<gear::Mod>(ship.launcherMod)).price +
        (ship.launcherModSlot ? modSlotPrice(rockets::launcherPrice(ship.launcher)) : 0);
    for (const auto& stack : ship.rocketStock) value += stack.count * rockets::type(stack.type).price;
    return value;
}

}
