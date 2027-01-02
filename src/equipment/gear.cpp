#include "gear.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace gear {

namespace {
    constexpr std::array<ModInfo, ModCount> Mods{{
        {Mod::None, "none", "NO MOD", ModSlot::Weapon, "", "", 0},
        {Mod::Overcharge, "overcharge", "OVERCHARGE", ModSlot::Weapon,
            "2x damage, 1.5x energy cost", "only while the reactor is above 50%", 900},
        {Mod::Redline, "redline", "REDLINE", ModSlot::Weapon,
            "3.5x damage, 3x energy cost", "draining the reactor can break an energy core", 400},
        {Mod::ColdStart, "coldstart", "COLD START", ModSlot::Weapon,
            "+60% damage for 3 s after a pause", "-20% damage until the next pause of 8 s", 700},
        {Mod::HollowPoint, "hollowpoint", "HOLLOW POINT", ModSlot::Weapon,
            "+50% hull damage", "almost no damage to shields", 600},
        {Mod::BreakerRound, "breakerround", "BREAKER ROUND", ModSlot::Weapon,
            "+80% shield damage", "-40% hull damage", 600},
        {Mod::HairTrigger, "hairtrigger", "HAIR TRIGGER", ModSlot::Weapon,
            "+40% rate of fire", "+20% energy cost, wider spread", 500},
        {Mod::CapacitorBank, "capacitorbank", "CAPACITOR BANK", ModSlot::Reactor,
            "+50% capacity", "-25% regeneration", 800},
        {Mod::SurgeCore, "surgecore", "SURGE CORE", ModSlot::Reactor,
            "+60% regeneration", "every hit taken drains 3% of the reserve", 900},
        {Mod::GamblersCore, "gamblerscore", "GAMBLER'S CORE", ModSlot::Reactor,
            "+40% capacity and regeneration", "random 10 s blackouts in a fight", 500},
        {Mod::HardlightShield, "hardlight", "HARDLIGHT", ModSlot::Shield,
            "+30% capacity", "recharge delay doubled", 700},
        {Mod::SprintShield, "sprint", "SPRINT", ModSlot::Shield,
            "2x regeneration", "-30% capacity", 600}}};

    std::uint32_t mix(std::uint32_t x) {
        x ^= x >> 16; x *= 0x7feb352dU;
        x ^= x >> 15; x *= 0x846ca68bU;
        return x ^ (x >> 16);
    }
}

std::uint8_t clampMk(unsigned mk) { return static_cast<std::uint8_t>(std::clamp<unsigned>(mk, 1, MaxMk)); }

namespace {
    Curves& storedCurves() {
        static Curves value;
        return value;
    }

    float grow(float factor, unsigned mk) { return std::pow(factor, static_cast<float>(clampMk(mk) - 1)); }
}

const Curves& curves() { return storedCurves(); }

void setCurves(const Curves& curves) { storedCurves() = curves; }

float shieldPower(unsigned mk) { return grow(curves().shieldGrowth, mk); }

float reactorPower(unsigned mk) { return grow(curves().energyGrowth, mk); }

float thrusterPower(unsigned mk) { return grow(curves().thruster, mk); }

std::uint32_t priceForVoxels(std::uint32_t base, unsigned mk, unsigned voxels) {
    return static_cast<std::uint32_t>(std::lround(static_cast<double>(price(base, mk)) * voxels * curves().voxelPrice));
}

float tierSize(unsigned mk) { return 1.0f + 0.08f * (clampMk(mk) - 1); }
float tierGlow(unsigned mk) { return 1.0f + 0.16f * (clampMk(mk) - 1); }
float gunDamage(unsigned mk) { return grow(curves().gunDamage, mk); }

float gunEnergy(unsigned mk) { return grow(curves().gunEnergy, mk); }

float rocketDamage(unsigned mk) { return grow(curves().rocketDamage, mk); }

float rocketRange(unsigned mk) { return grow(curves().rocketRange, mk); }

float rocketHoming(unsigned mk) { return grow(curves().rocketHoming, mk); }

float rocketCost(unsigned mk) { return grow(curves().rocketCost, mk); }

std::uint32_t price(std::uint32_t base, unsigned mk) {
    const double raw = base * std::pow(static_cast<double>(curves().price), clampMk(mk) - 1);
    return static_cast<std::uint32_t>(std::lround(raw / 5.0) * 5);
}

unsigned modTier(Mod mod) {
    switch (mod) {
    case Mod::Redline: case Mod::GamblersCore: return 3;
    case Mod::Overcharge: case Mod::HairTrigger: case Mod::SurgeCore: case Mod::HardlightShield: return 2;
    default: return 1;
    }
}

unsigned modMinMk(Mod mod) { return mod == Mod::None ? 1 : modTier(mod) >= 3 ? 5 : 3; }

unsigned modWeight(unsigned tier) { return tier >= 3 ? 5 : tier == 2 ? 25 : 100; }

const ModInfo& modInfo(Mod mod) {
    const auto index = static_cast<std::size_t>(mod);
    return Mods[index < Mods.size() ? index : 0];
}

bool validMod(unsigned mod) { return mod < Mods.size(); }

ShotModifier shotModifier(Mod mod, const ShotState& state) {
    ShotModifier m;
    switch (mod) {
    case Mod::Overcharge:
        if (state.energyFraction > 0.5f) { m.damage = 2.0f; m.energy = 1.5f; }
        break;
    case Mod::Redline: m.damage = 3.5f; m.energy = 3.0f; break;
    case Mod::ColdStart: {
        const bool fresh = state.burstSeconds < 0 || state.secondsSinceShot >= ColdStartIdle;
        m.damage = fresh || state.burstSeconds < ColdStartBurst ? 1.6f : 0.8f;
        break;
    }
    case Mod::HollowPoint: m.hull = 1.5f; m.shield = 0.1f; break;
    case Mod::BreakerRound: m.shield = 1.8f; m.hull = 0.6f; break;
    case Mod::HairTrigger: m.cooldown = 1.0f / 1.4f; m.energy = 1.2f; m.scatter = 3.0f; break;
    default: break;
    }
    return m;
}

ReactorModifier reactorModifier(Mod mod) {
    ReactorModifier m;
    switch (mod) {
    case Mod::CapacitorBank: m.capacity = 1.5f; m.regeneration = 0.75f; break;
    case Mod::SurgeCore: m.regeneration = 1.6f; m.hitDrain = 0.03f; break;
    case Mod::GamblersCore:
        m.capacity = 1.4f; m.regeneration = 1.4f;
        m.blackoutChancePerSecond = 0.012f; m.blackoutSeconds = 10.0f;  // about one per 80 s of fighting
        break;
    default: break;
    }
    return m;
}

ShieldModifier shieldModifier(Mod mod) {
    ShieldModifier m;
    switch (mod) {
    case Mod::HardlightShield: m.capacity = 1.3f; m.delay = 2.0f; break;
    case Mod::SprintShield: m.regeneration = 2.0f; m.capacity = 0.7f; break;
    default: break;
    }
    return m;
}

float roll(std::uint32_t seed) {
    return static_cast<float>(mix(seed) >> 8) / static_cast<float>(1u << 24);
}

}
