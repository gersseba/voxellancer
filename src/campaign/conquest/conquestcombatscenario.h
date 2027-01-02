#pragma once

#include <memory>
#include <optional>
#include <string>

#include <vector>

#include <glm/vec3.hpp>

#include "campaign/conquest/conquesteconomy.h"
#include "combat/combatscenario.h"
#include "utils/handle/handle.h"

class WorldObject;

// Plays one conquest fight with the combat layer: the player's ship, allies from the same
// fleet and the opposing fleet's ships. It only reports ship counts back.
class ConquestCombatScenario : public CombatScenario {
public:
    static constexpr int ScenarioId = 20;
    // The menu scenarios built from skirmish() and practice().
    static constexpr int SkirmishId = 2;
    static constexpr int PracticeId = 6;

    struct Plan {
        unsigned hostiles = 1;
        // The player's fleet; the first ship is the flagship the player flies.
        std::vector<conquest::OwnedShip> fleet{conquest::newShip(0)};
        // The opposing ships when they are known (then `hostiles` is ignored); otherwise
        // `hostiles` generic raiders.
        std::vector<conquest::OwnedShip> hostileShips;
        // The flagship takes no damage (the player's invulnerability setting).
        bool invulnerable = false;
        // Hostiles and wingmen hold position until a target is this close or they are hit; 0 uses the
        // arena's sight range, so the fleets engage at once.
        float engagementRange = 0;
        // The AI of each ship, parallel to `fleet` and to the opposing ships (`hostileShips`, or the generic
        // raiders); a missing entry is made from the crew of the ship (conquest::toAi). The scenario keeps only the
        // AI, never the crew.
        std::vector<CombatAi> fleetAi, hostileAi;
        // How the two sides fight together.
        FleetStyle friendlyStyle{FleetTactic::WingPairs}, hostileStyle{FleetTactic::WingPairs};
        // Rocks or wreckage between the fleets to hide behind, the same for a seed.
        procedural::CoverLayout cover = procedural::CoverLayout::Empty;
        std::uint64_t coverSeed = 0;
        // Repeats a fight (see CombatSetup::seed); unset: every start plays out differently.
        std::optional<std::uint64_t> seed;
    };

    // Menu and developer scenarios are plans on the same combat basis as a campaign fight.
    // The flagship and three wingmen against six raiders.
    static Plan skirmish();
    // The flagship against two idle cruisers that return fire only when hit: a range for shields and weapons.
    static Plan practice();
    // The plan with every crew replaced by the AI that stands for it.
    static Plan withoutCrews(Plan plan);
    ConquestCombatScenario(World& world, Plan plan);
    bool playerAlive() const;
    // Ends the fight early; the campaign gets the state as it is and counts the enemy party as defeated.
    void abort();
    unsigned alliesSurvived() const;
    unsigned hostilesRemaining() const;
    unsigned alliesTotal() const { return m_plan.fleet.empty() ? 0 : static_cast<unsigned>(m_plan.fleet.size() - 1); }
    unsigned hostilesTotal() const {
        return m_plan.hostileShips.empty() ? m_plan.hostiles : static_cast<unsigned>(m_plan.hostileShips.size());
    }
    // The fighting wingman of the player's fleet (index 1 and up) while it is alive, otherwise nothing.
    std::optional<voxellancer::protocol::EntityId> wingman(std::size_t fleetIndex) const;
    // For fights without a server: seconds after the player's ship is lost they fly the next wingman. True while they
    // have a ship.
    bool keepPlayerFlying(float elapsedSeconds);
    // Another player's fleet joins the fight beside the first one; returns its index. The ships fly under
    // AI until a player takes the flagship over (fleetActors()[0]).
    std::size_t addFleet(const std::vector<conquest::OwnedShip>& fleet, const std::vector<CombatAi>& ai = {});
    // An enemy fleet arrives from beyond the arena and closes in on the fight.
    void addHostiles(const std::vector<conquest::OwnedShip>& ships, const std::vector<CombatAi>& ai = {});
    // The index addFleet returned is the group index of CombatScenario (groupActors, groupAlive,
    // groupRockets); group 0 is the player's own fleet.
    void resumeAi(voxellancer::protocol::EntityId actor);
    // What became of a fleet, by its group index: 0 is the player's own, others come from addFleet.
    conquest::FleetReport report(std::size_t group = 0) const {
        return {groupAlive(group), groupRockets(group), groupStationsLost(group)};
    }
    // True for the opposing ships; the server marks them hostile for the client.
    bool isHostile(voxellancer::protocol::EntityId actor) const { return m_runner && m_runner->isHostile(actor); }

private:
    Plan m_plan;
    float m_shipless = 0;
    unsigned m_arrivals = 0;
};
