#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "conquestworld.h"

namespace conquest {

// What one simulated run of the whole solar system (without a player) looked like.
struct BalanceReport {
    std::uint32_t seed = 0;
    Stats stats;
    unsigned fleetsMin = 0, fleetsMax = 0, fleetsEnd = 0;
    float treasuryMin = 0;
    // The longest an operation was under way, and the most operations at once.
    float longestOperation = 0;
    unsigned mostOperations = 0;
    // Bases held by each major faction at the start and the end.
    std::map<FactionId, unsigned> basesStart, basesEnd;
    std::map<FactionId, float> treasuryEnd;
    // The economy over the run, sampled with the rest: values that left their range (stock outside 0..100,
    // pressure outside 0..1, a non-contraband price outside 0.5x-4x), producers below their output floor, the
    // mean price factor of non-contraband goods, the share of base samples that were strained or blockaded, the
    // most any base was strained, and the change of the average stock between start and end.
    unsigned rangeViolations = 0, floorViolations = 0;
    double meanPrice = 0, strainedShare = 0, blockadedShare = 0;
    float maxPressure = 0, stockStart = 0, stockEnd = 0;
    unsigned economyNews = 0, convoysLost = 0;
    // Live battles: the most that ran at once and the longest any ran (none may outlast MaxEngagementSeconds).
    unsigned mostEngagements = 0;
    float longestEngagement = 0;
};

// A scripted way to spend the same income, to check that no way of building a fleet dominates.
enum class SpendPolicy { Swarm, Elite, Mixed, Steady };
const char* policyName(SpendPolicy policy);

struct ProgressionStep {
    unsigned hour = 0, ships = 0;
    std::uint32_t netWorth = 0, wagesPerHour = 0, debtHours = 0;
    // Chance of beating a pirate fleet scaled to the hour, by the auto-resolver.
    float winChance = 0;
};

// The player economy without the map: income by hour (about 6k early, saturating near 27k),
// gear at the shop prices, wages of the crew the ships need, and a fixed enemy ladder.
std::vector<ProgressionStep> simulateProgression(SpendPolicy policy, unsigned hours);
// One row per hour and policy.
std::string formatProgression(unsigned hours);

// Runs a fresh world of the campaign for `hours` of game time in coarse steps.
BalanceReport simulateConquest(std::uint32_t seed, float hours);
// The runs as a table: events per hour for every seed, then the average.
std::string formatBalance(const std::vector<BalanceReport>& reports, float hours);

}
