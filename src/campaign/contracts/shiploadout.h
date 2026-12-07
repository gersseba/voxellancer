#pragma once

#include <cstdint>
#include <vector>

#include "protocol/serverprotocol.h"

// The player's ship configuration as data. The server keeps it between sorties, the shop
// validates and changes it, and it initialises the ship when a combat scene starts.
struct ShipLoadout {
    std::vector<voxellancer::protocol::ContractMount> mounts;
    std::uint8_t shieldBuild = 0;
    std::uint8_t damageUpgrades = 0, shieldUpgrades = 0, energyUpgrades = 0;
};
