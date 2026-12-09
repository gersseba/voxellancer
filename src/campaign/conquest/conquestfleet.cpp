#include <string>
#include "conquestfleet.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

#include "conquesteconomy.h"

namespace conquest {

namespace {
    struct Power { const char* archetype; float power; };
    constexpr Power Powers[]{
        {"Fighter", 1.0f}, {"Interceptor", 1.0f}, {"Gunship", 2.5f}, {"Corvette", 4.0f},
        {"Frigate", 8.0f}, {"Cruiser", 20.0f}, {"Courier", 0.3f}, {"Freighter", 0.6f}, {"Miner", 0.4f}};

    struct Pick { const char* archetype; int weight; };
    using Recipe = std::vector<Pick>;

    const Recipe& recipeOf(Role role) {
        static const Recipe police{{"Interceptor", 3}, {"Fighter", 3}, {"Gunship", 1}};
        static const Recipe military{{"Fighter", 2}, {"Gunship", 2}, {"Corvette", 2}, {"Frigate", 1}, {"Cruiser", 1}};
        static const Recipe trader{{"Freighter", 3}, {"Courier", 2}, {"Corvette", 1}};
        static const Recipe miner{{"Miner", 3}, {"Freighter", 1}};
        static const Recipe raider{{"Fighter", 3}, {"Interceptor", 2}, {"Gunship", 2}, {"Corvette", 1}, {"Frigate", 1}};
        static const Recipe smuggler{{"Courier", 3}, {"Interceptor", 1}, {"Freighter", 1}};
        static const Recipe enforcer{{"Gunship", 2}, {"Corvette", 2}, {"Fighter", 2}, {"Frigate", 1}};
        switch (role) {
        case Role::Police: return police;
        case Role::Military: return military;
        case Role::Trader: return trader;
        case Role::Miner: return miner;
        case Role::Raider: return raider;
        case Role::Smuggler: return smuggler;
        default: return enforcer;
        }
    }

    float archetypePower(const char* archetype) {
        for (const auto& entry : Powers)
            if (!std::strcmp(entry.archetype, archetype)) return entry.power;
        throw std::invalid_argument("Unknown archetype.");
    }
}

float shipPower(std::uint8_t hull) { return archetypePower(hullInfo(hull).archetype); }

float fleetRating(const FleetShips& ships) {
    float rating = 0;
    for (const auto& ship : ships) rating += shipPower(ship.hull) * ship.health;
    return rating;
}

float fleetSpeedFactor(const FleetShips& ships) {
    if (ships.empty()) return 1.0f;
    float slowest = 2.0f;
    for (const auto& ship : ships) {
        const std::string archetype = hullInfo(ship.hull).archetype;
        const float pace = archetype == "Interceptor" ? 1.1f : archetype == "Gunship" ? 0.9f
            : archetype == "Corvette" ? 0.8f : archetype == "Miner" ? 0.75f : archetype == "Freighter" ? 0.7f
            : archetype == "Frigate" ? 0.65f : archetype == "Cruiser" ? 0.5f : 1.0f;
        slowest = std::min(slowest, pace);
    }
    return slowest / (1.0f + 0.05f * static_cast<float>(ships.size() - 1));
}

namespace {
    int homeBias(BaseType home, const char* archetype) {
        const auto is = [&](const char* name) { return !std::strcmp(archetype, name); };
        switch (home) {
        case BaseType::Hub: return is("Freighter") || is("Courier") || is("Miner") ? 3 : 1;
        case BaseType::Yard: return is("Freighter") ? 2 : is("Gunship") ? 2 : 1;
        case BaseType::Military: return is("Cruiser") ? 3 : is("Frigate") || is("Corvette") || is("Gunship") ? 2 : 1;
        case BaseType::Settlement: return is("Miner") || is("Fighter") || is("Interceptor") ? 2 : 1;
        default: return 1;
        }
    }
}

FleetShips composeFleet(FactionId faction, float budget, std::mt19937& random, BaseType home) {
    const auto hulls = hullsOfFaction(majorFaction(faction));
    if (hulls.empty()) throw std::invalid_argument("This faction has no ships.");
    const auto& recipe = recipeOf(factionRole(faction));
    FleetShips ships;
    float left = budget;
    for (;;) {
        // Only archetypes that still fit the budget can be drawn; a fleet is never empty.
        std::vector<std::pair<std::uint8_t, int>> options;
        int total = 0;
        for (const bool fitOnly : {true, false}) {
            for (const auto& pick : recipe)
                for (const auto hull : hulls)
                    if (!std::strcmp(hullInfo(hull).archetype, pick.archetype) && (!fitOnly || shipPower(hull) <= left)) {
                        const int weight = pick.weight * homeBias(home, pick.archetype);
                        options.push_back({hull, weight});
                        total += weight;
                    }
            if (!options.empty() || !ships.empty()) break;
        }
        if (options.empty()) break;
        int roll = static_cast<int>(random() % static_cast<unsigned>(total));
        for (const auto& option : options) {
            if ((roll -= option.second) >= 0) continue;
            FleetShip ship;
            ship.hull = option.first;
            ship.loadout = static_cast<std::uint8_t>(random() % loadouts(option.first).size());
            ships.push_back(ship);
            left -= shipPower(option.first);
            break;
        }
        if (left <= 0) break;
    }
    std::stable_sort(ships.begin(), ships.end(),
        [](const FleetShip& a, const FleetShip& b) { return shipPower(a.hull) > shipPower(b.hull); });
    return ships;
}

}
