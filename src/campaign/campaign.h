#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "protocol/serverprotocol.h"

/**
 * What a TcpServer hosts around a combat scene: its players, the ships they fly or watch, and
 * the opaque action/status packets of the game on top. Combat stays in src/combat: the campaign
 * builds a CombatSpec, runs it with a CombatRunner and reads the CombatResult; it never reaches
 * into combat internals. Today the only implementation is the Conquest fight arena.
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

    // What the place looks like, sent once to everybody who connects; empty if there is nothing to tell.
    virtual std::vector<std::uint8_t> environment() const { return {}; }

    // A player who connects after the scene started: the ship they take over or watch.
    struct Join {
        EntityId actor;
        bool spectator = false;   // sees the actor's view; their input is ignored
    };
    virtual std::optional<Join> nextJoin() { return std::nullopt; }
    // A player who took over a ship left; true when the campaign keeps the ship in the world.
    virtual bool releasePlayer(EntityId) { return false; }
    // A player whose ship is gone stays connected and sees what viewActor() names, until they get another ship.
    virtual bool staysWithoutShip(EntityId) const { return false; }
};
