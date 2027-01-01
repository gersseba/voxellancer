#include "conquestcrew.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "conquestcalendar.h"

namespace conquest {

const char* roleName(CrewRole role) {
    return CrewRoleNames[std::min<std::size_t>(static_cast<std::size_t>(role), CrewRoleCount - 1)];
}

CrewNeeds crewRequired(const std::string& archetype) {
    if (archetype == "Gunship") return {1, 1, 0, 0, 0};
    if (archetype == "Freighter") return {1, 0, 1, 0, 0};
    if (archetype == "Corvette") return {1, 1, 1, 1, 0};
    if (archetype == "Battleship") return {1, 3, 2, 1, 1};
    return {1, 0, 0, 0, 0};
}

std::size_t stationCount(const std::string& archetype) {
    return firstStation(archetype, static_cast<CrewRole>(CrewRoleCount));
}

CrewRole stationRole(const std::string& archetype, std::size_t station) {
    const auto needs = crewRequired(archetype);
    std::size_t role = 0;
    while (role + 1 < CrewRoleCount && station >= needs[role]) station -= needs[role++];
    return static_cast<CrewRole>(role);
}

std::size_t firstStation(const std::string& archetype, CrewRole role) {
    const auto needs = crewRequired(archetype);
    std::size_t first = 0;
    for (std::size_t r = 0; r < static_cast<std::size_t>(role); ++r) first += needs[r];
    return first;
}

namespace {
    constexpr std::array<std::uint32_t, CrewRoleCount> BaseWage{150, 90, 110, 100, 200};

    float captainFactor(const std::string& archetype) {
        if (archetype == "Gunship" || archetype == "Corvette") return 1.5f;
        if (archetype == "Battleship") return 3.0f;
        return 1.0f;
    }
}

std::uint32_t hourlyWage(CrewRole role, const std::string& archetype) {
    const auto base = BaseWage[std::min<std::size_t>(static_cast<std::size_t>(role), CrewRoleCount - 1)];
    return role == CrewRole::Captain ? static_cast<std::uint32_t>(std::lround(base * captainFactor(archetype))) : base;
}

std::uint32_t yearlyWage(CrewRole role, const std::string& archetype) {
    return std::max<std::uint32_t>(1, static_cast<std::uint32_t>(std::lround(hourlyWage(role, archetype) / YearsPerHour)));
}

std::uint32_t signingFee(CrewRole role) { return 4 * hourlyWage(role, ""); }

namespace {
    // Fee and wage multipliers: a cheap hire costs a quarter up front and half again as much per year; a loyal
    // one costs half as much again up front and a third less per year. Over a few years the cheap hire is dearer.
    float feeFactor(Terms terms) { return terms == Terms::CheapHire ? 0.25f : terms == Terms::Loyal ? 1.5f : 1.0f; }
    float wageFactor(Terms terms) { return terms == Terms::CheapHire ? 1.5f : terms == Terms::Loyal ? 0.7f : 1.0f; }
}

PilotRank startingRank(std::uint32_t seed) {
    const std::uint32_t mixed = (seed * 3266489917u) ^ (seed >> 15);
    const auto pick = (mixed >> 9) % 20;
    return pick < 8 ? PilotRank::Rookie : pick < 17 ? PilotRank::Regular : PilotRank::Veteran;
}

CrewMember recruit(CrewRole role, std::uint32_t seed) {
    return {static_cast<std::uint8_t>(role), seed, startingRank(seed)};
}

namespace {
    bool ranked(CrewRole role) { return role == CrewRole::Captain || role == CrewRole::Gunner; }
}

std::string memberTitle(const CrewMember& member) {
    const auto role = static_cast<CrewRole>(member.role);
    if (!ranked(role) || isPlayer(member)) return roleName(role);
    std::string title = PilotRankNames[static_cast<std::size_t>(member.rank)];
    std::transform(title.begin(), title.end(), title.begin(), [](unsigned char c) { return std::toupper(c); });
    return title + " " + roleName(role);
}

namespace {
    float rankFactor(const CrewMember& member) {
        if (!ranked(static_cast<CrewRole>(member.role))) return 1.0f;
        constexpr std::array<float, PilotRankCount> factors{0.8f, 1.0f, 1.5f, 2.5f};
        return factors[static_cast<std::size_t>(member.rank)];
    }
}

Terms termsOf(std::uint32_t seed) {
    const std::uint32_t mixed = (seed * 2246822519u) ^ (seed >> 13);
    const auto pick = (mixed >> 7) % 5;
    return pick == 0 ? Terms::CheapHire : pick == 1 ? Terms::Loyal : Terms::Standard;
}

const char* termsName(Terms terms) {
    return terms == Terms::CheapHire ? "CHEAP SIGNING, HIGH WAGE" : terms == Terms::Loyal ? "HIGH FEE, LOW WAGE" : "STANDARD TERMS";
}

std::uint32_t signingFee(const CrewMember& member) {
    if (isPlayer(member)) return 0;
    return static_cast<std::uint32_t>(std::lround(signingFee(static_cast<CrewRole>(member.role)) * feeFactor(termsOf(member.seed)) * rankFactor(member)));
}

std::uint32_t hourlyWage(const CrewMember& member, const std::string& archetype) {
    return static_cast<std::uint32_t>(std::lround(hourlyWage(static_cast<CrewRole>(member.role), archetype) * wageFactor(termsOf(member.seed)) * rankFactor(member)));
}

std::uint32_t yearlyWage(const CrewMember& member, const std::string& archetype) {
    if (isPlayer(member)) return 0;
    return std::max<std::uint32_t>(1, static_cast<std::uint32_t>(std::lround(
        hourlyWage(static_cast<CrewRole>(member.role), archetype) * wageFactor(termsOf(member.seed)) * rankFactor(member) / YearsPerHour)));
}

std::string crewName(std::uint32_t seed) {
    if (seed == PlayerSeed) return "YOU";
    static const char* first[]{"ARIN", "BEX", "CASS", "DORIAN", "ELIN", "FARO", "GRETA", "HALE", "IVO", "JUNO", "KADE", "LYRA",
        "MARO", "NELL", "ORSON", "PIKE", "QUINN", "RIVA", "SOREN", "TESS", "ULRIK", "VESNA", "WREN", "YARA"};
    static const char* last[]{"ASHFORD", "BRANT", "COLE", "DAHL", "EMBER", "FROST", "GRAY", "HOLT", "IRONS", "KESTREL", "LARK",
        "MARSH", "NOVAK", "OAKES", "PRICE", "REYES", "STONE", "TALLIS", "VANCE", "WYNN"};
    const std::uint32_t mixed = seed * 2654435761u ^ (seed >> 15) * 40503u;
    return std::string(first[mixed % 24]) + " " + last[(mixed / 24) % 20];
}

CrewEffects crewEffects(const std::string& archetype, const CrewNeeds& have) {
    const auto need = crewRequired(archetype);
    const auto missing = [&](CrewRole role) {
        const auto index = static_cast<std::size_t>(role);
        return need[index] ? static_cast<float>(need[index] - std::min(need[index], have[index])) / need[index] : 0.0f;
    };
    CrewEffects effects;
    effects.gunnery = 1.0f - 0.5f * missing(CrewRole::Gunner);
    effects.energy = 1.0f - 0.2f * missing(CrewRole::Engineer);
    effects.shield = 1.0f - 0.3f * missing(CrewRole::Engineer);
    effects.mapSpeed = 1.0f - 0.25f * missing(CrewRole::Navigator);
    effects.tactician = have[static_cast<std::size_t>(CrewRole::Tactician)] > 0;
    return effects;
}

}
