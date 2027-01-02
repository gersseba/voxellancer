#include "conquestbattle.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "conquesteconomy.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    constexpr unsigned MaxRounds = 14;
    constexpr float BreakBelow = 0.35f;     // a fleet below this share of its starting rating falls back
    constexpr float RoundDamage = 12.0f;    // damage of one gun of power 1 per round
    constexpr float ShieldRecharge = 0.25f; // share of the shield restored between rounds
    constexpr float TransportDraw = 0.3f;   // how little transports attract fire

    // Rough combat values by catalog key: the resolver must work without the equipment
    // properties being loaded, so they are not read from data/equipment.
    float gunPower(const std::string& key) {
        if (key == "pulselasermk2") return 1.3f;
        if (key == "heavyautocannon") return 1.4f;
        if (key == "kineticrailgun") return 1.8f;
        if (key == "plasmamortar") return 1.5f;
        if (key == "scattercannon") return 1.1f;
        if (key == "disruptor") return 1.2f;
        if (key == "barrage") return 1.15f;
        return 1.0f;
    }

    // What a mod is worth to a gun over a whole fight, roughly.
    float modAttack(std::uint8_t mod) {
        switch (static_cast<gear::Mod>(mod)) {
        case gear::Mod::Overcharge: return 1.5f;
        case gear::Mod::Redline: return 1.8f;
        case gear::Mod::ColdStart: return 1.1f;
        case gear::Mod::HollowPoint: case gear::Mod::BreakerRound: return 1.05f;
        case gear::Mod::HairTrigger: return 1.25f;
        case gear::Mod::FieldShunt: case gear::Mod::Painter: case gear::Mod::Corrosive: return 1.15f;
        case gear::Mod::LongBurn: case gear::Mod::FlashBurn: return 1.05f;
        default: return 1.0f;
        }
    }

    float hullPoints(const std::string& archetype) {
        static const std::pair<const char*, float> table[]{
            {"Fighter", 100.0f}, {"HeavyFighter", 250.0f}, {"Bomber", 220.0f}, {"Gunship", 450.0f}, {"Corvette", 900.0f},
            {"Battleship", 2800.0f}, {"Courier", 120.0f}, {"Freighter", 400.0f}, {"Miner", 300.0f}};
        for (const auto& entry : table)
            if (archetype == entry.first) return entry.second;
        return 100;
    }

    bool transport(const std::string& archetype) {
        return archetype == "Courier" || archetype == "Freighter" || archetype == "Miner";
    }

    std::vector<Combatant> assemble(const BattleSide& side) {
        std::vector<Combatant> result;
        // A tactician anywhere in the fleet sharpens every gun a little.
        float tactics = 1.0f;
        for (const auto& unit : side) if (crewOf(unit.fit).tactician) tactics = 1.06f;
        for (std::size_t i = 0; i < side.size(); ++i) {
            const auto& fit = side[i].fit;
            const auto& info = hullInfo(fit.hull);
            float guns = 0;
            for (std::size_t w = 0; w < fit.weapons.size(); ++w)
                if (fit.weapons[w]) {
                    const Gear g = fit.weaponGearAt(w);
                    guns += gunPower(catalogWeaponKey(fit.weapons[w])) * gear::gunDamage(g.mk) * modAttack(g.mod);
                }
            const auto& tier = energyTier(fit.energy);
            const float reactor = partPower(fit, gear::ModSlot::Reactor);
            // A weak reactor limits the guns.
            const auto crew = crewOf(fit);
            const float supply = powerRatio(fit) * (tier.capacity + tier.regeneration) * 0.5f * (0.5f + 0.5f * reactor) *
                crew.energy;
            Combatant c{i, shipPower(fit.hull), guns * RoundDamage * supply * crew.gunnery * tactics,
                transport(info.archetype) ? TransportDraw : 1.0f, 0,
                hullPoints(info.archetype) * (1.0f + 0.15f * static_cast<float>(info.variant - 1)), 0,
                hullInfo(fit.hull).shield * catalogShield(fit.shield).capacity * partPower(fit, gear::ModSlot::Shield) *
                    gear::shieldModifier(static_cast<gear::Mod>(fit.shieldGear.mod)).capacity};
            c.hull = c.maxHull * std::max(side[i].health, 0.01f);
            c.shield = c.maxShield;
            c.recharge = crew.shield;
            result.push_back(c);
        }
        return result;
    }

    float rating(const std::vector<Combatant>& side) {
        float total = 0;
        for (const auto& c : side) if (c.alive()) total += c.power * c.hull / c.maxHull;
        return total;
    }

    // Every living ship of `from` shoots at a random living enemy, drawn by its draw weight.
    void fire(const std::vector<Combatant>& from, std::vector<Combatant>& at, std::mt19937& random, float scale = 1.0f) {
        float total = 0;
        for (const auto& c : at) if (c.alive()) total += c.draw;
        if (total <= 0) return;
        for (const auto& shooter : from) {
            if (!shooter.alive()) continue;
            float roll = std::uniform_real_distribution<float>(0, total)(random);
            Combatant* target = nullptr;
            for (auto& c : at) {
                if (!c.alive()) continue;
                target = &c;
                if ((roll -= c.draw) < 0) break;
            }
            target->incoming += shooter.attack * scale * std::uniform_real_distribution<float>(0.7f, 1.3f)(random);
        }
    }

    void apply(std::vector<Combatant>& side) {
        for (auto& c : side) {
            const float soaked = std::min(c.shield, c.incoming);
            c.shield -= soaked;
            c.hull -= c.incoming - soaked;
            c.incoming = 0;
        }
    }

    void recharge(std::vector<Combatant>& side, float scale = 1.0f) {
        for (auto& c : side) if (c.alive()) c.shield = std::min(c.maxShield, c.shield + c.maxShield * ShieldRecharge * scale * c.recharge);
    }

    std::vector<float> healthOf(const std::vector<Combatant>& side) {
        std::vector<float> result;
        for (const auto& c : side) result.push_back(c.alive() ? std::clamp(c.hull / c.maxHull, 0.05f, 1.0f) : 0.0f);
        return result;
    }
}

