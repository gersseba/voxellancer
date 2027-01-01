#include "aimatchscenario.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "ai/flightcontroller.h"
#include "campaign/conquest/conquestdata.h"
#include "campaign/conquest/conquesteconomy.h"
#include "campaign/conquest/conquestloadout.h"
#include "combat/shipbuilder.h"
#include "physics/physics.h"
#include "property/property.h"
#include "utils/simulationtickrunner.h"
#include "voxel/voxel.h"
#include "voxel/voxelclusterbounds.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"

namespace {
    // The distance and the variation of a campaign fight.
    constexpr float HalfDepth = 260.0f;
    constexpr float RowStep = 60.0f;
    constexpr float PositionJitter = 40.0f;
    const float YawJitter = glm::radians(10.0f);

    float hullPoints(Ship* ship) {
        float points = 0;
        if (ship) for (const auto& entry : ship->voxelMap()) points += entry.second->hp();
        return points;
    }

    float reach(Ship* ship) {
        return ship->bounds().minimalGridSphere().radius() * ship->transform().scale();
    }
}

std::vector<AiMatchEntry> AiMatch::parseTeam(const std::string& text) {
    static const std::map<std::string, AiArchetype> behaviours{
        {"fighter", AiArchetype::Fighter}, {"cruiser", AiArchetype::Cruiser}, {"interceptor", AiArchetype::Interceptor},
        {"doctrine", AiArchetype::Doctrine}};
    std::vector<AiMatchEntry> team;
    std::istringstream list(text);
    std::string item;
    while (std::getline(list, item, ',')) {
        int count = 1;
        if (const auto star = item.find('*'); star != std::string::npos) {
            const auto number = item.substr(star + 1);
            if (number.empty() || number.size() > 2 || number.find_first_not_of("0123456789") != std::string::npos ||
                    (count = std::stoi(number)) < 1)
                throw std::invalid_argument("A ship count must be between 1 and 99: '" + item + "'.");
            item.resize(star);
        }
        AiMatchEntry entry;
        if (const auto colon = item.find(':'); colon != std::string::npos) {
            const auto name = item.substr(colon + 1);
            const auto rank = std::find_if(PilotRankNames.begin(), PilotRankNames.end(),
                [&](const char* known) { return conquest::lowerCase(known) == name; });
            if (const auto found = behaviours.find(name); found != behaviours.end()) entry.behaviour = found->second;
            else if (rank != PilotRankNames.end()) entry.pilot = static_cast<PilotRank>(rank - PilotRankNames.begin());
            else throw std::invalid_argument("Unknown AI behaviour or pilot rank in '" + item + "'.");
            item.resize(colon);
        }
        if (conquest::hullByKey(item) >= conquest::hullCount()) throw std::invalid_argument("Unknown ship '" + item + "'.");
        entry.hull = item;
        team.insert(team.end(), static_cast<std::size_t>(count), entry);
    }
    if (team.empty()) throw std::invalid_argument("A match team needs at least one ship.");
    return team;
}

FleetTactic AiMatch::parseTactic(const std::string& name) {
    const auto found = std::find_if(FleetTacticNames.begin(), FleetTacticNames.end(),
        [&](const char* known) { return name == known; });
    if (found == FleetTacticNames.end()) throw std::invalid_argument("Unknown fleet tactic '" + name + "'.");
    return static_cast<FleetTactic>(found - FleetTacticNames.begin());
}

CombatSetup AiMatch::setup(std::uint64_t seed, bool swapped) const {
    CombatSetup setup;
    setup.seed = seed;
    setup.positionJitter = PositionJitter;
    setup.yawJitter = YawJitter;
    setup.hostileStyle.tactic = tactics[0];
    setup.friendlyStyle.tactic = tactics[1];
    setup.timeLimitTicks = static_cast<std::uint64_t>(DurationSeconds * SimulationTickRunner::TickRate);
    for (std::size_t team = 0; team < teams.size(); ++team) {
        const bool far = (team == 0) != swapped;
        std::vector<ShipLoadout> loadouts;
        std::vector<float> spacings;
        for (const auto& entry : teams[team]) {
            auto ship = conquest::newShip(conquest::hullByKey(entry.hull));
            conquest::armEnemy(ship);
            loadouts.push_back(conquest::toLoadout(ship));
            spacings.push_back(loadouts.back().spacing);
        }
        const auto places = combat::formation(spacings, far ? -HalfDepth : HalfDepth, far ? -RowStep : RowStep);
        for (std::size_t i = 0; i < places.size(); ++i) {
            CombatShipSetup ship;
            ship.loadout = loadouts[i];
            ship.name = team == 0 ? "A" : "B";
            ship.side = team == 0 ? CombatSide::Hostile : CombatSide::Ally;
            ship.position = places[i];
            ship.yaw = far ? glm::pi<float>() : 0.0f;
            ship.ai.archetype = teams[team][i].behaviour;
            ship.ai.pilot = teams[team][i].pilot;
            ship.ai.skill = skill;
            setup.ships.push_back(std::move(ship));
        }
    }
    return setup;
}

