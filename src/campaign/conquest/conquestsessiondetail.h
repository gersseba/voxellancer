#pragma once

#include <vector>

#include "conquesteconomy.h"
#include "conquestworld.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

// What the parts of ConquestSession (spread over the conquestsession*.cpp files) share.
inline FleetShips fleetOf(const std::vector<OwnedShip>& ships) {
    FleetShips result;
    for (const auto& ship : ships) result.push_back({ship.hull, 0, ship.condition});
    return result;
}

// Whose goods a base sells: a base the player took keeps the stock of its former owner.
inline FactionId ruler(const Node& node) { return node.owner == PlayerFaction ? node.formerOwner : node.owner; }

inline bool convoyRole(FactionId faction) {
    const auto role = factionRole(faction);
    return role == Role::Trader || role == Role::Miner || role == Role::Smuggler;
}

inline bool criminal(FactionId faction) {
    const auto* info = factionInfo(majorFaction(faction));
    return info && info->alignment == Alignment::Evil;
}

// Renown for a job done: hauling a little, fighting more.
constexpr float HaulRenown = 2.0f, FightRenown = 5.0f;

// Survivors of a lost fight who can wait at a bar to be hired.
constexpr unsigned MaxRescued = 8;

// The name of a piece of gear as the loot and shop lists show it.
inline std::string itemLabel(std::uint8_t kind, std::uint8_t id, unsigned mk) {
    static const char* numerals[]{"I", "II", "III", "IV", "V", "VI"};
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