std::size_t LiveBattle::add(bool first, const BattleSide& ships) {
    auto& side = m_side[first ? 0 : 1];
    const auto begin = side.size();
    for (auto combatant : assemble(ships)) {
        combatant.index += begin;
        side.push_back(combatant);
    }
    return begin;
}

void LiveBattle::step(std::mt19937& random) {
    fire(m_side[0], m_side[1], random, TickShare);
    fire(m_side[1], m_side[0], random, TickShare);
    apply(m_side[0]);
    apply(m_side[1]);
    recharge(m_side[0], TickShare);
    recharge(m_side[1], TickShare);
    m_elapsed += TickSeconds;
}

std::size_t LiveBattle::alive(bool first) const {
    const auto& side = m_side[first ? 0 : 1];
    return static_cast<std::size_t>(std::count_if(side.begin(), side.end(), [](const Combatant& c) { return c.alive(); }));
}

void LiveBattle::kill(bool first, std::size_t begin, std::size_t count) {
    auto& side = m_side[first ? 0 : 1];
    for (std::size_t i = begin; i < begin + count && i < side.size(); ++i) side[i].hull = 0;
}

bool LiveBattle::over() const { return !alive(true) || !alive(false); }

// Neither side has a gun left that can reach anybody, so the fight can only end by timing out.
bool LiveBattle::stalemate() const {
    for (const auto& side : m_side)
        for (const auto& c : side) if (c.alive() && c.attack > 0) return false;
    return true;
}

std::vector<float> LiveBattle::health(bool first, std::size_t begin, std::size_t count) const {
    const auto& side = m_side[first ? 0 : 1];
    std::vector<Combatant> slice;
    for (std::size_t i = begin; i < begin + count && i < side.size(); ++i) slice.push_back(side[i]);
    return healthOf(slice);
}

float LiveBattle::rating(bool first) const { return conquest::rating(m_side[first ? 0 : 1]); }

BattleSide battleSide(const std::vector<OwnedShip>& fits, const FleetShips& ships) {
    BattleSide side;
    for (std::size_t i = 0; i < ships.size(); ++i)
        side.push_back({i < fits.size() ? fits[i] : newShip(ships[i].hull, ships[i].loadout), ships[i].health});
    return side;
}

BattleSide battleSide(const FleetShips& ships) {
    BattleSide side;
    for (const auto& ship : ships) side.push_back({crewedShip(ship, static_cast<std::uint32_t>(side.size())), ship.health});
    return side;
}

FleetShips survivors(const FleetShips& before, const std::vector<float>& health) {
    FleetShips result;
    for (std::size_t i = 0; i < before.size() && i < health.size(); ++i) {
        if (health[i] <= 0) continue;
        result.push_back(before[i]);
        result.back().health = health[i];
    }
    return result;
}

BattleReport resolveBattle(const BattleSide& first, const BattleSide& second, std::mt19937& random) {
    auto a = assemble(first);
    auto b = assemble(second);
    const float startA = std::max(rating(a), 1e-3f), startB = std::max(rating(b), 1e-3f);
    BattleReport report;
    bool brokenA = false, brokenB = false;
    while (report.rounds < MaxRounds && !brokenA && !brokenB) {
        fire(a, b, random);
        fire(b, a, random);
        apply(a);
        apply(b);
        recharge(a);
        recharge(b);
        ++report.rounds;
        brokenA = rating(a) < startA * BreakBelow;
        brokenB = rating(b) < startB * BreakBelow;
    }
    const float shareA = rating(a) / startA, shareB = rating(b) / startB;
    // Whoever is broken loses; if both or neither are, the better preserved fleet wins.
    const bool firstWins = brokenA != brokenB ? brokenB : shareA >= shareB;
    report.winner = firstWins ? BattleReport::Winner::First : BattleReport::Winner::Second;
    report.first = healthOf(a);
    report.second = healthOf(b);
    const auto lost = [](const std::vector<float>& health) {
        return static_cast<unsigned>(std::count(health.begin(), health.end(), 0.0f));
    };
    report.firstLost = lost(report.first);
    report.secondLost = lost(report.second);
    report.firstRetreated = !firstWins && report.firstLost < report.first.size();
    report.secondRetreated = firstWins && report.secondLost < report.second.size();
    return report;
}

float winChance(const BattleSide& first, const BattleSide& second, unsigned samples) {
    std::mt19937 random(0x5eed);
    unsigned wins = 0;
    for (unsigned i = 0; i < samples; ++i)
        wins += resolveBattle(first, second, random).winner == BattleReport::Winner::First;
    return samples ? static_cast<float>(wins) / static_cast<float>(samples) : 0.0f;
}

}
