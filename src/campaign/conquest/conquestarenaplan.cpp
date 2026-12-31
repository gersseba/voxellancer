#include "conquestarenaplan.h"

#include <cmath>
#include <stdexcept>

#include "conquestsession.h"
#include "conquestwire.h"

namespace conquest {

namespace {
    constexpr std::uint8_t PlanVersion = 1;
    constexpr std::uint16_t MaxShips = 512;

    void putAi(wire::Writer& out, const std::vector<CombatAi>& list) {
        out.put(static_cast<std::uint16_t>(list.size()));
        for (const auto& ai : list) {
            out.put(ai.archetype.has_value());
            out.put(static_cast<std::uint8_t>(ai.archetype.value_or(AiArchetype::Fighter)));
            out.put(ai.skill.lead);
            out.put(ai.skill.tracking);
            out.put(ai.skill.accuracy);
            out.put(ai.engagementRange.has_value());
            out.put(ai.engagementRange.value_or(0.0f));
            out.put(ai.passive);
        }
    }

    float finite(float value) {
        if (!std::isfinite(value)) throw std::runtime_error("bad plan");
        return value;
    }

    void getAi(wire::Reader& in, std::vector<CombatAi>& list) {
        const auto count = in.get<std::uint16_t>();
        if (count > MaxShips) throw std::runtime_error("bad plan");
        list.assign(count, CombatAi());
        for (auto& ai : list) {
            const bool hasArchetype = in.getBool();
            const auto archetype = in.get<std::uint8_t>();
            if (archetype > static_cast<std::uint8_t>(AiArchetype::Interceptor)) throw std::runtime_error("bad plan");
            if (hasArchetype) ai.archetype = static_cast<AiArchetype>(archetype);
            ai.skill.lead = finite(in.get<float>());
            ai.skill.tracking = finite(in.get<float>());
            ai.skill.accuracy = finite(in.get<float>());
            const bool hasRange = in.getBool();
            const float range = finite(in.get<float>());
            if (hasRange) ai.engagementRange = range;
            ai.passive = in.getBool();
        }
    }
}

std::vector<std::uint8_t> encodePlan(const ConquestCombatScenario::Plan& plan) {
    wire::Writer out;
    out.put(PlanVersion);
    out.put(static_cast<std::uint32_t>(plan.hostiles));
    out.put(plan.invulnerable);
    out.put(plan.engagementRange);
    putOwnedShips(out, plan.fleet);
    putOwnedShips(out, plan.hostileShips);
    putAi(out, plan.fleetAi);
    putAi(out, plan.hostileAi);
    return out.data();
}

ConquestCombatScenario::Plan decodePlan(const std::vector<std::uint8_t>& bytes) {
    wire::Reader in(bytes);
    if (in.get<std::uint8_t>() != PlanVersion) throw std::runtime_error("unknown plan version");
    ConquestCombatScenario::Plan plan;
    plan.hostiles = in.get<std::uint32_t>();
    if (plan.hostiles > MaxShips) throw std::runtime_error("bad plan");
    plan.invulnerable = in.getBool();
    plan.engagementRange = finite(in.get<float>());
    getOwnedShips(in, plan.fleet);
    getOwnedShips(in, plan.hostileShips);
    // The ship wire form is the player's; the opposing ships are not player owned.
    for (auto& ship : plan.hostileShips) ship.playerOwned = false;
    if (plan.fleet.size() > MaxShips || plan.hostileShips.size() > MaxShips) throw std::runtime_error("bad plan");
    getAi(in, plan.fleetAi);
    getAi(in, plan.hostileAi);
    return plan;
}

}
