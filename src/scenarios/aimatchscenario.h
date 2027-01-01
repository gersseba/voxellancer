#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "combat/combatscenario.h"

// One ship of a match team: a roster hull and how it is flown (unset: by the doctrine of its class).
struct AiMatchEntry {
    std::string hull;
    std::optional<AiArchetype> behaviour;
    PilotRank pilot = PilotRank::Regular;
};

// Two AI teams of any ships against each other, to measure flying and targeting over many seeds: every ship has
// the same shooting skill, its stock guns and the rockets of its class. Unlike AiDuelScenario this is not a
// controlled single-variable experiment but the fight a campaign would have. Play each seed twice, once `swapped`,
// so that neither team profits from its side.
struct AiMatch {
    static constexpr int DurationSeconds = 180;
    enum class Winner { A, B, Nobody };

    std::array<std::vector<AiMatchEntry>, 2> teams;
    std::array<FleetTactic, 2> tactics{FleetTactic::Independent, FleetTactic::Independent};
    ShootingSkill skill{0.5f, 0.5f, 0.5f};

    // How a team flew, averaged over its living ships: what tells two styles apart when they win equally often.
    struct Flight {
        float range = 0;     // distance to the nearest enemy
        float speed = 0;     // share of the top speed
        float nose = 0;      // share of the time with the nose within 30 degrees of the nearest enemy
        float closing = 0;   // share of the time spent flying towards it...
        float leaving = 0;   // ...and away from it (within 45 degrees, faster than a quarter of the top speed)
    };

    struct Result {
        Winner winner = Winner::Nobody;
        std::uint64_t ticks = 0;
        std::array<std::size_t, 2> alive{};
        // Hull points left, as a share of what the team started with.
        std::array<float, 2> hull{};
        // How often two ships of a team came so close that their hulls nearly touched.
        std::array<unsigned, 2> closeCalls{};
        std::array<Flight, 2> flight{};
        // Ships of both teams lost to each cause.
        std::array<unsigned, DefeatCauseCount> defeats{};
    };

    // Parses "bolt:fighter*2,guardian:ace": a behaviour or a pilot rank may follow the hull. Throws
    // std::invalid_argument for unknown hulls, behaviours and ranks.
    static std::vector<AiMatchEntry> parseTeam(const std::string& text);
    static FleetTactic parseTactic(const std::string& name);
    CombatSetup setup(std::uint64_t seed, bool swapped) const;
    // Plays one fight in a world of its own.
    Result play(std::uint64_t seed, bool swapped) const;
};
