#include "conquestbiome.h"

#include <string>

#include "conquesteconomy.h"

namespace conquest {

const char* biomeName(BiomeType type) {
    switch (type) {
    case BiomeType::Nebula: return "NEBULA";
    case BiomeType::AsteroidField: return "ASTEROID FIELD";
    case BiomeType::DebrisField: return "DEBRIS FIELD";
    case BiomeType::Trojan: return "TROJAN CLUSTER";
    case BiomeType::Ring: return "PLANETARY RING";
    case BiomeType::IonStorm: return "ION STORM";
    case BiomeType::Corona: return "SOLAR CORONA";
    case BiomeType::Anomaly: return "MAGNETIC ANOMALY";
    case BiomeType::GravityWell: return "GRAVITY WELL";
    default: return "OPEN SPACE";
    }
}

namespace {
    const char* const Keys[BiomeTypeCount]{"open_space", "nebula", "asteroid_field", "debris_field", "trojan", "ring", "ion_storm",
        "corona", "anomaly", "gravity_well"};
}

const char* biomeKey(BiomeType type) { return Keys[static_cast<std::uint8_t>(type)]; }

std::optional<BiomeType> biomeByKey(const std::string& key) {
    for (std::uint8_t i = 0; i < BiomeTypeCount; ++i)
        if (key == Keys[i]) return static_cast<BiomeType>(i);
    return std::nullopt;
}

namespace {
    bool large(const char* archetype) {
        const std::string kind = archetype;
        return kind == "Battleship" || kind == "Freighter" || kind == "Corvette";
    }
}

bool largeShips(const FleetShips& ships) {
    for (const auto& ship : ships)
        if (large(hullInfo(ship.hull).archetype)) return true;
    return false;
}

bool smallShips(const FleetShips& ships) {
    for (const auto& ship : ships)
        if (!large(hullInfo(ship.hull).archetype)) return true;
    return false;
}

BiomeEffect biomeEffect(BiomeType type, const FleetShips& ships) {
    BiomeEffect effect;
    switch (type) {
    case BiomeType::Nebula:
        effect.concealment = 0.4f;
        break;
    case BiomeType::AsteroidField:
        if (largeShips(ships)) effect.speed = 0.6f;
        effect.concealment = 0.8f;
        break;
    case BiomeType::DebrisField:
        if (smallShips(ships)) effect.damage = 0.004f;
        break;
    case BiomeType::Trojan:
        if (largeShips(ships)) effect.speed = 0.85f;
        break;
    case BiomeType::Ring:
        if (largeShips(ships)) effect.speed = 0.8f;
        break;
    case BiomeType::IonStorm:
        effect.speed = 0.85f;
        effect.concealment = 0.7f;
        effect.blocksDocking = true;
        break;
    case BiomeType::Corona:
        effect.damage = 0.002f;
        break;
    case BiomeType::Anomaly:
        effect.concealment = 0.5f;
        break;
    case BiomeType::GravityWell:
        effect.speed = 0.7f;
        break;
    default:
        break;
    }
    return effect;
}

}