AiMatch::Result AiMatch::play(std::uint64_t seed, bool swapped) const {
    World world(World::Mode::Server);
    world.setShieldShape(Property<std::string>("gameplay.shieldShape", "SPHERE").get());
    CombatScenario scenario(world, setup(seed, swapped));
    scenario.load();

    const std::size_t count = scenario.setup().ships.size();
    const auto teamOf = [&](std::size_t index) { return index < teams[0].size() ? 0 : 1; };
    std::array<float, 2> startHull{};
    for (std::size_t i = 0; i < count; ++i) startHull[teamOf(i)] += hullPoints(scenario.ship(i));

    Result result;
    std::vector<bool> close(count * count, false);
    std::array<std::uint64_t, 2> samples{};
    const auto observe = [&](std::size_t index) {
        auto* ship = scenario.ship(index);
        Ship* nearest = nullptr;
        for (std::size_t i = 0; i < count; ++i) {
            auto* other = scenario.ship(i);
            if (ship && other && teamOf(i) != teamOf(index) && (!nearest ||
                    glm::distance(other->position(), ship->position()) < glm::distance(nearest->position(), ship->position())))
                nearest = other;
        }
        if (!ship || !nearest) return;
        const auto offset = nearest->position() - ship->position();
        const float distance = glm::length(offset), top = std::max(1.0f, flight::topSpeed(*ship));
        const auto velocity = ship->physics().speed().directional();
        const float speed = glm::length(velocity);
        const float course = speed > 0.25f * top ? glm::dot(velocity, offset) / (speed * distance) : 0;
        auto& seen = result.flight[teamOf(index)];
        ++samples[teamOf(index)];
        seen.range += distance;
        seen.speed += speed / top;
        seen.nose += glm::dot(ship->orientation() * glm::vec3(0, 0, -1), offset) > 0.866f * distance;
        seen.closing += course > 0.707f;
        seen.leaving += course < -0.707f;
    };
    while (!scenario.finished()) {
        world.update(static_cast<float>(SimulationTickRunner::TickDurationSeconds));
        if (world.simulationTickIndex() % 10 == 0)
            for (std::size_t i = 0; i < count; ++i) observe(i);
        for (std::size_t i = 0; i < count; ++i)
            for (std::size_t j = i + 1; j < count; ++j) {
                auto *first = scenario.ship(i), *second = scenario.ship(j);
                if (teamOf(i) != teamOf(j) || !first || !second) continue;
                const bool now = glm::distance(first->position(), second->position()) <
                    0.7f * (reach(first) + reach(second));
                if (now && !close[i * count + j]) ++result.closeCalls[teamOf(i)];
                close[i * count + j] = now;
            }
    }
    for (std::size_t i = 0; i < count; ++i) {
        auto* ship = scenario.ship(i);
        if (!ship) continue;
        ++result.alive[teamOf(i)];
        result.hull[teamOf(i)] += hullPoints(ship) / startHull[teamOf(i)];
    }
    for (std::size_t team = 0; team < 2; ++team)
        for (float* value : {&result.flight[team].range, &result.flight[team].speed, &result.flight[team].nose,
                &result.flight[team].closing, &result.flight[team].leaving})
            *value /= static_cast<float>(std::max<std::uint64_t>(1, samples[team]));
    result.ticks = scenario.runner()->result().elapsedTicks;
    result.defeats = scenario.runner()->result().defeats;
    if (result.alive[0] && !result.alive[1]) result.winner = Winner::A;
    else if (result.alive[1] && !result.alive[0]) result.winner = Winner::B;
    return result;
}
