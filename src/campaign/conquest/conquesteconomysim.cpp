// The rough economy of the world: every base holds a supply per good that follows what it produces and
// needs, how freely supply reaches it (blockades and lost convoys hurt) and how strained it is. Convoys
// carry small lots between bases, but no item of any resource is accounted for.
#include "conquestworld.h"

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>

namespace conquest {

namespace {
    constexpr float ProducerTarget = 55.0f;   // a base that holds at least this much of a good produces it
    constexpr float NeedTarget = 35.0f;       // ... and one that holds less than this needs it
    constexpr float InputTarget = 45.0f;      // goods below this are inputs of the base's production
    constexpr float RelaxPerStep = 0.2f;
    constexpr float BlockadeRange = 0.45f;
    constexpr float HealthLossPerStep = 0.25f;
    constexpr float HealthGainPerStep = 0.1f;
    constexpr float ConvoyLossHealth = 0.08f;
    constexpr float ConvoyArrivalHealth = 0.03f;

    float smoothstep(float low, float high, float x) {
        const float t = std::clamp((x - low) / (high - low), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    float importance(Good good) {
        switch (good) {
        case Good::Food: return 1.0f;
        case Good::Fuel: return 0.8f;
        case Good::Luxuries:
        case Good::Contraband: return 0.2f;
        default: return 0.6f;
        }
    }

    bool tradable(Good good) { return good != Good::Luxuries && good != Good::Contraband; }

    bool lawfulOwner(FactionId owner) {
        const auto* info = factionInfo(majorFaction(owner));
        return info && info->alignment == Alignment::Lawful;
    }
}

void ConquestWorld::economyReport(NodeId node, std::string text) {
    m_economyNews.push_back({m_time, std::move(text), node});
    while (m_economyNews.size() > EconomyNewsLimit) m_economyNews.pop_front();
}

std::vector<std::string> ConquestWorld::strainCauses(NodeId id) const {
    std::vector<std::string> causes;
    const auto found = m_nodes.find(id);
    if (found == m_nodes.end() || !found->second.trades) return causes;
    const auto& node = found->second;
    if (node.blockaded) causes.push_back("BLOCKADE: HOSTILE SHIPS CUT THE SUPPLY ROUTES");
    else if (node.routeHealth < 0.7f) causes.push_back("CONVOYS LOST: SUPPLY ARRIVES SLOWLY");
    if (node.pressure >= 0.3f) {
        const auto name = goodInfo(node.worst).name;
        causes.push_back(std::string("SHORTAGE OF ") + name + ": PRICES RISE");
    }
    if (node.readiness < 0.6f && (node.base == BaseType::Yard || node.base == BaseType::Military))
        causes.push_back("WORKSHOPS STARVED: TOP GEAR AND SHIPS ARE NOT AVAILABLE");
    return causes;
}

void ConquestWorld::economyStep() {
    for (auto& entry : m_nodes) {
        auto& node = entry.second;
        if (!node.trades) continue;
        auto& market = node.market;
        market.lawful = lawfulOwner(node.owner == PlayerFaction ? node.formerOwner : node.owner);

        // Hostile armed ships that sit at the base cut it off once they have been there a while.
        bool besieged = false;
        for (auto& other : m_fleets) {
            auto& fleet = other.second;
            if (fleet.docked || fleet.state != FleetState::Idle || fleet.moving || fleet.ships.empty()) continue;
            if (glm::length(fleet.position - node.position) > BlockadeRange || !node.owner) continue;
            const auto role = factionRole(fleet.faction);
            if (fleet.player ? !hostileToPlayer(*fleet.player, node.owner)
                             : (role != Role::Military && role != Role::Raider && role != Role::Enforcer) ||
                                   majorFaction(fleet.faction) == majorFaction(node.owner) || !atWar(fleet.faction, node.owner))
                continue;
            besieged = true;
            if (!fleet.player) fleet.notoriety += node.blockaded ? 0.5f : 0.0f;
        }
        node.blockadeTime = besieged ? node.blockadeTime + EconomyStepSeconds : std::max(0.0f, node.blockadeTime - EconomyStepSeconds);
        const bool was = node.blockaded;
        node.blockaded = node.blockadeTime >= BlockadeGraceSeconds;
        if (node.blockaded && !was) economyReport(node.id, "BLOCKADE OF " + node.name + ": SUPPLY IS CUT OFF, PRICES RISE");
        if (!node.blockaded && was) economyReport(node.id, "BLOCKADE OF " + node.name + " LIFTED: SUPPLY RECOVERS");
        node.routeHealth = std::clamp(node.routeHealth + (node.blockaded ? -HealthLossPerStep : HealthGainPerStep), 0.2f, 1.0f);

        // What the base's production lacks: the weakest of its inputs.
        float satisfaction = 1.0f;
        for (std::size_t i = 0; i < GoodCount; ++i)
            if (tradable(static_cast<Good>(i)) && market.target[i] < InputTarget)
                satisfaction = std::min(satisfaction, smoothstep(0.2f, 0.8f, market.stock[i] / std::max(market.target[i], 1.0f)));

        float strain = 0;
        Good worst = node.worst;
        float inputShortage = 0;
        unsigned inputs = 0;
        for (std::size_t i = 0; i < GoodCount; ++i) {
            const auto good = static_cast<Good>(i);
            const float target = market.target[i];
            float effective;
            if (target >= ProducerTarget) effective = target * (ProductionFloor + (1.0f - ProductionFloor) * satisfaction);
            else if (target < NeedTarget) effective = target * (0.1f + 0.9f * node.routeHealth);
            else effective = target * (0.25f + 0.75f * node.routeHealth);
            market.stock[i] += (effective - market.stock[i]) * RelaxPerStep;
            market.stock[i] = std::clamp(market.stock[i], 0.0f, Market::MaxStock);
            const float shortage = market.shortage(good) * importance(good);
            if (shortage > strain) { strain = shortage; worst = good; }
            if (tradable(good) && target < InputTarget) { inputShortage += market.shortage(good); ++inputs; }
        }
        node.worst = worst;
        node.readiness = inputs ? 1.0f - inputShortage / inputs : 1.0f;
        if (node.routeHealth < 0.6f) strain += 0.3f;
        if (node.blockaded) strain += 0.3f;
        const float before = node.pressure;
        node.pressure = std::clamp(strain, 0.0f, 1.0f);
        market.premium = std::min(0.5f, 0.5f * node.pressure);
        if (node.blockaded) market.premium = std::max(market.premium, 0.25f);
        if (node.pressure >= 0.5f && before < 0.5f)
            economyReport(node.id, std::string("SHORTAGE OF ") + goodInfo(node.worst).name + " AT " + node.name);
        node.strainedFor = node.pressure >= 0.6f ? node.strainedFor + EconomyStepSeconds : std::max(0.0f, node.strainedFor - EconomyStepSeconds);
    }
}

// A trader, miner or smuggler takes a lot of what its base has most of to the next stop.
void ConquestWorld::loadConvoy(Fleet& fleet) {
    fleet.cargo = 0;
    const auto found = m_nodes.find(fleet.at);
    const auto role = factionRole(fleet.faction);
    if (found == m_nodes.end() || !found->second.trades || (role != Role::Trader && role != Role::Miner && role != Role::Smuggler)) return;
    auto& market = found->second.market;
    std::size_t best = GoodCount;
    float surplus = 5.0f;
    for (std::size_t i = 0; i < GoodCount; ++i) {
        const auto good = static_cast<Good>(i);
        if ((good == Good::Contraband) != (role == Role::Smuggler)) continue;
        const float over = market.stock[i] - 50.0f;
        if (over > surplus) { surplus = over; best = i; }
    }
    if (best == GoodCount) return;
    const unsigned lot = std::min<unsigned>(ConvoyLot, static_cast<unsigned>(market.stock[best]));
    market.stock[best] -= lot;
    fleet.cargo = lot;
    fleet.cargoGood = static_cast<Good>(best);
}

void ConquestWorld::unloadConvoy(Fleet& fleet, NodeId id) {
    if (!fleet.cargo) return;
    const auto found = m_nodes.find(id);
    if (found != m_nodes.end() && found->second.trades) {
        auto& node = found->second;
        node.market.stock[static_cast<std::size_t>(fleet.cargoGood)] =
            std::min(Market::MaxStock, node.market.stock[static_cast<std::size_t>(fleet.cargoGood)] + fleet.cargo);
        node.routeHealth = std::min(1.0f, node.routeHealth + ConvoyArrivalHealth);
    }
    fleet.cargo = 0;
}

}
