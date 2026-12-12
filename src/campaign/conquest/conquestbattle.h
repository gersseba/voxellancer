#pragma once

#include <random>

#include "conquesteconomy.h"
#include "conquestfleet.h"

namespace conquest {

// A ship as the resolver sees it: its actual fit and how much hull it has left.
struct BattleUnit {
    OwnedShip fit;
    float health = 1.0f;
};
using BattleSide = std::vector<BattleUnit>;
// The ships of a map fleet with their loadouts fitted.
BattleSide battleSide(const FleetShips& ships);
// The same with the player's real fits (tiers, mods, grades) in place of the loadouts.
BattleSide battleSide(const std::vector<OwnedShip>& fits, const FleetShips& ships);

// One ship in a running fight.
struct Combatant {
    std::size_t index;
    float power, attack, draw;
    float hull, maxHull, shield, maxShield;
    float recharge = 1;
    float incoming = 0;
    bool alive() const { return hull > 0; }
};

// A fight that plays out in small ticks of world time until one side has no ship left. Ships of other
// fleets can be added at any time; nobody breaks off.
class LiveBattle {
public:
    static constexpr float TickSeconds = 0.5f;
    // The part of a resolver round that one tick stands for (a typical fight lasts well under a minute).
    static constexpr float TickShare = 0.25f;
    // Adds ships to a side; returns the index of the first of them.
    std::size_t add(bool first, const BattleSide& ships);
    void step(std::mt19937& random);
    // A fleet that left the fight (it was removed) takes its ships with it.
    void kill(bool first, std::size_t begin, std::size_t count);
    bool over() const;
    bool stalemate() const;
    std::size_t alive(bool first) const;
    float rating(bool first) const;
    float elapsed() const { return m_elapsed; }
    // Per ship of a slice of a side: the share of hull left (0 = destroyed).
    std::vector<float> health(bool first, std::size_t begin, std::size_t count) const;

private:
    std::vector<Combatant> m_side[2];
    float m_elapsed = 0;
};

// The result of an auto-resolved fight between two fleets. Per ship, the share of hull that
// is left (0 = destroyed); shields are back up when the fight ends.
struct BattleReport {
    std::vector<float> first, second;
    enum class Winner { First, Second } winner = Winner::First;
    // A broken side falls back and keeps its surviving ships.
    bool firstRetreated = false, secondRetreated = false;
    unsigned rounds = 0;
    unsigned firstLost = 0, secondLost = 0;
};

// Plays the fight out in rounds. Every ship shoots at a random enemy (combat ships draw
// fire more than transports), shields soak damage and recharge between rounds, and a fleet
// that has lost most of its rating breaks off. The same sides and random state give the
// same report.
BattleReport resolveBattle(const BattleSide& first, const BattleSide& second, std::mt19937& random);

// The ships that survived the fight with their remaining hull.
FleetShips survivors(const FleetShips& before, const std::vector<float>& health);

// The chance that the first side wins, from repeated simulated fights with a fixed seed;
// it does not touch any world state.
float winChance(const BattleSide& first, const BattleSide& second, unsigned samples = 40);

}
