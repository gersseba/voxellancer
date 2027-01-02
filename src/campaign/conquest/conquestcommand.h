#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

#include <glm/vec2.hpp>

#include "conquesteconomy.h"
#include "conquestfactions.h"
#include "conquestworld.h"

namespace conquest {

// The wire form of a player command. Do not build or read it by hand: use the typed commands below.
// The order of the kinds is part of the protocol; append new ones at the end.
enum class CommandKind : std::uint8_t {
    Travel, TravelTo, Dock, Undock, Buy, Sell, BuyShip, SellShip, BuyGear, SellGear,
    AcceptJob, BeginCombat, Retreat, AutoResolve, Acknowledge, DebugEndCombat, Intercept, Attack, LeaveContact,
    FitGear, UnfitGear, Hire, Dismiss, DebugGrant, Options, Salvage, Claim,
    BuyRocket, SellRocket, MoveRocket, Demand, RansomCaptives, JoinFight,
    Escort, JoinEngagement,
    EndCombat, JoinFaction, LeaveFaction,
    BuyItems, SellItems, AssignParts, LoadRockets, UnloadRockets,
    AssignCrew, UnassignCrew,
    AbandonJob, FlyShip, SetPace, BuyModSlot
};

struct Command {
    CommandKind kind = CommandKind::Undock;
    std::int32_t a = 0, b = 0, c = 0;
    float x = 0, y = 0;
};

// Everything a player can ask of the game, with named and typed fields. A replica encodes these, the
// authoritative session decodes (and so validates) them. Indices are checked against the session's
// own lists when the command runs.
namespace cmd {
    struct Travel { NodeId node; };
    struct TravelTo { glm::vec2 point; };
    struct Dock {};
    struct Undock {};
    struct Buy { Good good; unsigned amount; };
    struct Sell { Good good; unsigned amount; };
    struct BuyShip { std::uint8_t hull; };
    struct SellShip { std::size_t ship; };
    struct BuyGear { std::size_t stockIndex; std::size_t forShip; };
    struct SellGear { std::size_t inventoryIndex; };
    struct AcceptJob { std::uint32_t job; };
    struct BeginCombat {};
    struct Retreat {};
    struct AutoResolve {};
    struct Acknowledge {};
    struct DebugEndCombat { bool victory; };
    struct Intercept { FleetId target; };
    struct Attack {};
    struct LeaveContact {};
    struct FitGear { std::size_t ship; int slot; std::size_t inventoryIndex; };
    struct UnfitGear { std::size_t ship; int slot; int what; };
    struct Hire { std::size_t offerIndex; };
    struct Dismiss { std::size_t ship; std::size_t crewIndex; };
    struct DebugGrant { std::uint32_t credits; };
    struct Options { bool invulnerable; bool unlimitedFunds; };
    struct Salvage {};
    struct Claim {};
    struct BuyRocket { std::size_t ship; std::uint8_t type; unsigned count; };
    struct SellRocket { std::size_t ship; std::size_t stack; unsigned count; };
    struct MoveRocket { std::size_t ship; std::size_t stack; int direction; };
    // Ask a contact for its cargo (a toll or its ransom) or scan what it carries.
    struct Demand { enum class Kind : std::uint8_t { Cargo, Ransom, Scan } kind; };
    struct RansomCaptives { FactionId captive; unsigned count; };
    // `assist` is a ConquestSession::Assist value; only the host acts on it.
    struct JoinFight { std::uint8_t assist; };
    struct Escort {};
    struct JoinEngagement { std::uint32_t engagement; bool firstSide; };
    struct EndCombat {};
    struct BuyItems { std::size_t stockIndex; unsigned count; };
    struct SellItems { std::size_t inventoryIndex; unsigned count; };
    struct AssignParts { std::size_t ship; int slot; std::size_t inventoryIndex; unsigned count; };
    struct LoadRockets { std::size_t ship; std::size_t inventoryIndex; unsigned count; };
    struct UnloadRockets { std::size_t ship; std::size_t stack; unsigned count; };
    struct AssignCrew { std::size_t ship; std::size_t reserveIndex; std::size_t station; };
    struct UnassignCrew { std::size_t ship; std::size_t crewIndex; };
    struct AbandonJob { std::uint32_t job; };
    struct FlyShip { std::size_t ship; };
    struct SetPace { unsigned pace; };
    struct BuyModSlot { std::size_t ship; int slot; };
    struct JoinFaction {};
    struct LeaveFaction {};

    using Typed = std::variant<Travel, TravelTo, Dock, Undock, Buy, Sell, BuyShip, SellShip, BuyGear, SellGear,
        AcceptJob, BeginCombat, Retreat, AutoResolve, Acknowledge, DebugEndCombat, Intercept, Attack, LeaveContact,
        FitGear, UnfitGear, Hire, Dismiss, DebugGrant, Options, Salvage, Claim, BuyRocket, SellRocket,
        MoveRocket, Demand, RansomCaptives, JoinFight, Escort, JoinEngagement, EndCombat, JoinFaction, LeaveFaction,
        BuyItems, SellItems, AssignParts, LoadRockets, UnloadRockets, AssignCrew, UnassignCrew,
        AbandonJob, FlyShip, SetPace, BuyModSlot>;

    Command encode(const Typed& command);
    // Null for a command that is malformed (unknown kind, a value out of range, a non-finite point).
    std::optional<Typed> decode(const Command& command);
}

}
