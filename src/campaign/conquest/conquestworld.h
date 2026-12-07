#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include <glm/vec2.hpp>

#include "conquesteconomy.h"
#include "conquestfactions.h"
#include "conquestwire.h"

namespace conquest {

using NodeId = std::uint32_t;
using FleetId = std::uint32_t;
using PlayerKey = std::uint64_t;

enum class NodeKind { Sun, Station, Planet, Belt, JumpPoint, Moon };
enum class FleetState { Idle, InCombat };

// Map units: the sun is the origin, and 1 is the height of an inner orbit. A node moves on an
// ellipse around its parent (the sun or a planet); a period of 0 keeps it still.
struct Orbit {
    NodeId parent = 0;
    float radiusX = 0, radiusY = 0;
    float phase = 0;
    float period = 0;
};

constexpr float ArriveRange = 0.33f;     // default stopping distance from a node a fleet sails to
// Small bodies are approached closely; planets must be left room for their solid surface.
inline float arriveRange(NodeKind kind) {
    return kind == NodeKind::Station || kind == NodeKind::Moon ? 0.1f : kind == NodeKind::Planet ? 0.2f : ArriveRange;
}
constexpr float EncounterRange = 0.2f;   // loose fleets this close fight each other
constexpr float BodyClearance = 0.05f;   // fleets keep this far off a solid body's surface
constexpr float MapHalfWidth = 2.3f, MapHalfHeight = 1.1f;
constexpr float DiscoverRange = 0.25f;   // a player fleet this close finds a secret base
constexpr float PursuitRange = 0.4f;     // armed fleets chase hostile fleets this close
constexpr float MaxStanding = 100.0f;

struct Node {
    NodeId id;
    std::string name;
    NodeKind kind;
    FactionId owner;
    Orbit orbit;
    glm::vec2 position{0};
    float radius = 0;   // solid bodies (sun, planets) that fleets sail around
    bool trades = false;
    // A secret base is left out of the layout sent to players until one of them finds it.
    bool hidden = false, revealed = false;
    Market market;
};

struct Fleet {
    FleetId id = 0;
    FactionId faction = 0;
    float strength = 0;
    glm::vec2 position{0};
    glm::vec2 heading{0, -1};
    float speed = 0.15f;
    // The node the fleet is stationed at (it keeps its offset while the node orbits); 0 when
    // it is under way or in open space.
    NodeId at = 0;
    glm::vec2 offset{0};
    bool moving = false;
    // While moving: a node being followed as it orbits (0 = sail to destination).
    NodeId follow = 0;
    glm::vec2 destination{0};
    FleetState state = FleetState::Idle;
    // Seconds after a fight during which the fleet cannot be engaged again.
    float grace = 0;
    float restTimer = 0;
    std::optional<PlayerKey> player;
    // Controlled by the world: it patrols, trades and hunts according to its faction's role.
    bool roaming = false;
    // The node it is based at, and the patrol slot that replaces it when it is destroyed.
    NodeId home = 0;
    std::uint32_t slot = 0;
};

// A faction keeps `count` fleets of `strength` based at `home`; losses are replaced over time.
struct PatrolSlot {
    std::uint32_t id;
    FactionId faction;
    float strength;
    NodeId home;
    unsigned count;
};

// Two fleets of different factions met and at least one is a player. Both are locked
// until the combat reports back or the time-out auto-resolves it.
struct PendingCombat {
    std::uint32_t id;
    NodeId node;
    FleetId first, second;
    float remainingSeconds;
};

struct FleetOutcome {
    FleetId fleet;
    float strengthLeft;
};

enum class EventKind { Arrived, Discovered, FleetDestroyed, CombatRequested, CombatResolved };

struct Event {
    std::uint64_t tick;
    EventKind kind;
    FleetId fleet;
    NodeId node;
};

/**
 * Simulation of a solar system: nodes orbiting a sun, fleets sailing freely between them in
 * 2D. It runs only while at least one player fleet exists (players leave the map when they
 * disconnect). Fleets of different factions that meet are auto-resolved by strength,
 * unless a player is involved: then a PendingCombat locks both fleets and the caller
 * plays it out with the combat layer and reports back with completeCombat().
 */
class ConquestWorld {
public:
    explicit ConquestWorld(std::uint32_t seed = 1, float combatTimeoutSeconds = 600.0f);

