#include "shieldcatalog.h"

#include <array>
#include <cmath>
#include <stdexcept>
#include "property/property.h"

namespace {
    const std::array<std::string, 4>& shieldKeys() {
        static const std::array<std::string, 4> keys{{
            "thinshield", "thinshieldmk2", "bulwarkshield", "fluxshield"}};
        return keys;
    }
}

std::uint8_t catalogShieldId(const std::string& key) {
    const auto& keys = shieldKeys();
    for (std::uint8_t i = 0; i < keys.size(); ++i)
        if (keys[i] == key) return i;
    throw std::invalid_argument("Unknown shield catalog key: " + key);
}

std::string catalogShieldKey(std::uint8_t id) {
    if (id >= shieldKeys().size()) throw std::invalid_argument("Unknown shield catalog ID.");
    return shieldKeys()[id];
}

CatalogShield catalogShield(std::uint8_t id) {
    const auto& keys = shieldKeys();
    if (id >= keys.size()) throw std::invalid_argument("Unknown shield catalog ID.");
    const auto& key = keys[id];
    const int price = Property<int>(key + ".shop.price");
    const float capacity = Property<float>(key + ".general.hp");
    const float regeneration = Property<float>(key + ".general.regeneration");
    const float delay = Property<float>(key + ".general.rechargeDelay", 0);
    if (price < 0 || (id != 0 && price == 0) || !std::isfinite(capacity) ||
        capacity <= 0 || !std::isfinite(regeneration) || regeneration <= 0 ||
        !std::isfinite(delay) || delay < 0)
        throw std::invalid_argument("Invalid shield catalog profile: " + key);
    return {id,key,Property<std::string>(key + ".shop.name"),
        Property<std::string>(key + ".shop.role"),static_cast<std::uint32_t>(price),
        capacity,regeneration,delay};
}
