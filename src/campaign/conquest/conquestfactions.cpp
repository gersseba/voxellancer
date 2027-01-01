#include "conquestfactions.h"

#include <algorithm>
#include <cctype>

namespace conquest {

namespace {
    using namespace faction;

    const glm::vec3 Blue(0.35f, 0.62f, 1.0f), Gold(0.95f, 0.8f, 0.3f), Copper(0.88f, 0.55f, 0.25f),
        Red(0.95f, 0.32f, 0.28f), Violet(0.72f, 0.42f, 0.95f), Cyan(0.25f, 0.85f, 0.9f),
        Green(0.35f, 0.85f, 0.45f), Silver(0.78f, 0.82f, 0.88f), Ochre(0.78f, 0.7f, 0.5f),
        Magenta(0.75f, 0.2f, 0.55f), Ember(1.0f, 0.5f, 0.1f);

    // The hull of a sub faction stands for its fleets on the map; it must be a roster ship.
    const std::vector<FactionInfo> Factions{
        {PlayerFaction, 0, "YOU", Alignment::Player, Role::None, Cyan, "swift"},
        {Federation, 0, "FEDERATION", Alignment::Good, Role::None, Blue, "guardian"},
        {FederationPolice, Federation, "FEDERATION POLICE", Alignment::Good, Role::Police, Blue, "lance"},
        {FederationNavy, Federation, "FEDERATION NAVY", Alignment::Good, Role::Military, Blue, "capital"},
        {FederationEnergy, Federation, "FEDERATION ENERGY", Alignment::Good, Role::Trader, Blue, "shuttle"},
        {FederationShipyards, Federation, "FEDERATION SHIPYARDS", Alignment::Good, Role::Trader, Blue, "atlas"},
        {Alliance, 0, "ALLIANCE", Alignment::Good, Role::None, Gold, "hammer"},
        {AlliancePolice, Alliance, "ALLIANCE POLICE", Alignment::Good, Role::Police, Gold, "breaker"},
        {AllianceNavy, Alliance, "ALLIANCE NAVY", Alignment::Good, Role::Military, Gold, "dreadnought"},
        {AllianceMining, Alliance, "ALLIANCE MINING", Alignment::Good, Role::Miner, Copper, "borer"},
        {AllianceTrade, Alliance, "ALLIANCE TRADE", Alignment::Good, Role::Trader, Gold, "bison"},
        {Union, 0, "UNION", Alignment::Good, Role::None, Green, "beacon"},
        {UnionWardens, Union, "UNION WARDENS", Alignment::Good, Role::Police, Green, "prism"},
        {UnionFleet, Union, "UNION FLEET", Alignment::Good, Role::Military, Green, "archive"},
        {UnionInstitute, Union, "UNION INSTITUTE", Alignment::Good, Role::Trader, Green, "packet"},
        {Kingdom, 0, "KINGDOM", Alignment::Good, Role::None, Silver, "rook"},
        {KingdomGuard, Kingdom, "KINGDOM GUARD", Alignment::Good, Role::Police, Silver, "knight"},
        {KingdomFleet, Kingdom, "KINGDOM FLEET", Alignment::Good, Role::Military, Silver, "monarch"},
        {KingdomFoundries, Kingdom, "KINGDOM FOUNDRIES", Alignment::Good, Role::Miner, Silver, "quarry"},
        {TradeFederation, 0, "TRADE FEDERATION", Alignment::Neutral, Role::None, Copper, "hauler"},
        {TradeGuard, TradeFederation, "TRADE GUARD", Alignment::Neutral, Role::Police, Copper, "escort"},
        {TradeFleet, TradeFederation, "TRADE FLEET", Alignment::Neutral, Role::Trader, Copper, "hauler"},
        {BountyHunters, 0, "BOUNTY HUNTERS", Alignment::Neutral, Role::None, Ochre, "stalker"},
        {HunterFleet, BountyHunters, "HUNTER FLEET", Alignment::Neutral, Role::Military, Ochre, "barracuda"},
        {Rogues, 0, "ROGUES", Alignment::Evil, Role::None, Violet, "cutlass"},
        {Raiders, Rogues, "ROGUE RAIDERS", Alignment::Evil, Role::Raider, Red, "cutthroat"},
        {Pirates, Rogues, "ROGUE BANDITS", Alignment::Evil, Role::Raider, Violet, "marauder"},
        {Smugglers, Rogues, "ROGUE SMUGGLERS", Alignment::Evil, Role::Smuggler, Violet, "dray"},
        {Syndicate, 0, "SYNDICATE", Alignment::Evil, Role::None, Magenta, "syndic"},
        {Rebels, Syndicate, "SYNDICATE CELLS", Alignment::Evil, Role::Enforcer, Magenta, "enforcer"},
        {SyndicateCouriers, Syndicate, "SYNDICATE COURIERS", Alignment::Evil, Role::Smuggler, Magenta, "smuggler"},
        {Ashen, 0, "ASHEN", Alignment::Evil, Role::None, Ember, "brood"},
        {AshenSwarm, Ashen, "ASHEN SWARM", Alignment::Evil, Role::Raider, Ember, "drone"},
    };

