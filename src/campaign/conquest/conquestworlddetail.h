#pragma once

#include "conquestworld.h"

namespace conquest {

// Tuning and helpers shared by the parts of ConquestWorld (the conquestworld*.cpp files).
namespace worlddetail {
constexpr float ConvoyLossHealth = 0.08f;
constexpr float TwoPi = 6.2831853f;
// After a fight the survivors cannot be engaged again for a while, so a player can sail off.
constexpr float GraceSeconds = 8.0f;
// Fleets that fought each other regroup this long before they take on anybody else.
constexpr float RegroupSeconds = 150.0f;
// Share of its hull a fleet that rests at a base repairs per second.
constexpr float RepairPerSecond = 0.01f;
constexpr float RetreatDistance = 0.8f;
constexpr float StopRange = 0.02f;
// Map speed: the starting ship's top speed is map speed 10, and a map unit takes 10 seconds to cross at that speed.
// Every other fleet is as fast as the slowest ship in it (its maxSpeed from the ship's INI, relative to the starter).
constexpr float TopMapSpeed = 0.1f;
// A fleet of handling 1 takes this long to reach top speed and turns in this radius (map units).
constexpr float AccelerationSeconds = 5.0f;
constexpr float TurnRadius = 0.05f;
// A player who follows a fleet pushes the engines, or a stern chase after an equally fast fleet would never end.
constexpr float PlayerChaseBoost = 1.25f;
// Braking is firmer than accelerating; a braking fleet never creeps slower than this share of top speed.
constexpr float BrakeFactor = 1.5f;
constexpr float CrawlShare = 0.4f;

// Bases a fleet can dock at; belts and jump points are open space.
inline bool dockable(NodeKind kind) { return kind == NodeKind::Station || kind == NodeKind::Planet || kind == NodeKind::Moon; }
constexpr float PatrolCheckSeconds = 30.0f;

inline bool armed(Role role) {
    return role == Role::Police || role == Role::Military || role == Role::Raider || role == Role::Enforcer;
}
}

}
