#include "conquestbalance.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

#include <cmath>

#include "conquestbattle.h"
#include "conquestcrew.h"
#include "conquestsession.h"

namespace conquest {

namespace {
    constexpr float SampleSeconds = 30.0f;

    std::map<FactionId, unsigned> basesHeld(const ConquestWorld& world) {
        std::map<FactionId, unsigned> held;
        for (const auto& entry : world.nodes()) {
            const auto owner = majorFaction(entry.second.owner);
            if (owner && entry.second.kind != NodeKind::Sun) ++held[owner];
        }
        return held;
    }

    float meanStock(const ConquestWorld& world) {
        double sum = 0;
        unsigned count = 0;
        for (const auto& entry : world.nodes()) {
            if (!entry.second.trades) continue;
            for (std::size_t i = 0; i + 1 < GoodCount; ++i) { sum += entry.second.market.stock[i]; ++count; }
        }
        return count ? static_cast<float>(sum / count) : 0.0f;
    }

    void sampleEconomy(const ConquestWorld& world, BalanceReport& report, double& priceSum, double& priceCount,
        double& strained, double& blockaded, double& bases) {
        for (const auto& entry : world.nodes()) {
            const auto& node = entry.second;
            if (!node.trades) continue;
            ++bases;
            strained += node.pressure >= 0.5f;
            blockaded += node.blockaded;
            report.maxPressure = std::max(report.maxPressure, node.pressure);
            if (node.pressure < 0 || node.pressure > 1) ++report.rangeViolations;
            for (std::size_t i = 0; i < GoodCount; ++i) {
                const auto good = static_cast<Good>(i);
                const float stock = node.market.stock[i];
                if (stock < 0 || stock > Market::MaxStock) ++report.rangeViolations;
                if (good == Good::Contraband) continue;
                const float factor = node.market.priceFactor(good);
                if (factor < 0.5f || factor > 4.0f) ++report.rangeViolations;
                if (node.market.target[i] >= 55.0f && stock < ProductionFloor * node.market.target[i] - 1.0f) ++report.floorViolations;
                priceSum += factor;
                ++priceCount;
            }
        }
    }

    unsigned lowest(const ConquestWorld& world, float& treasury) {
        for (const auto major : majorFactions()) treasury = std::min(treasury, world.treasury(major));
        return static_cast<unsigned>(world.fleets().size());
    }
}

BalanceReport simulateConquest(std::uint32_t seed, float hours) {
    ConquestSession session(seed);
    auto& world = session.detachedWorld();
    BalanceReport report;
    report.seed = seed;
    report.basesStart = basesHeld(world);
    report.treasuryMin = MaxTreasury;
    report.fleetsMin = report.fleetsMax = static_cast<unsigned>(world.fleets().size());
    report.stockStart = meanStock(world);
    double priceSum = 0, priceCount = 0, strained = 0, blockaded = 0, bases = 0;
    for (float played = 0; played < hours * 3600.0f; played += SampleSeconds) {
        world.catchUp(SampleSeconds);
        const auto fleets = lowest(world, report.treasuryMin);
        report.fleetsMin = std::min(report.fleetsMin, fleets);
        report.fleetsMax = std::max(report.fleetsMax, fleets);
        sampleEconomy(world, report, priceSum, priceCount, strained, blockaded, bases);
        report.mostEngagements = std::max(report.mostEngagements, static_cast<unsigned>(world.engagements().size()));
        for (const auto& engagement : world.engagements()) report.longestEngagement = std::max(report.longestEngagement, engagement.battle.elapsed());
        report.mostOperations = std::max(report.mostOperations, static_cast<unsigned>(world.operations().size()));
        for (const auto& operation : world.operations()) report.longestOperation = std::max(report.longestOperation, operation.elapsed);
    }
    report.meanPrice = priceCount ? priceSum / priceCount : 1.0;
    report.strainedShare = bases ? strained / bases : 0.0;
    report.blockadedShare = bases ? blockaded / bases : 0.0;
    report.stockEnd = meanStock(world);
    report.economyNews = static_cast<unsigned>(world.economyNews().size());
    for (const auto& item : world.economyNews()) report.convoysLost += item.text.find("CONVOY") != std::string::npos;
    report.stats = world.stats();
    report.fleetsEnd = static_cast<unsigned>(world.fleets().size());
    report.basesEnd = basesHeld(world);
    for (const auto major : majorFactions()) report.treasuryEnd[major] = world.treasury(major);
    return report;
}

std::string formatBalance(const std::vector<BalanceReport>& reports, float hours) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << "Conquest balance: " << reports.size() << " seeds, " << hours << " game hours each (events per hour)\n";
    out << "seed  battles  raids strikes assaults captures  wars ceasef  lost built delayed  fleets(min/max/end)  treasury(min)  longest-op\n";
    Stats total;
    double treasury = 0, longest = 0;
    for (const auto& report : reports) {
        const auto& s = report.stats;
        const auto rate = [&](unsigned value) { return value / hours; };
        out << std::setw(4) << report.seed << std::setw(9) << rate(s.battles) << std::setw(7) << rate(s.raids)
            << std::setw(8) << rate(s.strikes) << std::setw(9) << rate(s.assaults) << std::setw(9) << rate(s.captures)
            << std::setw(6) << rate(s.wars) << std::setw(7) << rate(s.ceasefires) << std::setw(6) << rate(s.fleetsLost)
            << std::setw(6) << rate(s.fleetsBuilt) << std::setw(8) << rate(s.rebuildsDelayed) << "  "
            << std::setw(6) << report.fleetsMin << "/" << report.fleetsMax << "/" << report.fleetsEnd
            << std::setw(13) << report.treasuryMin << std::setw(12) << report.longestOperation << "s\n";
        total.battles += s.battles; total.raids += s.raids; total.strikes += s.strikes; total.assaults += s.assaults;
        total.captures += s.captures; total.wars += s.wars; total.ceasefires += s.ceasefires;
        total.fleetsLost += s.fleetsLost; total.fleetsBuilt += s.fleetsBuilt; total.rebuildsDelayed += s.rebuildsDelayed;
        treasury += report.treasuryMin;
        longest = std::max<double>(longest, report.longestOperation);
    }
    if (reports.empty()) return out.str();
    const auto n = static_cast<double>(reports.size()) * hours;
    out << " avg" << std::setw(9) << total.battles / n << std::setw(7) << total.raids / n << std::setw(8) << total.strikes / n
        << std::setw(9) << total.assaults / n << std::setw(9) << total.captures / n << std::setw(6) << total.wars / n
        << std::setw(7) << total.ceasefires / n << std::setw(6) << total.fleetsLost / n << std::setw(6) << total.fleetsBuilt / n
        << std::setw(8) << total.rebuildsDelayed / n << "\n";
    out << "Bases held at the end (start -> end, seed 1):";
    for (const auto major : majorFactions())
        out << "  " << factionName(major) << " " << reports.front().basesStart.at(major) << " -> " << reports.front().basesEnd.at(major);
    out << "\nTreasury at the end (seed 1):";
    for (const auto major : majorFactions()) out << "  " << factionName(major) << " " << reports.front().treasuryEnd.at(major);
    out << "\n";
    return out.str();
}

