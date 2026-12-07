#include "conquesteconomy.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    constexpr GoodInfo Goods[GoodCount]{
        {"ORE", 20}, {"FUEL", 35}, {"FOOD", 25}, {"ELECTRONICS", 90}, {"MEDICINE", 120}};
    constexpr HullInfo Hulls[HullCount]{
        {"contractship", "MOX FIGHTER", 0, 8, 5},
        {"contractinterceptor", "F302 INTERCEPTOR", 700, 6, 4},
        {"contractraider", "RAIDER", 1500, 12, 3},
        {"contractgunner", "GUNNER", 2200, 16, 3},
        {"contractcruiser", "BC304 CRUISER", 8000, 60, 10}};
    // Fitted at purchase: every hull starts with its cheapest gun and shield.
    constexpr const char* StarterWeapon = "pulselaser";
}

const GoodInfo& goodInfo(Good good) { return Goods[static_cast<std::size_t>(good)]; }

const HullInfo& hullInfo(std::uint8_t hull) {
    if (hull >= HullCount) throw std::out_of_range("Unknown hull.");
    return Hulls[hull];
}

namespace {
    // 1.6x at an empty store down to 0.4x at a full one.
    float factor(float stock) {
        return 1.6f - 1.2f * std::clamp(stock, 0.0f, Market::MaxStock) / Market::MaxStock;
    }
}

std::uint32_t Market::buyPrice(Good good) const {
    const auto i = static_cast<std::size_t>(good);
    return static_cast<std::uint32_t>(std::lround(Goods[i].basePrice * factor(stock[i])));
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

void Market::relax() {
    for (std::size_t i = 0; i < GoodCount; ++i) stock[i] += (target[i] - stock[i]) * 0.05f;
}

OwnedShip newShip(std::uint8_t hull) {
    OwnedShip ship;
    ship.hull = hull;
    ship.weapons.assign(hullInfo(hull).hardpoints, catalogWeaponId(StarterWeapon));
    return ship;
}

std::uint32_t shipValue(const OwnedShip& ship) {
    std::uint32_t value = hullInfo(ship.hull).price + catalogShield(ship.shield).price;
    for (const auto weapon : ship.weapons)
        if (weapon) value += catalogWeapon(weapon).price;
    return value;
}

}
