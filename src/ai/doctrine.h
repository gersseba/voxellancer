#pragma once

#include <array>
#include <cstdint>

#include "worldobject/shipclass.h"

// How a class of ship fights. The styles are programmed in DoctrineFightTask, their numbers come from
// data/ai/doctrines.ini.
enum class FlightStyle : std::uint8_t {
    Dogfight,   // gets behind the target, breaks away and comes back
    Passes,     // fast head-on passes with wide turns
    AttackRun,  // approach, fire, break off, extend, come back from another side
    Escort,     // stays near its ward or circles at medium range
    HoldRange,  // keeps its distance with the nose on the enemy
    Anchor,     // advances slowly to gun range and stops
    Runner,     // flees on a weaving course and turns for a short attack now and then
    Hauler      // moves away steadily, turns its guns on whoever gets close
};

struct Doctrine {
    FlightStyle style = FlightStyle::Dogfight;
    // Preferred range as a share of the distance at which half of the ship's gun damage still reaches.
    float range = 0.5f;
    // Share of the top speed used to approach.
    float cruise = 1.0f;
    // How far the ship leans into its turns.
    float bank = 0.0f;
    // How strongly it dodges under fire.
    float jink = 0.0f;
    // How much it wants to attack each class, 1 = neutral.
    std::array<float, ShipClassCount> preference{};

    static const Doctrine& of(ShipClass shipClass);
};

// How well a doctrine is carried out. A rank changes what a pilot notices, decides and dares, never the ship.
enum class PilotRank : std::uint8_t { Rookie, Regular, Veteran, Ace };
constexpr std::array<const char*, 4> PilotRankNames{"Rookie", "Regular", "Veteran", "Ace"};
constexpr std::size_t PilotRankCount = PilotRankNames.size();

// data/ai/pilots.ini
struct PilotProfile {
    float reaction = 0.7f;    // seconds until a new threat is answered
    float precision = 0.7f;   // share of the ideal steering correction
    float judgement = 0.5f;   // 0 attacks the nearest ship, 1 weighs everything
    float discipline = 0.8f;  // chance to follow an order of the fleet
    float breakOff = 0.35f;   // share of the hull below which the pilot pulls back for a while
    float jink = 0.6f;        // share of the doctrine's dodging
    float pursuit = 0.5f;     // 0 flies straight at the target, 1 works its way behind it
    float lead = 0.5f, tracking = 0.5f, accuracy = 0.5f;   // shooting skill

    static const PilotProfile& of(PilotRank rank);
};