    struct Relation { FactionId a, b; float value; };
    // Pairs that are not fixed by alignment: the two older good powers keep an uneasy peace (0),
    // the Rogues and the Syndicate start out as trade partners.
    const Relation Relations[]{
        {Rogues, Syndicate, 50},
    };

    constexpr float EvilHostility = -85, AshenHostility = -100, GoodNeutralFriendship = 20, NeutralPartnership = 40;

    Alignment alignmentOf(FactionId id) {
        const auto* info = factionInfo(majorFaction(id));
        return info ? info->alignment : Alignment::Player;
    }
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

FactionId factionByKey(const std::string& key) {
    for (const auto& info : Factions) {
        std::string name = info.name;
        for (auto& c : name) c = c == ' ' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (name == key) return info.id;
    }
    return 0;
}

glm::vec3 factionColor(FactionId id) {
    const auto* info = factionInfo(id);
    return info ? info->color : glm::vec3(0.7f);
}

Role factionRole(FactionId id) {
    const auto* info = factionInfo(id);
    return info ? info->role : Role::None;
}

bool lawAbiding(FactionId id) {
    const auto alignment = alignmentOf(id);
    return alignment == Alignment::Good || alignment == Alignment::Neutral;
}
bool isGood(FactionId id) { return alignmentOf(id) == Alignment::Good; }
bool isEvil(FactionId id) { return alignmentOf(id) == Alignment::Evil; }

bool fixedRelation(FactionId a, FactionId b) {
    a = majorFaction(a);
    b = majorFaction(b);
    if (!a || !b || a == b || a == PlayerFaction || b == PlayerFaction) return true;
    if (a == Ashen || b == Ashen) return true;
    return !((isGood(a) && isGood(b)) || (isEvil(a) && isEvil(b)));
}

float factionRelation(FactionId a, FactionId b) {
    a = majorFaction(a);
    b = majorFaction(b);
    if (!a || !b) return 0;
    if (a == b) return 100;
    if (a == PlayerFaction || b == PlayerFaction) return 0;
    if (a == Ashen || b == Ashen) return AshenHostility;
    const bool evilA = isEvil(a), evilB = isEvil(b);
    if (evilA != evilB) return EvilHostility;
    for (const auto& relation : Relations)
        if ((relation.a == a && relation.b == b) || (relation.a == b && relation.b == a)) return relation.value;
    if (evilA) return 0;
    const bool goodA = isGood(a), goodB = isGood(b);
    if (goodA && goodB) return 0;
    return goodA || goodB ? GoodNeutralFriendship : NeutralPartnership;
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
    case faction::Federation: return 10;
    case faction::Alliance: return 0;
    case faction::Rogues: return -50;
    case faction::Syndicate: return -50;
    case faction::Ashen: return -100;
    case faction::Union: return 0;
    case faction::Kingdom: return 0;
    case faction::TradeFederation: return 10;
    case faction::BountyHunters: return 0;
    default: return 0;
    }
}

}
