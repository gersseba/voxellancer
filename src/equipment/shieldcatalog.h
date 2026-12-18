#pragma once

#include <cstdint>
#include <string>

struct CatalogShield {
    std::uint8_t id;
    std::string key, name, role;
    std::uint32_t price;
    // Factors on the per-voxel base of data/equipment/shield.ini, and the recharge delay in seconds.
    float capacity, regeneration, rechargeDelay;
};

constexpr std::uint8_t ShieldCatalogSize = 3;
CatalogShield catalogShield(std::uint8_t id);
std::uint8_t catalogShieldId(const std::string& key);
// The key of a catalog shield, the item file of data/equipment/shields that carries it.
std::string catalogShieldKey(std::uint8_t id);
