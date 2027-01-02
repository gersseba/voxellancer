#ifndef __EMSCRIPTEN__

#include "conquestreplica.h"

#include <limits>

#include "conquestcommand.h"

namespace conquest {

ConquestReplica::ConquestReplica(CommandSink send): ConquestSession(ReplicaTag{}), m_send(std::move(send)) {}

bool ConquestReplica::send(const cmd::Typed& command) const {
    m_send(cmd::encode(command));
    return true;
}

void ConquestReplica::advanceWorld(float deltaSeconds) {
    m_world.extrapolate(deltaSeconds);
}

bool ConquestReplica::travel(NodeId destination) {
    return send(cmd::Travel{destination});
}

bool ConquestReplica::travelTo(glm::vec2 point) {
    return send(cmd::TravelTo{point});
}

bool ConquestReplica::intercept(FleetId target) {
    return send(cmd::Intercept{target});
}

bool ConquestReplica::joinEngagement(std::uint32_t engagement, bool firstSide) {
    if (engagement == 0 || engagement > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
        return false;
    return send(cmd::JoinEngagement{engagement, firstSide});
}

bool ConquestReplica::attackContact() {
    return send(cmd::Attack{});
}

bool ConquestReplica::scanContact() {
    return send(cmd::Demand{cmd::Demand::Kind::Scan});
}

bool ConquestReplica::demandContact(bool ransom) {
    return send(cmd::Demand{ransom ? cmd::Demand::Kind::Ransom : cmd::Demand::Kind::Cargo});
}

void ConquestReplica::leaveContact() {
    send(cmd::LeaveContact{});
}

bool ConquestReplica::dock() {
    return send(cmd::Dock{});
}

void ConquestReplica::undock() {
    send(cmd::Undock{});
}

bool ConquestReplica::ransomCaptives(FactionId captive, unsigned count) {
    return send(cmd::RansomCaptives{captive, count});
}

bool ConquestReplica::buy(Good good, unsigned amount) {
    return send(cmd::Buy{good, amount});
}

bool ConquestReplica::sell(Good good, unsigned amount) {
    return send(cmd::Sell{good, amount});
}

bool ConquestReplica::buyShip(std::uint8_t hull) {
    return send(cmd::BuyShip{hull});
}

bool ConquestReplica::sellShip(std::size_t index) {
    return send(cmd::SellShip{index});
}

bool ConquestReplica::buyRocket(std::size_t ship, std::uint8_t type, unsigned count) {
    return send(cmd::BuyRocket{ship, type, count});
}

bool ConquestReplica::sellRocket(std::size_t ship, std::size_t stack, unsigned count) {
    return send(cmd::SellRocket{ship, stack, count});
}

bool ConquestReplica::moveRocket(std::size_t ship, std::size_t stack, int direction) {
    return send(cmd::MoveRocket{ship, stack, direction});
}

bool ConquestReplica::buyGear(std::size_t stockIndex, std::size_t forShip) {
    return send(cmd::BuyGear{stockIndex, forShip});
}

bool ConquestReplica::sellGear(std::size_t inventoryIndex) {
    return send(cmd::SellGear{inventoryIndex});
}

bool ConquestReplica::fitGear(std::size_t ship, int slot, std::size_t inventoryIndex) {
    return send(cmd::FitGear{ship, slot, inventoryIndex});
}

bool ConquestReplica::unfitGear(std::size_t ship, int slot, int what) {
    return send(cmd::UnfitGear{ship, slot, what});
}

bool ConquestReplica::buyModSlot(std::size_t ship, int slot) { return send(cmd::BuyModSlot{ship, slot}); }

bool ConquestReplica::buyItems(std::size_t stockIndex, unsigned count) { return send(cmd::BuyItems{stockIndex, count}); }

bool ConquestReplica::sellItems(std::size_t inventoryIndex, unsigned count) { return send(cmd::SellItems{inventoryIndex, count}); }

bool ConquestReplica::assignParts(std::size_t ship, int slot, std::size_t inventoryIndex, unsigned count) {
    return send(cmd::AssignParts{ship, slot, inventoryIndex, count});
}

bool ConquestReplica::loadRockets(std::size_t ship, std::size_t inventoryIndex, unsigned count) {
    return send(cmd::LoadRockets{ship, inventoryIndex, count});
}

bool ConquestReplica::assignCrew(std::size_t ship, std::size_t reserveIndex, std::size_t station) {
    return send(cmd::AssignCrew{ship, reserveIndex, station});
}

bool ConquestReplica::unassignCrew(std::size_t ship, std::size_t crewIndex) {
    return send(cmd::UnassignCrew{ship, crewIndex});
}

bool ConquestReplica::unloadRockets(std::size_t ship, std::size_t stack, unsigned count) {
    return send(cmd::UnloadRockets{ship, stack, count});
}

bool ConquestReplica::acceptJob(std::uint32_t id) {
    return send(cmd::AcceptJob{id});
}

bool ConquestReplica::abandonJob(std::uint32_t id) {
    return send(cmd::AbandonJob{id});
}

bool ConquestReplica::flyShip(std::size_t ship) {
    return send(cmd::FlyShip{ship});
}

void ConquestReplica::setPace(unsigned pace) {
    send(cmd::SetPace{pace});
}

bool ConquestReplica::escortContact() {
    return send(cmd::Escort{});
}

void ConquestReplica::beginCombat() {
    send(cmd::BeginCombat{});
}

void ConquestReplica::debugEndCombat(bool victory) {
    send(cmd::DebugEndCombat{victory});
}

void ConquestReplica::requestEndCombat() {
    if (canEndCombat()) send(cmd::EndCombat{});
}

void ConquestReplica::setOptions(bool invulnerable, bool unlimitedFunds) {
    const std::int32_t flags = (invulnerable ? 1 : 0) | (unlimitedFunds ? 2 : 0);
    if (m_sentOptions != flags && send(cmd::Options{invulnerable, unlimitedFunds})) m_sentOptions = flags;
}

void ConquestReplica::debugGrant(std::uint32_t credits) {
    send(cmd::DebugGrant{credits});
}

void ConquestReplica::retreat() {
    send(cmd::Retreat{});
    if (m_mode == Mode::Briefing) m_mode = Mode::Map;
}

void ConquestReplica::autoResolve() {
    send(cmd::AutoResolve{});
}

void ConquestReplica::acknowledge() {
    send(cmd::Acknowledge{});
    if (m_mode == Mode::Report) m_mode = Mode::Map;
}

bool ConquestReplica::joinFaction() { return send(cmd::JoinFaction{}); }
bool ConquestReplica::leaveFaction() { return send(cmd::LeaveFaction{}); }

bool ConquestReplica::hire(std::size_t offerIndex) {
    return send(cmd::Hire{offerIndex});
}

bool ConquestReplica::dismiss(std::size_t ship, std::size_t crewIndex) {
    return send(cmd::Dismiss{ship, crewIndex});
}

bool ConquestReplica::salvage() {
    return send(cmd::Salvage{});
}

bool ConquestReplica::claim() {
    return send(cmd::Claim{});
}

}

#endif
