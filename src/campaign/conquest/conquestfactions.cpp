#include "conquestfactions.h"

#include <algorithm>

namespace conquest {

namespace {
    using namespace faction;

    const glm::vec3 Blue(0.35f, 0.62f, 1.0f), Gold(0.95f, 0.8f, 0.3f), Copper(0.88f, 0.55f, 0.25f),
        Red(0.95f, 0.32f, 0.28f), Violet(0.72f, 0.42f, 0.95f), Cyan(0.25f, 0.85f, 0.9f);

    const std::vector<FactionInfo> Factions{
        {PlayerFaction, 0, "YOU", Alignment::Player, Role::None, Cyan, "contractship"},
        {Concord, 0, "SOLAR CONCORD", Alignment::Lawful, Role::None, Blue, "contractgunner"},
        {Marshals, Concord, "CONCORD MARSHALS", Alignment::Lawful, Role::Police, Blue, "contractinterceptor"},
        {FleetCommand, Concord, "CONCORD FLEET COMMAND", Alignment::Lawful, Role::Military, Blue, "contractcruiser"},
        {Aegis, Concord, "AEGIS SHIPWORKS", Alignment::Lawful, Role::Trader, Blue, "contractgunner"},
        {Helios, Concord, "HELIOS ENERGY", Alignment::Lawful, Role::Trader, Blue, "contractgunner"},
        {Orion, 0, "ORION TRADE CONSORTIUM", Alignment::Neutral, Role::None, Gold, "contractship"},
        {OrionFreight, Orion, "ORION FREIGHT LINES", Alignment::Neutral, Role::Trader, Gold, "contractship"},
        {OrionEscorts, Orion, "ORION ESCORTS", Alignment::Neutral, Role::Military, Gold, "contractinterceptor"},
        {Deepcore, 0, "DEEPCORE MINING UNION", Alignment::Neutral, Role::None, Copper, "contractship"},
        {Haulers, Deepcore, "DEEPCORE HAULERS", Alignment::Neutral, Role::Trader, Copper, "contractship"},
        {Prospectors, Deepcore, "DEEPCORE PROSPECTORS", Alignment::Neutral, Role::Miner, Copper, "contractship"},
        {Crimson, 0, "CRIMSON SYNDICATE", Alignment::Criminal, Role::None, Red, "contractraider"},
        {Raiders, Crimson, "CRIMSON RAIDERS", Alignment::Criminal, Role::Raider, Red, "contractraider"},
        {Smugglers, Crimson, "CRIMSON SMUGGLERS", Alignment::Criminal, Role::Smuggler, Red, "contractraider"},
        {BlackSun, 0, "BLACK SUN CARTEL", Alignment::Criminal, Role::None, Violet, "contractgunner"},
        {Enforcers, BlackSun, "BLACK SUN ENFORCERS", Alignment::Criminal, Role::Enforcer, Violet, "contractgunner"},
        {Runners, BlackSun, "BLACK SUN RUNNERS", Alignment::Criminal, Role::Smuggler, Violet, "contractship"},
    };

    struct Relation { FactionId a, b; float value; };
    // Everything not listed is neutral (0). Law-abiding factions are on friendly terms, the
    // syndicates are at war with the law, prey on traders and miners and fight each other.
    const Relation Relations[]{
        {Concord, Orion, 30}, {Concord, Deepcore, 20}, {Orion, Deepcore, 25},
        {Concord, Crimson, -90}, {Concord, BlackSun, -80}, {Crimson, BlackSun, -50},
        {Orion, Crimson, -45}, {Orion, BlackSun, -10}, {Deepcore, Crimson, -45}, {Deepcore, BlackSun, -20},
    };
}

const std::vector<FactionInfo>& allFactions() { return Factions; }

const FactionInfo* factionInfo(FactionId id) {
    for (const auto& info : Factions)
        if (info.id == id) return &info;
    return nullptr;
}

FactionId majorFaction(FactionId id) {
    const auto* info = factionInfo(id);
    return !info ? 0 : info->parent ? info->parent : info->id;
}

std::vector<FactionId> majorFactions() {
    std::vector<FactionId> result;
    for (const auto& info : Factions)
        if (!info.parent && info.id != PlayerFaction) result.push_back(info.id);
    return result;
}

std::vector<FactionId> subFactions(FactionId major) {
    std::vector<FactionId> result;
    for (const auto& info : Factions)
        if (info.parent == major) result.push_back(info.id);
    return result;
}

const char* factionName(FactionId id) {
    const auto* info = factionInfo(id);
    return info ? info->name : "NEUTRAL";
}

glm::vec3 factionColor(FactionId id) {
    const auto* info = factionInfo(id);
    return info ? info->color : glm::vec3(0.7f);
}

Role factionRole(FactionId id) {
    const auto* info = factionInfo(id);
    return info ? info->role : Role::None;
}

float factionRelation(FactionId a, FactionId b) {
    a = majorFaction(a);
    b = majorFaction(b);
    if (!a || !b) return 0;
    if (a == b) return 100;
    if (a == PlayerFaction || b == PlayerFaction) return 0;
    for (const auto& relation : Relations)
        if ((relation.a == a && relation.b == b) || (relation.a == b && relation.b == a)) return relation.value;
    return 0;
}

Stance stanceOf(float value) {
    if (hostileValue(value)) return Stance::Hostile;
    if (value <= -20) return Stance::Unfriendly;
    if (value < 20) return Stance::Neutral;
    if (value < 60) return Stance::Friendly;
    return Stance::Allied;
}

const char* stanceName(Stance stance) {
    switch (stance) {
    case Stance::Hostile: return "HOSTILE";
    case Stance::Unfriendly: return "UNFRIENDLY";
    case Stance::Neutral: return "NEUTRAL";
    case Stance::Friendly: return "FRIENDLY";
    case Stance::Allied: return "ALLIED";
    }
    return "";
}

float startingStanding(FactionId major) {
    switch (major) {
    case faction::Concord: return 10;
    case faction::Crimson: return -50;
    case faction::BlackSun: return -25;
    default: return 0;
    }
}

}
