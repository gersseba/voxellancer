#pragma once

#ifndef __EMSCRIPTEN__

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "conquesteconomy.h"
#include "conquestloadout.h"
#include "equipment/rocketbay.h"

namespace conquest {

/**
 * One running conquest fight as the campaign sees it. The campaign starts it with a plan, keeps feeding it
 * while it runs (fleets that pass by, players who join late, a request to end it) and reads the outcome when
 * it is finished. It never touches the combat world: the instance may live in this process (ConquestArena)
 * or in a process of its own (RemoteCombatInstance), so everything here is either a message to the fight
 * or a read of its latest reported state. Crews stay with the campaign: a fight gets a Force and reports which
 * stations were destroyed.
 */
class CombatInstance {
public:
    enum class Role { Wingman, Spectator, Fleet };

    virtual ~CombatInstance() = default;

    // Where a player connects to fly the fight.
    virtual std::uint16_t port() const = 0;
    // Call regularly; `elapsedSeconds` is real time.
    virtual void update(float elapsedSeconds) = 0;

    // True a moment after the fight ended, so the player still sees the last shots land.
    virtual bool finished() const = 0;
    // The player never joined; nothing was fought.
    virtual bool neverJoined() const = 0;
    virtual bool running() const = 0;
    // Ends the fight now with a fixed result (testing only).
    virtual void forceResult(bool victory) = 0;
    // The player ended the fight: the state at that moment is reported and the enemy party counts as defeated.
    virtual void abort() = 0;

    // The outcome. Valid once finished() is true; the report is about the player's fleet.
    virtual bool flagshipAlive() const = 0;
    // The player has a ship: the flagship, or the wingman they took over after losing it.
    virtual bool playerFlying() const = 0;
    virtual unsigned alliesSurvived() const = 0;
    virtual unsigned hostilesRemaining() const = 0;
    virtual FleetReport fleetReport() const = 0;

    // Fleets of the world that join a running fight: friendly ones fly beside the player under AI, hostile
    // ones arrive from beyond the arena. The returned number identifies the fleet for alliesAlive().
    virtual std::size_t addAllies(const Force& fleet) = 0;
    virtual std::vector<bool> alliesAlive(std::size_t fleet) const = 0;
    virtual void addHostiles(const Force& ships) = 0;

    // Other players can join a running fight. A guest is announced here first and then connects to the
    // port; guests are served in the order they were added. An instance that lives elsewhere accepts a
    // guest on the strength of its latest report and drops it (guestGone) if the fight cannot take it.
    virtual bool wingmanFree() const = 0;
    virtual std::optional<std::size_t> addGuest(Role role, const Force& fleet = Force()) = 0;
    virtual std::size_t pendingGuests() const = 0;
    // The guest has left the fight, or lost the wingman they flew. Who came with a fleet stays until the fight is
    // over, also without their flagship; spectators always do.
    virtual bool guestGone(std::size_t guest) const = 0;
    virtual FleetReport guestReport(std::size_t guest) const = 0;
};

}

#endif
