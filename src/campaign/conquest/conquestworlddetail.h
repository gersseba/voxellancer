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
constexpr float PlayerSpeed = 0.15f;
// A fleet of handling 1 takes this long to reach top speed and turns in this radius (map units).
constexpr float AccelerationSeconds = 5.0f;
constexpr float TurnRadius = 0.12f;
// Braking is firmer than accelerating; a braking fleet never creeps slower than this share of top speed.
constexpr float BrakeFactor = 1.5f;
constexpr float CrawlShare = 0.08f;

// Bases a fleet can dock at; belts and jump points are open space.
inline bool dockable(NodeKind kind) { return kind == NodeKind::Station || kind == NodeKind::Planet || kind == NodeKind::Moon; }
constexpr float PatrolCheckSeconds = 30.0f;

inline float speedOf(Role role) {
    switch (role) {
    case Role::Police: return 0.10f;
    case Role::Military: return 0.07f;
    case Role::Trader: return 0.06f;
    case Role::Miner: return 0.05f;
    case Role::Raider: return 0.09f;
    case Role::Smuggler: return 0.08f;
    case Role::Enforcer: return 0.09f;
    default: return 0.075f;
    }
}

inline bool armed(Role role) {
    return role == Role::Police || role == Role::Military || role == Role::Raider || role == Role::Enforcer;
}
}

}