    // A parent must be added before its children.
    NodeId addNode(std::string name, NodeKind kind, FactionId owner, Orbit orbit = {});
    // Roaming fleets wander between nodes on their own; others only follow orders.
    FleetId addFleet(FactionId faction, float strength, NodeId at, bool roaming = false);
    // Keeps `count` roaming fleets of the faction based at a node; the first ones appear at once.
    void addPatrol(FactionId faction, float strength, NodeId home, unsigned count);
    void setHidden(NodeId node, bool hidden);

    // The player's standing with a major faction (-100..100). Changing it ripples to the
    // factions that like or dislike that faction.
    float standing(PlayerKey player, FactionId faction) const;
    void adjustStanding(PlayerKey player, FactionId faction, float delta);
    // Do these two fleets fight on sight? Friendly and neutral ones leave each other alone.
    bool hostile(const Fleet& a, const Fleet& b) const;
    bool hostileToPlayer(PlayerKey player, FactionId faction) const;

    // A player joins the map docked at a node; leaving removes the fleet entirely.
    FleetId addPlayer(PlayerKey player, float strength, NodeId at);
    void removePlayer(PlayerKey player);
    std::optional<FleetId> playerFleet(PlayerKey player) const;

    // Sails to a node (and with it, as it orbits) or to a point; false if unknown or in combat.
    bool order(FleetId fleet, NodeId destination);
    bool orderTo(FleetId fleet, glm::vec2 point);
    void setStrength(FleetId fleet, float strength);
    // Gives a node a market (docking there lets the player trade).
    void setMarket(NodeId node, const Market& market);
    // Breaks off a pending combat: the player fleet falls back, the opponent is freed.
    bool retreat(std::uint32_t combatId);

    void tick(float seconds);
    bool running() const;
    std::uint64_t tickCount() const { return m_tick; }
    float time() const { return m_time; }

    const std::vector<PendingCombat>& pendingCombats() const { return m_combats; }
    // Applies a played-out combat; fleets left with no strength are removed.
    bool completeCombat(std::uint32_t combatId, const std::vector<FleetOutcome>& outcomes);

    const Fleet* fleet(FleetId id) const;
    const Node* node(NodeId id) const;
    Market* market(NodeId id);
    const std::map<FleetId, Fleet>& fleets() const { return m_fleets; }
    const std::map<NodeId, Node>& nodes() const { return m_nodes; }
    // The closest node other than the sun; 0 if there is none within maxDistance.
    NodeId nearestNode(glm::vec2 point, float maxDistance = 1e9f) const;
    std::vector<Event> takeEvents();

    // Moves bodies and fleets along their courses without any events or decisions; a client
    // replica uses it between server updates.
    void extrapolate(float seconds);

    // Layout: the nodes a player may know of. State: everything that changes while it runs.
    void writeLayout(wire::Writer& out) const;
    void readLayout(wire::Reader& in);
    void writeState(wire::Writer& out, PlayerKey player) const;
    void readState(wire::Reader& in, PlayerKey player);
    // The market of one node travels with the state of the player who is docked there.
    void writeMarket(wire::Writer& out, NodeId node) const;
    void readMarket(wire::Reader& in);

private:
    void updateNodes();
    void advanceFleet(Fleet& fleet, float seconds);
    glm::vec2 outsideBodies(glm::vec2 point) const;
    glm::vec2 steer(glm::vec2 from, glm::vec2 goal, NodeId target) const;
    void arrive(Fleet& fleet);
    void resolveEncounters();
    void autoResolve(FleetId first, FleetId second, NodeId node);
    void removeFleet(FleetId id, NodeId node);
    void unlock(const PendingCombat& combat);
    void emit(EventKind kind, FleetId fleet, NodeId node);
    NodeId chooseDestination(const Fleet& fleet);
    NodeId groupOf(NodeId node) const;
    bool welcome(const Fleet& fleet, const Node& node) const;
    void pursue(Fleet& fleet);
    void discover();
    void replenish();

    std::map<NodeId, Node> m_nodes;
    std::map<FleetId, Fleet> m_fleets;
    std::vector<PendingCombat> m_combats;
    std::vector<Event> m_events;
    std::vector<PatrolSlot> m_slots;
    std::map<PlayerKey, std::map<FactionId, float>> m_standing;
    float m_patrolTimer = 0;
    std::mt19937 m_random;
    float m_combatTimeout;
    float m_marketTimer = 0;
    float m_time = 0;
    NodeId m_nextNode = 1;
    FleetId m_nextFleet = 1;
    std::uint32_t m_nextCombat = 1;
    std::uint64_t m_tick = 0;
};

}
