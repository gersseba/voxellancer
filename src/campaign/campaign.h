#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "protocol/serverprotocol.h"

/**
 * Everything around combat: the persistent state of a game (route, economy, ship
 * loadouts, a simulated solar system, ...). A server hosts one game: one Campaign, its
 * connected players, and combat missions started on demand. Variants live in their own
 * folders (campaign/contracts, later campaign/conquest) and may be turn based (update()
 * does little) or live (update() advances a simulation). Combat stays in src/combat:
 * the campaign builds a CombatSpec, runs it with a CombatRunner and reads the
 * CombatResult; it never reaches into combat internals.
 */
class Campaign {
public:
    using EntityId = voxellancer::protocol::EntityId;
    virtual ~Campaign() = default;

    // Advances once per server poll.
    virtual void update() = 0;
    virtual bool contains(EntityId player) const = 0;
    virtual void removePlayer(EntityId player) = 0;
    // True while a combat scene is running and players may fly and shoot.
    virtual bool combatActive() const = 0;
    // The ship a player flies and the ship their camera follows; invalid if none.
    virtual EntityId controlledActor(EntityId player) const = 0;
    virtual EntityId viewActor(EntityId player) const = 0;
    virtual bool isHostile(EntityId actor) const = 0;
    // Handles an opaque action packet from a player. Returns false if it is malformed.
    // Ships whose content changed and must be re-sent to clients are appended to refresh.
    virtual bool handleAction(EntityId player, const std::uint8_t* packet, std::size_t size,
        std::vector<EntityId>& refresh) = 0;
    // Opaque authoritative status for the player; sent to the client whenever it changes.
    virtual std::vector<std::uint8_t> statusPacket(EntityId player) const = 0;

    // A player who connects after the scene started: the ship they take over or watch.
    struct Join {
        EntityId actor;
        bool spectator = false;   // sees the actor's view; their input is ignored
    };
    virtual std::optional<Join> nextJoin() { return std::nullopt; }
    // A player who took over a ship left; true when the campaign keeps the ship in the world.
    virtual bool releasePlayer(EntityId) { return false; }
};