namespace {
    constexpr unsigned SwarmSize = 6;

    std::uint32_t incomeAt(unsigned hour) {
        return static_cast<std::uint32_t>(27000 - 21000 * std::exp(-static_cast<double>(hour) / 3.0));
    }

    std::uint32_t wagesPerHour(const std::vector<OwnedShip>& fleet) {
        std::uint32_t sum = 0;
        for (const auto& ship : fleet) {
            const auto need = crewRequired(hullInfo(ship.hull).archetype);
            for (std::size_t role = 0; role < CrewRoleCount; ++role)
                sum += need[role] * hourlyWage(static_cast<CrewRole>(role), hullInfo(ship.hull).archetype);
        }
        return sum;
    }

    // Buys the cheapest next step up for the ship: one more Mk for a part below the tier cap of its hull.
    // False when nothing is affordable or left.
    bool upgrade(OwnedShip& ship, std::uint32_t& credits) {
        ship.normalize();
        const unsigned weaponCap = maxMk(ship.hull, gear::ModSlot::Weapon), shieldCap = maxMk(ship.hull, gear::ModSlot::Shield),
            reactorCap = maxMk(ship.hull, gear::ModSlot::Reactor);
        struct Step { std::uint32_t cost; Gear* gear; unsigned kind; std::uint8_t id; };
        std::vector<Step> steps;
        for (std::size_t i = 0; i < ship.weapons.size(); ++i)
            if (ship.weapons[i] && ship.weaponGear[i].mk < weaponCap && whyNotWeapon(ship, i, ship.weapons[i], ship.weaponGear[i].mk + 1u, 0).empty())
                steps.push_back({weaponPriceOf(ship.weapons[i], ship.weaponGear[i].mk + 1u), &ship.weaponGear[i], 0, ship.weapons[i]});
        if (ship.shield && ship.shieldGear.mk < shieldCap)
            steps.push_back({shieldPriceOf(ship.shield, ship.shieldGear.mk + 1u, hullInfo(ship.hull).shieldVoxels), &ship.shieldGear, 1, ship.shield});
        if (ship.energyGear.mk < reactorCap)
            steps.push_back({reactorPriceOf(ship.energy, ship.energyGear.mk + 1u, hullInfo(ship.hull).energyVoxels), &ship.energyGear, 2, ship.energy});
        if (ship.thrusterGear.mk < maxMk(ship.hull, gear::ModSlot::Thruster))
            steps.push_back({thrusterPriceOf(ship.thruster, ship.thrusterGear.mk + 1u, hullInfo(ship.hull).engineVoxels), &ship.thrusterGear, 3, ship.thruster});
        if (steps.empty()) return false;
        const auto best = std::min_element(steps.begin(), steps.end(), [](const Step& a, const Step& b) { return a.cost < b.cost; });
        if (best->cost > credits) return false;
        credits -= best->cost;
        ++best->gear->mk;
        return true;
    }

