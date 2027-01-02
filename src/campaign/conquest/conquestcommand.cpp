#include "conquestcommand.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>

#include "equipment/rocketcatalog.h"

namespace conquest::cmd {

namespace {
    std::int32_t wire(std::size_t value) {
        return static_cast<std::int32_t>(std::min<std::size_t>(value, std::numeric_limits<std::int32_t>::max()));
    }
    std::size_t index(std::int32_t value) { return static_cast<std::size_t>(std::max(0, value)); }
    unsigned count(std::int32_t value) { return static_cast<unsigned>(std::max(0, value)); }
}

Command encode(const Typed& command) {
    return std::visit([](const auto& c) -> Command {
        using T = std::decay_t<decltype(c)>;
        if constexpr (std::is_same_v<T, Travel>) return {CommandKind::Travel, static_cast<std::int32_t>(c.node)};
        else if constexpr (std::is_same_v<T, TravelTo>) return {CommandKind::TravelTo, 0, 0, 0, c.point.x, c.point.y};
        else if constexpr (std::is_same_v<T, Dock>) return {CommandKind::Dock};
        else if constexpr (std::is_same_v<T, Undock>) return {CommandKind::Undock};
        else if constexpr (std::is_same_v<T, Buy>) return {CommandKind::Buy, static_cast<std::int32_t>(c.good), wire(c.amount)};
        else if constexpr (std::is_same_v<T, Sell>) return {CommandKind::Sell, static_cast<std::int32_t>(c.good), wire(c.amount)};
        else if constexpr (std::is_same_v<T, BuyShip>) return {CommandKind::BuyShip, c.hull};
        else if constexpr (std::is_same_v<T, SellShip>) return {CommandKind::SellShip, wire(c.ship)};
        else if constexpr (std::is_same_v<T, BuyGear>) return {CommandKind::BuyGear, wire(c.stockIndex), wire(c.forShip)};
        else if constexpr (std::is_same_v<T, SellGear>) return {CommandKind::SellGear, wire(c.inventoryIndex)};
        else if constexpr (std::is_same_v<T, AcceptJob>) return {CommandKind::AcceptJob, static_cast<std::int32_t>(c.job)};
        else if constexpr (std::is_same_v<T, BeginCombat>) return {CommandKind::BeginCombat};
        else if constexpr (std::is_same_v<T, Retreat>) return {CommandKind::Retreat};
        else if constexpr (std::is_same_v<T, AutoResolve>) return {CommandKind::AutoResolve};
        else if constexpr (std::is_same_v<T, Acknowledge>) return {CommandKind::Acknowledge};
        else if constexpr (std::is_same_v<T, DebugEndCombat>) return {CommandKind::DebugEndCombat, c.victory ? 1 : 0};
        else if constexpr (std::is_same_v<T, Intercept>) return {CommandKind::Intercept, static_cast<std::int32_t>(c.target)};
        else if constexpr (std::is_same_v<T, Attack>) return {CommandKind::Attack};
        else if constexpr (std::is_same_v<T, LeaveContact>) return {CommandKind::LeaveContact};
        else if constexpr (std::is_same_v<T, FitGear>) return {CommandKind::FitGear, wire(c.ship), c.slot, wire(c.inventoryIndex)};
        else if constexpr (std::is_same_v<T, UnfitGear>) return {CommandKind::UnfitGear, wire(c.ship), c.slot, c.what};
        else if constexpr (std::is_same_v<T, BuyItems>) return {CommandKind::BuyItems, wire(c.stockIndex), wire(c.count)};
        else if constexpr (std::is_same_v<T, SellItems>) return {CommandKind::SellItems, wire(c.inventoryIndex), wire(c.count)};
        else if constexpr (std::is_same_v<T, AssignParts>) return {CommandKind::AssignParts, wire(c.ship), wire(c.inventoryIndex), c.slot * 4096 + std::min<std::int32_t>(wire(c.count), 4095)};
        else if constexpr (std::is_same_v<T, LoadRockets>) return {CommandKind::LoadRockets, wire(c.ship), wire(c.inventoryIndex), wire(c.count)};
        else if constexpr (std::is_same_v<T, UnloadRockets>) return {CommandKind::UnloadRockets, wire(c.ship), wire(c.stack), wire(c.count)};
        else if constexpr (std::is_same_v<T, AssignCrew>) return {CommandKind::AssignCrew, wire(c.ship), wire(c.reserveIndex), wire(c.station)};
        else if constexpr (std::is_same_v<T, UnassignCrew>) return {CommandKind::UnassignCrew, wire(c.ship), wire(c.crewIndex)};
        else if constexpr (std::is_same_v<T, JoinFaction>) return {CommandKind::JoinFaction};
        else if constexpr (std::is_same_v<T, LeaveFaction>) return {CommandKind::LeaveFaction};
        else if constexpr (std::is_same_v<T, Hire>) return {CommandKind::Hire, wire(c.offerIndex)};
        else if constexpr (std::is_same_v<T, Dismiss>) return {CommandKind::Dismiss, wire(c.ship), wire(c.crewIndex)};
        else if constexpr (std::is_same_v<T, DebugGrant>) return {CommandKind::DebugGrant, static_cast<std::int32_t>(c.credits)};
        else if constexpr (std::is_same_v<T, Options>) return {CommandKind::Options, (c.invulnerable ? 1 : 0) | (c.unlimitedFunds ? 2 : 0)};
        else if constexpr (std::is_same_v<T, Salvage>) return {CommandKind::Salvage};
        else if constexpr (std::is_same_v<T, Claim>) return {CommandKind::Claim};
        else if constexpr (std::is_same_v<T, BuyRocket>) return {CommandKind::BuyRocket, wire(c.ship), c.type, wire(c.count)};
        else if constexpr (std::is_same_v<T, SellRocket>) return {CommandKind::SellRocket, wire(c.ship), wire(c.stack), wire(c.count)};
        else if constexpr (std::is_same_v<T, MoveRocket>) return {CommandKind::MoveRocket, wire(c.ship), wire(c.stack), c.direction};
        else if constexpr (std::is_same_v<T, Demand>) return {CommandKind::Demand, static_cast<std::int32_t>(c.kind)};
        else if constexpr (std::is_same_v<T, RansomCaptives>) return {CommandKind::RansomCaptives, static_cast<std::int32_t>(c.captive), wire(c.count)};
        else if constexpr (std::is_same_v<T, JoinFight>) return {CommandKind::JoinFight, c.assist};
        else if constexpr (std::is_same_v<T, Escort>) return {CommandKind::Escort};
        else if constexpr (std::is_same_v<T, JoinEngagement>) return {CommandKind::JoinEngagement, static_cast<std::int32_t>(c.engagement), c.firstSide ? 0 : 1};
        else if constexpr (std::is_same_v<T, AbandonJob>) return {CommandKind::AbandonJob, static_cast<std::int32_t>(c.job)};
        else if constexpr (std::is_same_v<T, FlyShip>) return {CommandKind::FlyShip, wire(c.ship)};
        else if constexpr (std::is_same_v<T, BuyModSlot>) return {CommandKind::BuyModSlot, wire(c.ship), c.slot};
        else if constexpr (std::is_same_v<T, SetPace>) return {CommandKind::SetPace, wire(c.pace)};
        else return {CommandKind::EndCombat};
    }, command);
}

std::optional<Typed> decode(const Command& command) {
    switch (command.kind) {
    case CommandKind::Travel: return Travel{count(command.a)};
    case CommandKind::TravelTo:
        if (!std::isfinite(command.x) || !std::isfinite(command.y)) return std::nullopt;
        return TravelTo{{command.x, command.y}};
    case CommandKind::Dock: return Dock{};
    case CommandKind::Undock: return Undock{};
    case CommandKind::Buy:
    case CommandKind::Sell:
        if (command.a < 0 || command.a >= static_cast<int>(GoodCount)) return std::nullopt;
        if (command.kind == CommandKind::Buy) return Buy{static_cast<Good>(command.a), count(command.b)};
        return Sell{static_cast<Good>(command.a), count(command.b)};
    case CommandKind::BuyShip:
        if (command.a < 0 || command.a >= static_cast<int>(hullCount())) return std::nullopt;
        return BuyShip{static_cast<std::uint8_t>(command.a)};
    case CommandKind::SellShip: return SellShip{index(command.a)};
    case CommandKind::BuyGear: return BuyGear{index(command.a), index(command.b)};
    case CommandKind::SellGear: return SellGear{index(command.a)};
    case CommandKind::AcceptJob: return AcceptJob{count(command.a)};
    case CommandKind::BeginCombat: return BeginCombat{};
    case CommandKind::Retreat: return Retreat{};
    case CommandKind::AutoResolve: return AutoResolve{};
    case CommandKind::Acknowledge: return Acknowledge{};
    case CommandKind::DebugEndCombat: return DebugEndCombat{command.a != 0};
    case CommandKind::Intercept:
        if (command.a <= 0) return std::nullopt;
        return Intercept{static_cast<FleetId>(command.a)};
    case CommandKind::Attack: return Attack{};
    case CommandKind::LeaveContact: return LeaveContact{};
    case CommandKind::FitGear: return FitGear{index(command.a), command.b, index(command.c)};
    case CommandKind::UnfitGear: return UnfitGear{index(command.a), command.b, command.c};
    case CommandKind::BuyItems: return command.b > 0 ? std::optional<Typed>(BuyItems{index(command.a), count(command.b)}) : std::nullopt;
    case CommandKind::SellItems: return command.b > 0 ? std::optional<Typed>(SellItems{index(command.a), count(command.b)}) : std::nullopt;
    case CommandKind::AssignParts:
        if (command.c < 0 || command.c % 4096 == 0) return std::nullopt;
        return AssignParts{index(command.a), command.c / 4096, index(command.b), static_cast<unsigned>(command.c % 4096)};
    case CommandKind::LoadRockets: return command.c > 0 ? std::optional<Typed>(LoadRockets{index(command.a), index(command.b), count(command.c)}) : std::nullopt;
    case CommandKind::UnloadRockets: return command.c > 0 ? std::optional<Typed>(UnloadRockets{index(command.a), index(command.b), count(command.c)}) : std::nullopt;
    case CommandKind::AssignCrew: return AssignCrew{index(command.a), index(command.b), index(command.c)};
    case CommandKind::UnassignCrew: return UnassignCrew{index(command.a), index(command.b)};
    case CommandKind::JoinFaction: return JoinFaction{};
    case CommandKind::LeaveFaction: return LeaveFaction{};
    case CommandKind::Hire: return Hire{index(command.a)};
    case CommandKind::Dismiss: return Dismiss{index(command.a), index(command.b)};
    case CommandKind::DebugGrant: return DebugGrant{count(command.a)};
    case CommandKind::Options: return Options{(command.a & 1) != 0, (command.a & 2) != 0};
    case CommandKind::Salvage: return Salvage{};
    case CommandKind::Claim: return Claim{};
    case CommandKind::BuyRocket:
        if (command.b < 0 || command.b >= rockets::TypeCount || command.c <= 0) return std::nullopt;
        return BuyRocket{index(command.a), static_cast<std::uint8_t>(command.b), count(command.c)};
    case CommandKind::SellRocket:
        if (command.c <= 0) return std::nullopt;
        return SellRocket{index(command.a), index(command.b), count(command.c)};
    case CommandKind::MoveRocket: return MoveRocket{index(command.a), index(command.b), command.c};
    case CommandKind::Demand:
        // Anything but 0 and 2 has always meant the ransom.
        return Demand{command.a == 2 ? Demand::Kind::Scan : command.a != 0 ? Demand::Kind::Ransom : Demand::Kind::Cargo};
    case CommandKind::RansomCaptives:
        if (command.a <= 0) return std::nullopt;
        return RansomCaptives{static_cast<FactionId>(command.a), count(command.b)};
    case CommandKind::JoinFight:
        if (command.a < 1 || command.a > 3) return std::nullopt;
        return JoinFight{static_cast<std::uint8_t>(command.a)};
    case CommandKind::Escort: return Escort{};
    case CommandKind::JoinEngagement:
        if (command.a <= 0 || (command.b != 0 && command.b != 1)) return std::nullopt;
        return JoinEngagement{static_cast<std::uint32_t>(command.a), command.b == 0};
    case CommandKind::EndCombat: return EndCombat{};
    case CommandKind::AbandonJob: return AbandonJob{count(command.a)};
    case CommandKind::FlyShip: return FlyShip{index(command.a)};
    case CommandKind::SetPace: return SetPace{count(command.a)};
    case CommandKind::BuyModSlot: return BuyModSlot{index(command.a), command.b};
    }
    return std::nullopt;
}

}
