#include "conquestuniverse.h"

#include <cmath>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "conquestcalendar.h"
#include "conquestdata.h"
#include "conquesteconomy.h"
#include "conquestfactions.h"

namespace conquest {

namespace {
    using Goods = std::vector<std::pair<Good, int>>;

    // Hubs and settlements stock every commodity (`floor` is the supply of the goods they do not specialise in).
    Market makeMarket(const Goods& produced, const Goods& needed, float floor) {
        Market market;
        market.target.fill(floor);
        market.target[static_cast<std::size_t>(Good::Contraband)] = 0;
        for (const auto& entry : produced) market.target[static_cast<std::size_t>(entry.first)] = static_cast<float>(entry.second);
        for (const auto& entry : needed) market.target[static_cast<std::size_t>(entry.first)] = static_cast<float>(entry.second);
        market.stock = market.target;
        return market;
    }

    FactionId subWithRole(FactionId major, Role role) {
        for (const auto sub : subFactions(major))
            if (factionRole(sub) == role) return sub;
        return 0;
    }

    constexpr float Lagrange = 1.05f;   // L4 and L5 sit 60 degrees ahead of and behind the planet

    BaseType baseTypeByKey(const DataLine& line, const std::string& key) {
        static const char* const Keys[BaseTypeCount]{"outpost", "hub", "yard", "military", "settlement", "mining", "habitat", "alien"};
        for (std::uint8_t i = 0; i < BaseTypeCount; ++i)
            if (key == Keys[i]) return static_cast<BaseType>(i);
        line.fail("unknown base type '" + key + "'");
    }

    BiomeType biomeByKey(const DataLine& line, const std::string& key) {
        static const char* const Keys[BiomeTypeCount]{"", "nebula", "asteroid_field", "debris_field", "trojan", "ring", "ion_storm", "corona", "anomaly", "gravity_well"};
        for (std::uint8_t i = 1; i < BiomeTypeCount; ++i)
            if (key == Keys[i]) return static_cast<BiomeType>(i);
        line.fail("unknown biome '" + key + "'");
    }

    // "ore:95 alloys:50" -> goods with their target stock.
    Goods goodsOf(const DataLine& line, std::size_t index) {
        Goods goods;
        if (index >= line.fields.size()) return goods;
        for (const auto& pair : splitOn(line.fields[index], ' ')) {
            if (pair.empty()) continue;
            const auto parts = splitOn(pair, ':');
            bool found = false;
            for (std::size_t i = 0; i < GoodCount && parts.size() == 2; ++i)
                if (lowerCase(goodInfo(static_cast<Good>(i)).name) == parts[0]) {
                    goods.push_back({static_cast<Good>(i), std::atoi(parts[1].c_str())});
                    found = true;
                }
            if (!found) line.fail("bad goods entry '" + pair + "'");
        }
        return goods;
    }

