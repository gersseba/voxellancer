#include "shieldcatalog.h"

#include <cmath>
#include <stdexcept>
#include <vector>
#include "campaign/conquest/conquestdata.h"

namespace {
    // The variants of data/equipment/shield.ini, read at the first use.
    const std::vector<CatalogShield>& variants() {
        static const std::vector<CatalogShield> loaded = [] {
            std::vector<CatalogShield> list;
            for (const auto& section : conquest::readIniPath("data/equipment/shield.ini")) {
                if (section.name != "variant") continue;
                const auto id = static_cast<std::uint8_t>(list.size());
                const float price = section.number_of("price");
                const float capacity = section.number_of("capacity"), regeneration = section.number_of("regeneration");
                const float delay = section.number_of("delay");
                if (price < 0 || (id != 0 && price == 0) || !std::isfinite(capacity) || capacity <= 0 ||
                    !std::isfinite(regeneration) || regeneration <= 0 || !std::isfinite(delay) || delay < 0)
                    throw std::invalid_argument("Invalid shield variant: " + section.text("key"));
                list.push_back({id, section.text("key"), section.text("name"), section.text("role"),
                    static_cast<std::uint32_t>(price), capacity, regeneration, delay});
            }
            if (list.size() != static_cast<std::size_t>(ShieldCatalogSize) + 1)
                throw std::invalid_argument("data/equipment/shield.ini must define the shield variants of the game.");
            return list;
        }();
        return loaded;
    }
}

std::uint8_t catalogShieldId(const std::string& key) {
    for (const auto& variant : variants())
        if (variant.key == key) return variant.id;
    throw std::invalid_argument("Unknown shield catalog key: " + key);
}

std::string catalogShieldKey(std::uint8_t id) {
    if (id >= variants().size()) throw std::invalid_argument("Unknown shield catalog ID.");
    return variants()[id].key;
}

CatalogShield catalogShield(std::uint8_t id) {
    if (id >= variants().size()) throw std::invalid_argument("Unknown shield catalog ID.");
    return variants()[id];
}
