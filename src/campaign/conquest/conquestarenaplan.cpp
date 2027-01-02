#include "conquestarenaplan.h"

#include <cmath>
#include <stdexcept>

#include "conquestsession.h"
#include "conquestwire.h"

namespace conquest {

namespace {
    constexpr std::uint8_t PlanVersion = 5;
    constexpr std::uint16_t MaxShips = 512;
    constexpr std::uint8_t MaxStations = 32;

    void putSkill(wire::Writer& out, const ShootingSkill& skill) {
        out.put(skill.lead);
        out.put(skill.tracking);
        out.put(skill.accuracy);
    }

    void putAi(wire::Writer& out, const std::vector<CombatAi>& list) {
        out.put(static_cast<std::uint16_t>(list.size()));
        for (const auto& ai : list) {
            out.put(ai.archetype.has_value());
            out.put(static_cast<std::uint8_t>(ai.archetype.value_or(AiArchetype::Fighter)));
            out.put(static_cast<std::uint8_t>(ai.pilot));
            putSkill(out, ai.skill);
            out.put(static_cast<std::uint8_t>(ai.stations.size()));
            for (const auto& station : ai.stations) {
                out.put(station.manned);
                putSkill(out, station.skill);
            }
            out.put(ai.engagementRange.has_value());
            out.put(ai.engagementRange.value_or(0.0f));
            out.put(ai.passive);
        }
    }

    float finite(float value) {
        if (!std::isfinite(value)) throw std::runtime_error("bad plan");
        return value;
    }

    ShootingSkill getSkill(wire::Reader& in) {
        ShootingSkill skill;
        skill.lead = in.get<float>();
        skill.tracking = in.get<float>();
        skill.accuracy = in.get<float>();
        try { skill.validate(); } catch (const std::invalid_argument&) { throw std::runtime_error("bad plan"); }
        return skill;
    }

    void putStyle(wire::Writer& out, const FleetStyle& style) {
        out.put(static_cast<std::uint8_t>(style.tactic));
        out.put(style.range);
        out.put(style.breakOff);
    }

    FleetStyle getStyle(wire::Reader& in) {
        FleetStyle style;
        style.tactic = static_cast<FleetTactic>(in.get<std::uint8_t>());
        style.range = in.get<float>();
        style.breakOff = in.get<float>();
        try { style.validate(); } catch (const std::invalid_argument&) { throw std::runtime_error("bad plan"); }
        return style;
    }

    void getAi(wire::Reader& in, std::vector<CombatAi>& list) {
        const auto count = in.get<std::uint16_t>();
        if (count > MaxShips) throw std::runtime_error("bad plan");
        list.assign(count, CombatAi());
        for (auto& ai : list) {
            const bool hasArchetype = in.getBool();
            const auto archetype = in.get<std::uint8_t>();
            if (archetype > static_cast<std::uint8_t>(AiArchetype::Doctrine)) throw std::runtime_error("bad plan");
            if (hasArchetype) ai.archetype = static_cast<AiArchetype>(archetype);
            const auto pilot = in.get<std::uint8_t>();
            if (pilot >= PilotRankCount) throw std::runtime_error("bad plan");
            ai.pilot = static_cast<PilotRank>(pilot);
            ai.skill = getSkill(in);
            ai.stations.resize(in.get<std::uint8_t>());
            if (ai.stations.size() > MaxStations) throw std::runtime_error("bad plan");
            for (auto& station : ai.stations) {
                station.manned = in.getBool();
                station.skill = getSkill(in);
            }
            const bool hasRange = in.getBool();
            const float range = finite(in.get<float>());
            if (hasRange) ai.engagementRange = range;
            ai.passive = in.getBool();
        }
    }
}

void putForce(wire::Writer& out, const Force& force) {
    putOwnedShips(out, force.ships);
    putAi(out, force.ai);
}

Force getForce(wire::Reader& in) {
    Force force;
    getOwnedShips(in, force.ships);
    getAi(in, force.ai);
    if (force.ships.size() > MaxShips) throw std::runtime_error("bad force");
    return force;
}

std::vector<std::uint8_t> encodePlan(const ConquestCombatScenario::Plan& campaignPlan) {
    const auto plan = ConquestCombatScenario::withoutCrews(campaignPlan);
    wire::Writer out;
    out.put(PlanVersion);
    out.put(static_cast<std::uint32_t>(plan.hostiles));
    out.put(plan.invulnerable);
    out.put(plan.engagementRange);
    putOwnedShips(out, plan.fleet);
    putOwnedShips(out, plan.hostileShips);
    putAi(out, plan.fleetAi);
    putAi(out, plan.hostileAi);
    putStyle(out, plan.friendlyStyle);
    putStyle(out, plan.hostileStyle);
    out.put(plan.seed.has_value());
    out.put(plan.seed.value_or(0));
    out.put(static_cast<std::uint8_t>(plan.cover));
    out.put(plan.coverSeed);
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
    plan.friendlyStyle = getStyle(in);
    plan.hostileStyle = getStyle(in);
    const bool hasSeed = in.getBool();
    const auto seed = in.get<std::uint64_t>();
    if (hasSeed) plan.seed = seed;
    const auto cover = in.get<std::uint8_t>();
    if (cover > static_cast<std::uint8_t>(procedural::CoverLayout::DebrisChunk)) throw std::runtime_error("bad plan");
    plan.cover = static_cast<procedural::CoverLayout>(cover);
    plan.coverSeed = in.get<std::uint64_t>();
    return plan;
}

}