    struct Station {
        NodeId id;
        FactionId owner;
        BaseType type;
    };
}

NodeId buildUniverse(ConquestWorld& world, std::uint32_t generation, std::map<NodeId, std::uint8_t>& wrecks) {
    using namespace faction;
    const auto sun = world.addNode("SUN", NodeKind::Sun, 0);
    std::vector<Station> stations;
    std::map<std::string, NodeId> named{{"SUN", sun}};
    NodeId home = 0, belt = 0;
    std::vector<std::uint8_t> cruisers;
    std::vector<FactionId> wreckFactions;
    struct WreckSite { std::string name; float x, y; };
    std::vector<WreckSite> sites;

    const auto parentOf = [&](const DataLine& line, const std::string& name) {
        const auto found = named.find(name);
        if (found == named.end()) line.fail("'" + name + "' must be defined before it is used as a parent");
        return found->second;
    };
    const auto phaseOf = [&](const DataLine& line, const std::string& text) {
        if (text == "lagrange") return Lagrange;
        if (text == "-lagrange") return -Lagrange;
        char* end = nullptr;
        const float value = std::strtof(text.c_str(), &end);
        if (text.empty() || *end) line.fail("'" + text + "' is not a phase");
        return value;
    };
    const auto numberOf = [&](const DataLine& line, const std::string& text) {
        char* end = nullptr;
        const float value = std::strtof(text.c_str(), &end);
        if (text.empty() || *end) line.fail("'" + text + "' is not a number");
        return value;
    };
    const auto orbitOf = [&](const DataLine& line, std::size_t index) {
        const auto parts = splitOn(line.at(index), ':');
        const auto need = [&](std::size_t count) { if (parts.size() < count) line.fail("incomplete orbit '" + line.at(index) + "'"); };
        if (parts[0] == "origin") return Orbit{0, 0, 0, 0, 0};
        if (parts[0] == "fixed") {
            need(3);
            const float x = numberOf(line, parts[1]), y = numberOf(line, parts[2]);
            const float length = std::hypot(x, y);
            return Orbit{0, length, length, std::atan2(y, x), 0};
        }
        if (parts[0] == "sun") {
            need(5);
            return Orbit{sun, numberOf(line, parts[1]), numberOf(line, parts[2]), phaseOf(line, parts[3]), numberOf(line, parts[4])};
        }
        if (parts[0] == "ring") {
            need(5);
            const float dist = numberOf(line, parts[2]), stretch = parts.size() > 5 ? numberOf(line, parts[5]) : 1.7f;
            return Orbit{parentOf(line, parts[1]), dist * stretch, dist, phaseOf(line, parts[3]), numberOf(line, parts[4])};
        }
        line.fail("unknown orbit '" + line.at(index) + "'");
    };
    const auto owner = [&](const DataLine& line, std::size_t index) {
        const auto id = factionByKey(line.at(index));
        if (!id) line.fail("unknown faction '" + line.at(index) + "'");
        return id;
    };
    const auto define = [&](const DataLine& line, NodeId id) {
        if (!named.emplace(line.at(1), id).second) line.fail("duplicate name '" + line.at(1) + "'");
    };

    float haven = 0;   // the first planet's distance: its lap is the year
    for (const auto& line : readDataFile("universe.txt")) {
        const auto& kind = line.at(0);
        if (kind == "planet") {
            const float x = line.number_at(2);
            const auto faction = owner(line, 4);
            // Haven's lap is the calendar year, the rest follow Kepler.
            if (haven <= 0) haven = x;
            const float period = YearSeconds * std::pow(x / haven, 1.5f);
            const auto id = world.addNode(line.at(1), NodeKind::Planet, faction, Orbit{sun, x, x / 2, line.number_at(3), period});
            world.setPlanet(id, line.number_at(5), static_cast<std::uint8_t>(line.count_at(6)));
            world.setBase(id, BaseType::Settlement);
            world.setMarket(id, makeMarket(goodsOf(line, 7), goodsOf(line, 8), 65.0f));
            stations.push_back({id, faction, BaseType::Settlement});
            define(line, id);
        } else if (kind == "moon") {
            define(line, world.addNode(line.at(1), NodeKind::Moon, 0, orbitOf(line, 2)));
        } else if (kind == "base") {
            const auto faction = owner(line, 3);
            const auto type = baseTypeByKey(line, line.at(4));
            const auto nodeKind = line.at(2) == "moon" ? NodeKind::Moon : NodeKind::Station;
            const auto id = world.addNode(line.at(1), nodeKind, faction, orbitOf(line, 5));
            world.setBase(id, type);
            if (type != BaseType::Alien) world.setMarket(id, makeMarket(goodsOf(line, 6), goodsOf(line, 7), type == BaseType::Hub ? 65.0f : 45.0f));
            if (line.fields.size() > 8 && line.fields[8] == "hidden") world.setHidden(id, true);
            stations.push_back({id, faction, type});
            define(line, id);
        } else if (kind == "belt") {
            const auto id = world.addNode(line.at(1), NodeKind::Belt, owner(line, 2), orbitOf(line, 5));
            world.setBiome(id, biomeByKey(line, line.at(3)), line.number_at(4));
            if (!belt) belt = id;
            define(line, id);
        } else if (kind == "biome") {
            const auto id = world.addNode(line.at(1), NodeKind::Biome, 0, orbitOf(line, 5));
            world.setBiome(id, biomeByKey(line, line.at(2)), line.number_at(3), static_cast<std::uint8_t>(line.count_at(4)));
            define(line, id);
        } else if (kind == "wreckhulls") {
            for (const auto& key : splitOn(line.at(1), ' ')) {
                if (key.empty()) continue;
                if (!factionByKey(key)) line.fail("unknown faction '" + key + "'");
                wreckFactions.push_back(factionByKey(key));
            }
        } else if (kind == "wreck") {
            sites.push_back({line.at(1), line.number_at(2), line.number_at(3)});
        } else if (kind == "home") {
            home = parentOf(line, line.at(1));
        } else {
            line.fail("unknown record '" + kind + "'");
        }
    }
    if (!home) throw std::runtime_error("The universe has no home record.");

    // Derelict cruisers drift in the dark; a fleet has to pass close by to find one.
    for (const auto major : wreckFactions)
        for (const auto hull : hullsOfFaction(major))
            if (std::string(hullInfo(hull).archetype) == "Battleship") cruisers.push_back(hull);
    for (std::size_t i = 0; i < sites.size() && !cruisers.empty(); ++i) {
        const float length = std::hypot(sites[i].x, sites[i].y);
        const auto id = world.addNode(sites[i].name, NodeKind::Wreck, 0, Orbit{0, length, length, std::atan2(sites[i].y, sites[i].x), 0});
        world.setHidden(id, true);
        wrecks[id] = cruisers[(i * 2 + generation) % cruisers.size()];
    }

    // Who patrols where. Evil bases field raiders, the rest their police, military, traders or miners
    // depending on the kind of base; losses are replaced from time to time.
    for (const auto& entry : stations) {
        const auto major = majorFaction(entry.owner);
        const auto info = factionInfo(major);
        const bool evil = info && info->alignment == Alignment::Evil;
        const auto first = [&](FactionId a, FactionId b) { return a ? a : b; };
        const auto police = first(subWithRole(major, Role::Police), entry.owner);
        const auto trader = subWithRole(major, Role::Trader);
        const auto miner = subWithRole(major, Role::Miner);
        const auto military = subWithRole(major, Role::Military);
        if (entry.type == BaseType::Alien) {
            world.addPatrol(AshenSwarm, 4.5f, entry.id, 2);
        } else if (evil) {
            const bool strong = entry.type == BaseType::Military || entry.type == BaseType::Yard;
            const auto crew = entry.owner != major ? entry.owner : first(subWithRole(major, Role::Enforcer), subWithRole(major, Role::Raider));
            world.addPatrol(crew, strong ? 6.0f : 3.5f, entry.id, 1);
            if (strong) world.addPatrol(crew, 12.0f, entry.id, 1);
            if (entry.type == BaseType::Hub) world.addPatrol(Smugglers, 3.0f, entry.id, 1);
        } else {
            switch (entry.type) {
            case BaseType::Military:
                world.addPatrol(first(military, entry.owner), 13.0f, entry.id, 1);
                world.addPatrol(first(police, entry.owner), 3.0f, entry.id, 1);
                break;
            case BaseType::Yard:
                world.addPatrol(first(trader, entry.owner), 2.5f, entry.id, 1);
                world.addPatrol(first(police, entry.owner), 3.0f, entry.id, 1);
                break;
            case BaseType::Hub:
                world.addPatrol(first(trader, entry.owner), 2.5f, entry.id, 2);
                world.addPatrol(first(police, entry.owner), 3.0f, entry.id, 1);
                break;
            case BaseType::Mining: case BaseType::Habitat:
                world.addPatrol(first(miner, first(trader, entry.owner)), 2.0f, entry.id, 1);
                break;
            case BaseType::Settlement:
                world.addPatrol(first(police, entry.owner), 3.0f, entry.id, 1);
                world.addPatrol(first(trader, entry.owner), 2.5f, entry.id, 1);
                break;
            default:
                world.addPatrol(first(police, entry.owner), 2.5f, entry.id, 1);
                break;
            }
        }
    }
    // Raiders lurk in the belts.
    world.addPatrol(Raiders, 4.0f, belt, 1);
    // The deeper into a faction's heart, the stronger its defence, whoever comes: home fleets around a battleship
    // guard the arsenals, the pirate yards and the hives, and the largest ones the planets.
    for (const auto& entry : stations) {
        const auto major = majorFaction(entry.owner);
        const auto hulls = hullsOfFaction(major);
        if (std::none_of(hulls.begin(), hulls.end(), [](std::uint8_t hull) { return std::string(hullInfo(hull).archetype) == "Battleship"; })) continue;
        const bool planet = entry.type == BaseType::Settlement;
        const auto military = subWithRole(major, Role::Military), enforcer = subWithRole(major, Role::Enforcer);
        const bool pirateYard = entry.type == BaseType::Yard && !military && !enforcer;
        if (!planet && !pirateYard && entry.type != BaseType::Military && entry.type != BaseType::Alien) continue;
        const auto guard = military ? military : enforcer ? enforcer : entry.owner != major ? entry.owner : subWithRole(major, Role::Raider);
        world.addPatrol(guard ? guard : entry.owner, planet ? 45.0f : 30.0f, entry.id, 1);
    }
    return home;
}

}
