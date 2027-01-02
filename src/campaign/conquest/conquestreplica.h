#pragma once

#ifndef __EMSCRIPTEN__

#include <cstdint>
#include <functional>
#include <optional>

#include "conquestcommand.h"
#include "conquestsession.h"

namespace conquest {

/**
 * The player's view of a campaign that runs on a server. It shows the state the server sends
 * (readLayout/readState) and runs none of the rules: every action the player takes is encoded as a
 * typed command and handed to the sink, and the answer is the next state. The only local
 * prediction is the mode change that makes a button press feel immediate.
 */
class ConquestReplica : public ConquestSession {
public:
    using CommandSink = std::function<void(const Command&)>;
    explicit ConquestReplica(CommandSink send);

    bool execute(const Command&) override { return false; }
    bool travel(NodeId destination) override;
    bool travelTo(glm::vec2 point) override;
    bool intercept(FleetId target) override;
    bool joinEngagement(std::uint32_t engagement, bool firstSide) override;
    bool attackContact() override;
    bool scanContact() override;
    bool demandContact(bool ransom) override;
    void leaveContact() override;
    bool dock() override;
    void undock() override;
    bool ransomCaptives(FactionId captive, unsigned count) override;
    bool buy(Good good, unsigned amount) override;
    bool sell(Good good, unsigned amount) override;
    bool buyShip(std::uint8_t hull) override;
    bool sellShip(std::size_t index) override;
    bool buyRocket(std::size_t ship, std::uint8_t type, unsigned count) override;
    bool sellRocket(std::size_t ship, std::size_t stack, unsigned count) override;
    bool moveRocket(std::size_t ship, std::size_t stack, int direction) override;
    bool buyGear(std::size_t stockIndex, std::size_t forShip = 0) override;
    bool sellGear(std::size_t inventoryIndex) override;
    bool fitGear(std::size_t ship, int slot, std::size_t inventoryIndex) override;
    bool unfitGear(std::size_t ship, int slot, int what) override;
    bool buyModSlot(std::size_t ship, int slot) override;
    bool buyItems(std::size_t stockIndex, unsigned count) override;
    bool sellItems(std::size_t inventoryIndex, unsigned count) override;
    bool assignParts(std::size_t ship, int slot, std::size_t inventoryIndex, unsigned count) override;
    bool loadRockets(std::size_t ship, std::size_t inventoryIndex, unsigned count) override;
    bool unloadRockets(std::size_t ship, std::size_t stack, unsigned count) override;
    bool assignCrew(std::size_t ship, std::size_t reserveIndex, std::size_t station = NoStation) override;
    bool unassignCrew(std::size_t ship, std::size_t crewIndex) override;
    bool acceptJob(std::uint32_t id) override;
    bool abandonJob(std::uint32_t id) override;
    bool flyShip(std::size_t ship) override;
    void setPace(unsigned pace) override;
    bool escortContact() override;
    void beginCombat() override;
    void debugEndCombat(bool victory) override;
    void requestEndCombat() override;
    void setOptions(bool invulnerable, bool unlimitedFunds) override;
    void debugGrant(std::uint32_t credits) override;
    void retreat() override;
    void autoResolve() override;
    void acknowledge() override;
    bool hire(std::size_t offerIndex) override;
    bool joinFaction() override;
    bool leaveFaction() override;
    bool dismiss(std::size_t ship, std::size_t crewIndex) override;
    bool salvage() override;
    bool claim() override;

protected:
    void advanceWorld(float deltaSeconds) override;

private:
    bool send(const cmd::Typed& command) const;

    CommandSink m_send;
    std::optional<std::int32_t> m_sentOptions;
};

}

#endif
