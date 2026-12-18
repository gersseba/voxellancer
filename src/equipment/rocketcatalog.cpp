#include "rocketcatalog.h"

#include <algorithm>

#include "gear.h"

namespace rockets {

namespace {
    constexpr std::uint32_t LauncherBasePrice = 150;

    // Warhead damage is hull damage in voxel HP (a voxel has 50, a Pulse Laser shot 25) that the
    // splash walk gives each voxel within one cell of the impact and that falls off to 0 one cell beyond the blast radius. A rocket costs about 3 % (Mk I) to 12 %
    // (Mk IV) of the launcher per 250 damage, like Freelancer's ammunition, so the heavier the
    // warhead the more each point of damage costs.
    const Type Defaults[TypeCount]{
        //  key         name              tier dmg    range speed turn  cone size cd    price proj           found
        {"dart",       "DART",           1,  970.0f,  600, 180, 1.0f, 30, 1, 1.2f,    6, "hornet",     false, 1.0f},
        {"barrage",    "BARRAGE ROCKET", 1,  110.0f,  500, 300, 0.0f,  0, 1, 0.2f,    2, "rocket_barrage", false, 0.5f},
        {"stinger",    "STINGER",        2,  730.0f,  450, 200, 3.0f, 60, 1, 0.6f,    5, "rocket_stinger", false, 1.0f},
        {"seeker",     "SEEKER",         3,  6200.0f, 1400, 220, 0.5f, 15, 2, 3.0f,   30, "rocket_seeker", false, 2.0f},
        {"hydra",      "HYDRA",          3,  10700.0f,  900, 160, 0.8f, 25, 2, 2.5f,   50, "hydra",      false, 3.0f},
        {"torpedo",    "TORPEDO",        4, 65000.0f, 1000, 140, 0.7f, 10, 4, 5.0f,  250, "moxtar",     false, 4.0f},
    };
    Type Types[TypeCount]{Defaults[0], Defaults[1], Defaults[2], Defaults[3], Defaults[4], Defaults[5]};
}

const Type& type(std::uint8_t id) { return Types[std::min<std::uint8_t>(id, TypeCount - 1)]; }

const Type& defaults(std::uint8_t id) { return Defaults[std::min<std::uint8_t>(id, TypeCount - 1)]; }

void tune(std::uint8_t id, const Type& rocket) { if (id < TypeCount) Types[id] = rocket; }

void resetTuning() { std::copy(std::begin(Defaults), std::end(Defaults), std::begin(Types)); }

std::uint8_t idOf(const std::string& key) {
    for (std::uint8_t i = 0; i < TypeCount; ++i) if (key == Types[i].key) return i;
    return TypeCount;
}

float cooldownScale(unsigned launcherMk) {
    static const float scale[]{1.0f, 0.92f, 0.85f, 0.78f, 0.70f, 0.64f};
    return scale[gear::clampMk(launcherMk) - 1];
}

float capacityBonus(unsigned launcherMk) { return 0.1f * (gear::clampMk(launcherMk) - 1); }

std::uint32_t launcherPrice(unsigned mk) { return gear::price(LauncherBasePrice, mk); }

unsigned capacity(const std::string& archetype, unsigned launcherMk) {
    unsigned base = 4;
    if (archetype == "Fighter") base = 8;
    else if (archetype == "HeavyFighter") base = 12;
    else if (archetype == "Bomber") base = 30;
    else if (archetype == "Gunship") base = 16;
    else if (archetype == "Corvette") base = 24;
    else if (archetype == "Battleship") base = 60;
    return static_cast<unsigned>(base * (1.0f + capacityBonus(launcherMk)) + 0.5f);
}

}