    // Renown of a player who keeps fighting fleets of their own size.
    float renownAt(unsigned hour) { return 12.0f * hour + 3.0f * hour * hour; }

    float command(const std::vector<OwnedShip>& fleet) {
        float used = 0;
        for (const auto& ship : fleet) used += shipPower(ship.hull);
        return used;
    }

    // A ship with the captain who flies it.
    std::uint32_t crewedPrice(std::uint8_t hull) { return newShipPrice(hull) + signingFee(CrewRole::Captain); }

    std::vector<std::uint8_t> combatHullsByPrice() {
        std::vector<std::uint8_t> hulls;
        for (const auto hull : hullsOfFaction(faction::Federation)) {
            const std::string kind = hullInfo(hull).archetype;
            if (kind != "Courier" && kind != "Freighter" && kind != "Miner") hulls.push_back(hull);
        }
        std::sort(hulls.begin(), hulls.end(), [](std::uint8_t a, std::uint8_t b) { return newShipPrice(a) < newShipPrice(b); });
        return hulls;
    }
}

const char* policyName(SpendPolicy policy) {
    switch (policy) {
    case SpendPolicy::Swarm: return "SWARM";
    case SpendPolicy::Elite: return "ELITE";
    case SpendPolicy::Mixed: return "MIXED";
    default: return "STEADY";
    }
}

std::vector<ProgressionStep> simulateProgression(SpendPolicy policy, unsigned hours) {
    const auto hulls = combatHullsByPrice();
    std::vector<OwnedShip> fleet{newShip(hullByKey("swift"))};
    std::uint32_t credits = 0;
    unsigned debt = 0;
    std::vector<ProgressionStep> steps;
    for (unsigned hour = 1; hour <= hours; ++hour) {
        credits += incomeAt(hour);
        const float limit = commandLimitOf(commandRankOf(renownAt(hour)));
        const auto joins = [&] { return command(fleet) + shipPower(hulls.front()) <= limit && credits >= crewedPrice(hulls.front()); };
        const auto bill = wagesPerHour(fleet);
        if (credits >= bill) credits -= bill; else { credits = 0; ++debt; }
        // The next dearer hull than the flagship, as far as the player's command reaches.
        const auto nextHull = [&]() -> const std::uint8_t* {
            for (const auto& hull : hulls)
                if (newShipPrice(hull) > newShipPrice(fleet[0].hull) && shipPower(hull) <= limit) return &hull;
            return nullptr;
        };
        switch (policy) {
        case SpendPolicy::Swarm:
            while (joins()) {
                credits -= crewedPrice(hulls.front());
                fleet.push_back(newShip(hulls.front()));
            }
            break;
        case SpendPolicy::Elite:
            while (upgrade(fleet[0], credits)) {}
            if (const auto* hull = nextHull(); hull && credits >= newShipPrice(*hull)) {
                credits = credits - newShipPrice(*hull) + shipValue(fleet[0]) / 2;
                fleet[0] = newShip(*hull);
            }
            break;
        case SpendPolicy::Mixed:
            if (fleet.size() < SwarmSize && joins()) {
                credits -= crewedPrice(hulls.front());
                fleet.push_back(newShip(hulls.front()));
            }
            for (auto& ship : fleet) while (upgrade(ship, credits)) {}
            break;
        default:
            while (upgrade(fleet[0], credits)) {}
            break;
        }
        ProgressionStep step;
        step.hour = hour;
        step.ships = static_cast<unsigned>(fleet.size());
        step.wagesPerHour = wagesPerHour(fleet);
        step.debtHours = debt;
        step.netWorth = credits;
        for (const auto& ship : fleet) step.netWorth += shipValue(ship);
        std::mt19937 random(hour);
        BattleSide ours;
        for (const auto& ship : fleet) ours.push_back({ship, 1.0f});
        const auto enemy = battleSide(composeFleet(faction::Pirates, 2.0f + static_cast<float>(hour), random));
        step.winChance = winChance(ours, enemy);
        steps.push_back(step);
    }
    return steps;
}

std::string formatProgression(unsigned hours) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(2);
    for (const auto policy : {SpendPolicy::Swarm, SpendPolicy::Elite, SpendPolicy::Mixed, SpendPolicy::Steady}) {
        out << policyName(policy) << "\n  hour ships net-worth wages/h debt win\n";
        for (const auto& step : simulateProgression(policy, hours))
            out << "  " << std::setw(4) << step.hour << std::setw(6) << step.ships << std::setw(10) << step.netWorth
                << std::setw(8) << step.wagesPerHour << std::setw(5) << step.debtHours << "  " << step.winChance << "\n";
    }
    return out.str();
}

}
