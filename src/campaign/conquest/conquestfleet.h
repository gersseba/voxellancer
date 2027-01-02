#pragma once

#include <cstdint>
#include <random>
#include <vector>

#include "conquestbase.h"
#include "ai/fleetcommander.h"
#include "conquestfactions.h"

namespace conquest {

// One ship of a map fleet: a roster hull, the index of its loadout and how much of its hull is left.
struct FleetShip {
    std::uint8_t hull = 0;
    std::uint8_t loadout = 0;
    float health = 1.0f;
    PilotRank pilot = PilotRank::Regular;
};
using FleetShips = std::vector<FleetShip>;

// How much a ship of this hull counts for in a fleet's rating, by archetype.
float shipPower(std::uint8_t hull);
// The sum of the ships' power, each weighted by its remaining health.
float fleetRating(const FleetShips& ships);

// How fast a fleet sails relative to its faction's base speed: the slowest hull sets the pace and
// every further ship slows the fleet down a little. 1 for a lone fighter.
float fleetSpeedFactor(const FleetShips& ships);

// How nimble a fleet is, 1 for a lone fighter: the most cumbersome hull sets it, and it scales how
// quickly the fleet accelerates and how tightly it can turn.
float fleetHandling(const FleetShips& ships);

// A budget from this on is a capital fleet: it is built around a battleship if the faction has one.
constexpr float CapitalFleetBudget = 30.0f;

// Ships for a fleet of a sub faction: its role decides which archetypes it fields, its major
// faction which hulls, and the budget (in rating) how many. Always at least one ship, the
// strongest first. Hulls and loadouts are drawn from `random`.
// `home` shifts the mix: hubs raise freighters and couriers, yards escorted freighters and gunships,
// military bases warships, settlements miners and light defenders.
// Every ship gets a pilot whose rank fits the faction; the first ship carries the leader.
FleetShips composeFleet(FactionId faction, float budget, std::mt19937& random, BaseType home = BaseType::Outpost);

// Loadout and pilot of a ship in one byte, as saves and the world's wire format keep them. A byte without a pilot
// (an older save) means a Regular.
std::uint8_t packFit(const FleetShip& ship);
void unpackFit(std::uint8_t packed, FleetShip& ship);

struct OwnedShip;
// The ship as it takes the field: its loadout, its damage and a complete crew led by its pilot. The same `seed` picks
// the same people; `promotion` raises the pilot by so many ranks.
OwnedShip crewedShip(const FleetShip& ship, std::uint32_t seed, unsigned promotion = 0);

// How the ships of a faction fight together. `encounter` picks the less usual tactic in a quarter of the fights.
FleetStyle fleetStyle(FactionId faction, std::uint32_t encounter);

}
