#include "rocketcatalog.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

#include "gear.h"
#include "property/property.h"

namespace rockets {

namespace {
    constexpr std::uint32_t LauncherBasePrice = 150;

    // The position is the rocket's id, which savegames and the protocol store: only append.
    const std::array<std::string, TypeCount> Keys{{
        "dart", "barrage", "stinger", "seeker", "hydra", "torpedo"
    }};

    Type load(const std::string& key) {
        Type t;
        t.key = key;
        t.projectile = "rocket_" + key;
        const std::string& root = t.projectile;
        const int tier = Property<int>(root + ".launcher.tier"), size = Property<int>(root + ".launcher.size");
        const int price = Property<int>(root + ".shop.price");
        t.name = Property<std::string>(root + ".shop.name").get();
        t.damage = Property<float>(root + ".impact.damage");
        t.blast = Property<float>(root + ".impact.radius");
        t.range = Property<float>(root + ".impact.range");
        t.speed = Property<float>(root + ".general.speed");
        t.cooldown = Property<float>(root + ".general.cooldownTime");
        t.turnRate = Property<float>(root + ".homing.turnRate", 0);
        t.seekerCone = Property<float>(root + ".homing.seekerCone", 0);
        t.foundOnly = Property<bool>(root + ".shop.foundOnly", false);
        for (float value : {t.damage, t.range, t.speed, t.cooldown})
            if (!std::isfinite(value) || value <= 0) throw std::invalid_argument("Invalid rocket profile: " + key);
        for (float value : {t.blast, t.turnRate, t.seekerCone})
            if (!std::isfinite(value) || value < 0) throw std::invalid_argument("Invalid rocket profile: " + key);
        if (tier < 1 || tier > MaxTier || size < 1 || size > 255 || price <= 0)
            throw std::invalid_argument("Invalid rocket launcher or shop values: " + key);
        t.tier = static_cast<std::uint8_t>(tier);
        t.size = static_cast<std::uint8_t>(size);
        t.price = static_cast<std::uint32_t>(price);
        return t;
    }

    struct Catalog {
        std::array<Type, TypeCount> authored, live;
        Catalog() {
            for (std::size_t i = 0; i < Keys.size(); ++i) authored[i] = load(Keys[i]);
            live = authored;
        }
    };

    // Read from the projectile INIs on first use, which must come after they were loaded.
    Catalog& catalog() {
        static Catalog instance;
        return instance;
    }
}

const Type& type(std::uint8_t id) { return catalog().live[std::min<std::uint8_t>(id, TypeCount - 1)]; }

const Type& defaults(std::uint8_t id) { return catalog().authored[std::min<std::uint8_t>(id, TypeCount - 1)]; }

void tune(std::uint8_t id, const Type& rocket) { if (id < TypeCount) catalog().live[id] = rocket; }

void resetTuning() { catalog().live = catalog().authored; }

std::uint8_t idOf(const std::string& key) {
    return static_cast<std::uint8_t>(std::find(Keys.begin(), Keys.end(), key) - Keys.begin());
}

float cooldownScale(unsigned launcherMk) {
    static const float scale[]{1.0f, 0.92f, 0.85f, 0.78f, 0.70f};
    return scale[gear::clampMk(launcherMk) - 1];
}

float capacityBonus(unsigned launcherMk) { return 0.1f * (gear::clampMk(launcherMk) - 1); }

std::uint32_t launcherPrice(unsigned mk) { return gear::price(LauncherBasePrice, mk); }

unsigned capacity(const std::string& archetype, unsigned launcherMk) {
    unsigned base = 4;
    if (archetype == "Fighter" || archetype == "Interceptor") base = 8;
    else if (archetype == "Gunship" || archetype == "Corvette") base = 16;
    else if (archetype == "Frigate") base = 30;
    else if (archetype == "Cruiser") base = 60;
    return static_cast<unsigned>(base * (1.0f + capacityBonus(launcherMk)) + 0.5f);
}

}
