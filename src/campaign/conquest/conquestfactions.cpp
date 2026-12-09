#include "conquestfactions.h"

#include <algorithm>

namespace conquest {

namespace {
    using namespace faction;

    const glm::vec3 Blue(0.35f, 0.62f, 1.0f), Gold(0.95f, 0.8f, 0.3f), Copper(0.88f, 0.55f, 0.25f),
        Red(0.95f, 0.32f, 0.28f), Violet(0.72f, 0.42f, 0.95f), Cyan(0.25f, 0.85f, 0.9f);

    const std::vector<FactionInfo> Factions{
        {PlayerFaction, 0, "YOU", Alignment::Player, Role::None, Cyan, "swift"},
        {Confederation, 0, "TERRAN CONFEDERATION", Alignment::Lawful, Role::None, Blue, "guardian"},
        {ConfedPolice, Confederation, "CONFEDERATION POLICE", Alignment::Lawful, Role::Police, Blue, "lance"},
        {ConfedNavy, Confederation, "CONFEDERATION NAVY", Alignment::Lawful, Role::Military, Blue, "capital"},
        {ConfedEnergy, Confederation, "CONFEDERATION ENERGY", Alignment::Lawful, Role::Trader, Blue, "helio"},
        {ConfedShipyards, Confederation, "CONFEDERATION SHIPYARDS", Alignment::Lawful, Role::Trader, Blue, "atlas"},
        {Alliance, 0, "FRONTIER ALLIANCE", Alignment::Lawful, Role::None, Gold, "hammer"},
        {AlliancePolice, Alliance, "ALLIANCE POLICE", Alignment::Lawful, Role::Police, Gold, "talon"},
        {AllianceNavy, Alliance, "ALLIANCE NAVY", Alignment::Lawful, Role::Military, Gold, "dreadnought"},
        {AllianceMining, Alliance, "ALLIANCE MINING", Alignment::Lawful, Role::Miner, Copper, "borer"},
        {AllianceTrade, Alliance, "ALLIANCE TRADE", Alignment::Lawful, Role::Trader, Gold, "hauler"},
        {Outlaws, 0, "OUTLAWS", Alignment::Criminal, Role::None, Red, "cutlass"},
        {Raiders, Outlaws, "RAIDERS", Alignment::Criminal, Role::Raider, Red, "scrapper"},
        {Pirates, Outlaws, "PIRATES", Alignment::Criminal, Role::Raider, Violet, "marauder"},
        {Rebels, Outlaws, "REBELS", Alignment::Criminal, Role::Enforcer, Violet, "reaver"},
        {Smugglers, Outlaws, "SMUGGLERS", Alignment::Criminal, Role::Smuggler, Red, "dray"},
    };

    struct Relation { FactionId a, b; float value; };
    // Everything not listed is neutral (0). The two lawful powers keep an uneasy peace and
    // both are at war with the outlaws, whose own gangs also fight each other.
    const Relation Relations[]{
        {Confederation, Outlaws, -85}, {Alliance, Outlaws, -85}, {Pirates, Rebels, -30},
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
    if (a != b)
        for (const auto& relation : Relations)
            if (majorFaction(relation.a) != relation.a && ((relation.a == a && relation.b == b) || (relation.a == b && relation.b == a)))
                return relation.value;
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
    case faction::Confederation: return 10;
    case faction::Alliance: return 0;
    case faction::Outlaws: return -50;
    default: return 0;
    }
}

}
