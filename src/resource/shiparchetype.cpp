#include "shiparchetype.h"

#include <algorithm>

const std::vector<std::string>& shiparchetype::all() {
    static const std::vector<std::string> archetypes = {
        "Fighter", "Interceptor", "Gunship", "Courier", "Corvette",
        "Freighter", "Miner", "Frigate", "Cruiser", "HeavyFighter", "Bomber", "Battleship"
    };
    return archetypes;
}

bool shiparchetype::valid(const std::string& archetype) {
    const auto& archetypes = all();
    return std::find(archetypes.begin(), archetypes.end(), archetype) != archetypes.end();
}
