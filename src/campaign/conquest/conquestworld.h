#pragma once

#include <cstdint>
#include <glm/geometric.hpp>
#include <deque>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "conquestbase.h"
#include "conquestbiome.h"
#include "conquestbattle.h"
#include "conquestfleet.h"

#include <glm/vec2.hpp>

#include "conquesteconomy.h"
#include "conquestfactions.h"
#include "conquestwire.h"

namespace conquest {

using NodeId = std::uint32_t;
using FleetId = std::uint32_t;
using PlayerKey = std::uint64_t;

enum class NodeKind { Sun, Station, Planet, Belt, JumpPoint, Moon, Wreck, Biome };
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
    return kind == NodeKind::Station || kind == NodeKind::Moon || kind == NodeKind::Wreck ? 0.1f : kind == NodeKind::Planet ? 0.05f : ArriveRange;
}
constexpr float EncounterRange = 0.2f;   // loose fleets this close fight each other
constexpr float BodyClearance = 0.05f;   // fleets keep this far off a solid body's surface
constexpr float MapHalfWidth = 19.0f, MapHalfHeight = 10.0f;
constexpr float DiscoverRange = 0.25f;   // a player fleet this close finds a secret base
constexpr float PursuitRange = 0.4f;     // armed fleets chase hostile fleets this close
constexpr float MaxStanding = 100.0f;
// Hostile or friendly acts reach a faction's enemies and friends at this share of their strength.
constexpr float TransitiveShare = 0.3f;
// Leaving a faction keeps this much of the reputation the player had before joining.
constexpr float LeaveRetention = 0.5f;
constexpr float InteractRange = 0.09f;   // a fleet that sails up to another this close can talk to it
constexpr float DockSeconds = 4.0f;      // how long a fleet takes to dock at a base

struct Node {
    NodeId id;
    std::string name;
    NodeKind kind;
    FactionId owner;
    Orbit orbit;
    glm::vec2 position{0};
    float radius = 0;   // solid bodies (sun, planets) that fleets sail around
    // Where fleets dock: a planet's landing dock sits on the side facing the sun (the origin), so it
    // swings around the planet as it orbits; every other node is docked at its centre.
    glm::vec2 dockPoint() const {
        const float distance = glm::length(position);
        if (kind != NodeKind::Planet || distance < 1e-4f) return position;
        return position - position / distance * (radius + BodyClearance + 0.01f);
    }
    // A biome covers the circle of `extent` around its position; a planet's `look` picks its palette on the map.
    BiomeType biome = BiomeType::None;
    float extent = 0;
    std::uint8_t look = 0;
    bool trades = false;
    // A secret base is left out of the layout sent to players until one of them finds it.
    bool hidden = false, revealed = false;
    BaseType base = BaseType::Outpost;
    Market market;
    // Crime nearby: raids raise it, it fades with time, and police are drawn to hot bases.
    float heat = 0;
    // The garrison rating that defends the base in a siege; it recovers after losses.
    float defense = 0;
    // A wreck can be salvaged once.
    bool looted = false;
    // A base the player took over: `holder` owns it (owner is PlayerFaction) and `formerOwner`
    // still decides what it stocks and who garrisons it.
    PlayerKey holder = 0;
    FactionId formerOwner = 0;
    // Who built the base. A neutral base lost to an evil faction goes back to this owner when a good faction retakes it.
    FactionId rightful = 0;
    // Rough economy state, advanced by ConquestWorld::economyStep: how well supply arrives (1 = freely,
    // falls under blockade and lost convoys), how long hostile ships have sat at the base, how strained the
    // base is (0..1, drives prices and the response of police, traders and the military), for how long it has
    // been strained, and (yards and military bases) how well supplied its workshops are.
    float routeHealth = 1.0f, blockadeTime = 0, pressure = 0, strainedFor = 0, readiness = 1.0f;
    bool blockaded = false;
    // The good the base lacks most, for the news and the price overlay.
    Good worst = Good::Food;
};

enum class Mission : std::uint8_t { None, Strike, Assault };

// A fleet this notorious has a bounty on it, and its pilots fly one rank better.
constexpr float BountyNotoriety = 3.0f;

struct Fleet {
    FleetId id = 0;
    FactionId faction = 0;
    // The ships and, derived from them, the rating that stands for the fleet's strength.
    FleetShips ships;
    float strength = 0;
    glm::vec2 position{0};
    glm::vec2 heading{0, -1};
    // Top speed, and the speed the fleet currently flies at (it accelerates and brakes gradually).
    float speed = 0.15f;
    float current = 0;
    // The player's crew slows the fleet when it lacks navigators (1 = no effect).
    float pace = 1.0f;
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
    // A fleet at a base docks for DockSeconds (dockProgress 0..1, still visible and reachable);
    // once docked it is out of sight and cannot be engaged until it undocks.
    float dockProgress = 0;
    bool docked = false;
    // A fleet this one is sailing up to (0 = none).
    FleetId chase = 0;
    std::optional<PlayerKey> player;
    // Controlled by the world: it patrols, trades and hunts according to its faction's role.
    bool roaming = false;
    // The node it is based at, and the patrol slot that replaces it when it is destroyed.
    NodeId home = 0;
    std::uint32_t slot = 0;
    // Part of a military operation against `missionTarget`; such a fleet does not roam.
    Mission mission = Mission::None;
    NodeId missionTarget = 0;
    // A convoy's load (a lot taken from the base it left), where it is bound, and how notorious the fleet has
    // become by blockading and robbing (it makes a bounty for whoever destroys it).
    Good cargoGood = Good::Ore;
    unsigned cargo = 0;
    NodeId bound = 0;
    float notoriety = 0;
    // Escorting: the fleet this one guards (it keeps its place `guardSlot` beside it and joins every fight
    // it is in), the fight it is heading for or is fighting in (0 = none), and whether this is the
    // convoy of a player's escort job.
    FleetId guard = 0;
    glm::vec2 guardSlot{0};
    std::uint32_t joining = 0, engagement = 0;
    bool ward = false;
};

// A line of the world's news feed.
struct NewsItem {
    float time;
    std::string text;
    // The base it is about (0 = none); the bar lists the news of its own base first.
    NodeId node = 0;
};

constexpr float EconomyStepSeconds = 25.0f;   // one "month" of the rough economy
constexpr float BlockadeGraceSeconds = 75.0f; // hostile ships must sit this long at a base before it feels it
constexpr float EscalationSeconds = 600.0f;   // the military only steps in after a base has been strained this long
constexpr float ProductionFloor = 0.2f;       // a producing base never falls below this share of its output
constexpr unsigned ConvoyLot = 10;            // what a convoy carries per trip

// A strike (against a criminal base, after a run of raids) or an assault (against a base of a
// rival faction at war) by the military fleets of one major faction.
struct Operation {
    std::uint32_t id;
    Mission kind;
    FactionId attacker;   // major faction
    NodeId target;
    std::vector<FleetId> fleets;
    float elapsed = 0;
    float arrivedFor = 0;
};

constexpr float MaxHeat = 100.0f;
constexpr float RaidHeat = 25.0f;
constexpr float PlunderSeconds = 120.0f;   // a robbed fleet cannot be engaged again for this long
constexpr float HeatDecayPerSecond = 0.4f;
constexpr float PoliceHeat = 20.0f;      // police go and look at bases at least this hot
constexpr unsigned StrikeRaids = 3;      // raids on one faction before it strikes back
constexpr float StrategyCheckSeconds = 15.0f;
constexpr float TreatyChance = 0.012f;    // per pair and check, that a faction pair reconsiders its diplomacy
constexpr float CeasefireRelation = -10.0f;
constexpr float OperationCooldown = 300.0f;
constexpr std::size_t NewsLimit = 6;
constexpr std::size_t EconomyNewsLimit = 40;
// Every major faction pays for its new fleets from a treasury that its bases fill.
constexpr float StartTreasury = 60.0f;
constexpr float MaxTreasury = 150.0f;
constexpr float CostPerRating = 5.0f;       // treasury a fleet costs per point of rating
constexpr float HomeFleetCost = 90.0f;     // the most a home fleet costs to rebuild
constexpr float LootShare = 0.5f;           // part of a beaten fleet's rating that raiders take as loot
constexpr float ExhaustedTreasury = 4.0f;   // a lawful faction this poor ends its wars
constexpr float MaxAwaySeconds = 600.0f; // the most time a world that was idle makes up for
constexpr float CatchUpStepSeconds = 1.0f;
// Treasury income per second of a base, by kind.
inline float baseIncome(NodeKind kind) {
    switch (kind) {
    case NodeKind::Planet: return 0.01f;
    case NodeKind::Station: return 0.006f;
    case NodeKind::Moon: return 0.002f;
    case NodeKind::Belt: return 0.003f;
    default: return 0.0f;
    }
}

// What happened since the world was created; the balance harness reads it.
// The diplomatic state between two factions that are free to choose one.
enum class Treaty : std::uint8_t { War, Peace, Trade, Alliance };
const char* treatyName(Treaty treaty);
// How hostile or friendly the state is as a relation value.
float treatyRelation(Treaty treaty);
Treaty treatyOfRelation(float value);

struct Stats {
    unsigned battles = 0, fleetsLost = 0, fleetsBuilt = 0, raids = 0, strikes = 0, assaults = 0;
    unsigned captures = 0, wars = 0, ceasefires = 0, rebuildsDelayed = 0;
};

// A faction keeps `count` fleets of ships worth `budget` rating based at `home`; losses are
// replaced over time with freshly composed fleets.
struct PatrolSlot {
    std::uint32_t id;
    FactionId faction;
    float budget;
    NodeId home;
    unsigned count;
};

// Two fleets of different factions met and at least one is a player. Both are locked
// until the combat reports back or the time-out auto-resolves it.
struct CombatJoiner {
    FleetId fleet;
    // Which of the two fleets it fights beside, and whether the played fight has been told about it.
    bool withFirst;
    bool told = false;
};
struct PendingCombat {
    std::uint32_t id;
    NodeId node;
    FleetId first, second;
    float remainingSeconds;
    glm::vec2 position{0};
    // Fleets that came by and took a side. Hostile ones are merged into the opposing fleet; friendly
    // ones fight on and report back with the combat's outcomes.
    std::vector<CombatJoiner> joiners;
    // Ships of merged hostile fleets that the played fight has not been told about yet.
    unsigned hostileArrivals = 0;
    std::vector<FleetShips> pendingHostiles;
};

// A fight between fleets of the world, played out in ticks (LiveBattle) while the world runs. Fleets
// that come by can join either side; the survivors of a fleet stay in the world, the rest are gone.
struct EngagementMember {
    FleetId fleet;
    std::size_t begin = 0, count = 0;
    FleetShips before;
};
struct Engagement {
    std::uint32_t id = 0;
    NodeId node = 0;
    glm::vec2 position{0};
    std::vector<EngagementMember> sides[2];
    // What the leading fleet of each side was when the fight began, for the raid and loot rules.
    Fleet leads[2];
    LiveBattle battle;
    float tickTimer = 0;
};

// The convoy a player has been asked to escort: it waits near the base (the player has `timer` seconds
// to take it on), then sails to its destination with the player alongside.
enum class EscortState : std::uint8_t { Waiting, Underway };
struct EscortMission {
    PlayerKey player = 0;
    FleetId ward = 0;
    NodeId from = 0, to = 0;
    EscortState state = EscortState::Waiting;
    float timer = 0;     // Waiting: time left to take the convoy on
    float outside = 0;   // Underway: time spent too far from the convoy
};
constexpr float EscortWaitSeconds = 180.0f;
constexpr float EscortRange = 0.10f;          // the player must stay this close to the convoy
constexpr float EscortSlackSeconds = 45.0f;   // and may stray for this long altogether
constexpr float JoinSightRange = 0.3f;        // armed fleets this close to a fight head for it
constexpr float JoinRange = 0.06f;            // and take part once this close
constexpr unsigned MaxJoinersPerSide = 3;
constexpr float MaxEngagementSeconds = 240.0f;

// What is left of a fleet after a played combat; a fleet without ships is destroyed.
struct FleetOutcome {
    FleetId fleet;
    FleetShips ships;
};

// The escort events carry the player's fleet in `fleet`, the ward in `other` and the destination in `node`.
enum class EventKind { Arrived, Discovered, FleetDestroyed, CombatRequested, CombatResolved, Contact,
    EscortStarted, EscortAborted, EscortFailed, EscortCompleted };

struct Event {
    std::uint64_t tick;
    EventKind kind;
    FleetId fleet;
    NodeId node;
    // Contact: the fleet that was reached.
    FleetId other = 0;
};

/**
 * Simulation of a solar system: nodes orbiting a sun, fleets sailing freely between them in
 * 2D. It runs only while at least one player fleet exists (players leave the map when they
 * disconnect). Fleets of different factions that meet are auto-resolved by `resolveBattle`,
 * unless a player is involved: then a PendingCombat locks both fleets and the caller
 * plays it out with the combat layer and reports back with completeCombat().
 */
class ConquestWorld {
public:
    explicit ConquestWorld(std::uint32_t seed = 1, float combatTimeoutSeconds = 600.0f);

    // A parent must be added before its children.
    NodeId addNode(std::string name, NodeKind kind, FactionId owner, Orbit orbit = {});
    // Roaming fleets wander between nodes on their own; others only follow orders.
    FleetId addFleet(FactionId faction, FleetShips ships, NodeId at, bool roaming = false);
    // Keeps `count` roaming fleets of the faction based at a node; the first ones appear at once. A fleet with a
    // budget of CapitalFleetBudget or more is a home fleet: it guards its base and goes nowhere.
    // The first fleets are free; replacements cost their rating from the faction's treasury.
    void addPatrol(FactionId faction, float budget, NodeId home, unsigned count, bool free = true);
    void setHidden(NodeId node, bool hidden);
    void setBase(NodeId node, BaseType base);
    // Planets differ in size and look; a biome is a region of the given radius around its node.
    // Hands a base to the attacker; a good faction retaking a neutral base returns it to its builder instead.
    void capture(NodeId node, FactionId attacker);
    void setPlanet(NodeId node, float radius, std::uint8_t look);
    void setBiome(NodeId node, BiomeType type, float extent, std::uint8_t look = 0);
    // The combined effect of the biomes at a point on a fleet with these ships.
    // The biome a place lies in; the smallest one where several overlap.
    const Node* biomeNodeAt(glm::vec2 point) const;
    BiomeType biomeTypeAt(glm::vec2 point) const;
    BiomeEffect biomeAt(glm::vec2 point, const FleetShips& ships) const;
    // The share of its normal range at which something at this point can be seen.
    float concealmentAt(glm::vec2 point) const;
    void setLooted(NodeId node);
    // The player robbed a fleet without destroying it: it is left alone for a while, and a lawful victim heats up
    // the area (the police take notice).
    void plunder(FleetId fleet);
    // The player took a convoy's load.
    void takeCargo(FleetId fleet);

    // The player's fleet storms a base it sits at. Its defenders (idle fleets of the owner and
    // the garrison) fight `attackers`; on a win the base is the player's. `health` is what is
    // left of each attacker; `destroyed` are the defenders' ships that were lost.
    struct Claim {
        bool won = false;
        std::vector<float> health;
        FleetShips destroyed;
    };
    bool canClaim(PlayerKey player, NodeId node) const;
    Claim claimBase(PlayerKey player, NodeId node, const BattleSide& attackers);
    // The base a player holds pays its tax per year; this is the yearly sum.
    std::uint32_t incomeOf(PlayerKey player) const;

    // The relation between two factions: the fixed one, or the value of the treaty they currently
    // have when they are free to choose. Fleets and bases react to this, not to factionRelation().
    float relation(FactionId a, FactionId b) const;
    void setRelation(FactionId a, FactionId b, float value);
    // Only the good majors, and the Rogues with the Syndicate, have a choice; every other pair is fixed.
    Treaty treaty(FactionId a, FactionId b) const;
    void setTreaty(FactionId a, FactionId b, Treaty treaty);
    bool atWar(FactionId a, FactionId b) const { return hostileValue(relation(a, b)); }
    // Raids a criminal faction has made on a major faction since that faction last struck back.
    unsigned raids(FactionId criminal, FactionId victim) const;
    const std::vector<Operation>& operations() const { return m_operations; }
    const std::deque<NewsItem>& news() const { return m_news; }
    // The economy's own feed: blockades, shortages, convoys lost; the newest last.
    const std::deque<NewsItem>& economyNews() const { return m_economyNews; }
    // Why the prices of a base are off: a short text per cause (empty when all is well).
    std::vector<std::string> strainCauses(NodeId node) const;
    // Runs the strategists now instead of at their next check.
    void think();
    // The money a major faction has for new fleets (never negative).
    float treasury(FactionId faction) const;
    void setTreasury(FactionId faction, float value);
    const Stats& stats() const { return m_stats; }

    // The player's standing with a major faction (-100..100). Changing it ripples to the
    // factions that like or dislike that faction.
    float standing(PlayerKey player, FactionId faction) const;
    void adjustStanding(PlayerKey player, FactionId faction, float delta);
    // While a player is a member, standing follows the faction's diplomacy and the player's own record is frozen.
    FactionId member(PlayerKey player) const;
    void joinFaction(PlayerKey player, FactionId faction);
    void leaveFaction(PlayerKey player);
    // Do these two fleets fight on sight? Friendly and neutral ones leave each other alone.
    bool hostile(const Fleet& a, const Fleet& b) const;
    bool hostileToPlayer(PlayerKey player, FactionId faction) const;

    // A player joins the map docked at a node; leaving removes the fleet entirely.
    FleetId addPlayer(PlayerKey player, FleetShips ships, NodeId at);
    void removePlayer(PlayerKey player);
    std::optional<FleetId> playerFleet(PlayerKey player) const;

    // Sails to a node (and with it, as it orbits) or to a point; false if unknown or in combat.
    bool order(FleetId fleet, NodeId destination);
    bool orderTo(FleetId fleet, glm::vec2 point);
    // Sails up to another fleet and follows it; a Contact event fires on arrival. False if the
    // target cannot be reached (docked, in combat, itself, unknown).
    bool orderFleet(FleetId fleet, FleetId target);
    // A player fleet attacks another one: both are locked in a pending combat. False if either
    // is busy or the target is docked.
    bool engage(FleetId attacker, FleetId target);
    // Orders a fleet to guard another: it follows it and fights wherever it fights. 0 stops guarding.
    bool guard(FleetId guard, FleetId ward);
    // A player's escort job: a convoy of the base's faction waits outside `from` bound for `to`.
    FleetId spawnWard(PlayerKey player, NodeId from, NodeId to);
    // Converts a live AI engagement into a played fight, with the player's fleet joining either side.
    bool joinEngagement(FleetId player, std::uint32_t engagement, bool firstSide);
    // The player reached the convoy and takes it on: it sails off and the player must stay with it.
    bool startEscort(PlayerKey player);
    // The player gives the job up (or leaves the map); the convoy carries on alone.
    void abortEscort(PlayerKey player, bool failed = false);
    const EscortMission* escort(PlayerKey player) const;
    bool hostileFleets(const Fleet& a, const Fleet& b) const;
    const std::vector<Engagement>& engagements() const { return m_engagements; }
    // The played fight is still on: its time-out starts again.
    void keepCombat(std::uint32_t combatId);
    // Fleets that joined a played fight since it was last asked: hostile ones as the ships to spawn, and
    // friendly ones by fleet.
    std::vector<FleetShips> takeHostileArrivals(std::uint32_t combatId);
    std::vector<FleetId> takeFriendlyArrivals(std::uint32_t combatId);
    void setShips(FleetId fleet, FleetShips ships);
    void setPace(FleetId fleet, float pace);
    // Gives a node a market (docking there lets the player trade).
    void setMarket(NodeId node, const Market& market);
    // Breaks off a pending combat: the player fleet falls back, the opponent is freed.
    bool retreat(std::uint32_t combatId);

    void tick(float seconds);
    // Plays `seconds` (at most MaxAwaySeconds) in coarse steps even though nobody is on the
    // map; used when a saved world is picked up again.
    void catchUp(float seconds);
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

    // Everything of the world except its layout and the player fleets, for the save file. A save
    // is loaded into a world that was built the same way (same nodes and ids); false if it
    // does not fit, which leaves the world half loaded and to be discarded.
    void save(wire::Writer& out) const;
    bool load(wire::Reader& in);

private:
    void advance(float seconds);
    void economyStep();
    void loadConvoy(Fleet& fleet);
    void unloadConvoy(Fleet& fleet, NodeId node);
    void economyReport(NodeId node, std::string text);
    void earn(float seconds);
    void updateNodes();
    void advanceFleet(Fleet& fleet, float seconds);
    glm::vec2 outsideBodies(glm::vec2 point) const;
    glm::vec2 steer(glm::vec2 from, glm::vec2 goal, NodeId target) const;
    void arrive(Fleet& fleet);
    void resolveEncounters();
    void openCombat(Fleet& a, Fleet& b, NodeId node);
    void startEngagement(FleetId first, FleetId second, NodeId node);
    void tickEngagements(float seconds);
    void joinFights(float seconds);
    void joinEngagement(Fleet& fleet, Engagement& engagement, int side);
    void joinCombat(Fleet& fleet, PendingCombat& combat, bool withFirst);
    void syncEngagement(Engagement& engagement);
    void finishEngagement(Engagement& engagement);
    void convertToPlayed(Engagement& engagement, FleetId player);
    void tickEscorts(float seconds);
    void endEscort(EscortMission& mission, EventKind kind);
    void releaseWard(FleetId ward);
    void assignGuards(Fleet& convoy);
    void removeFleet(FleetId id, NodeId node);
    void unlock(const PendingCombat& combat);
    void emit(EventKind kind, FleetId fleet, NodeId node, FleetId other = 0);
    void updateSpeed(Fleet& fleet) const;
public:
    // Flies the fleet toward `aim` for `seconds`: it turns at a rate its handling allows, speeds up
    // gradually and, when `brake`, slows to stop at `runway` ahead. Returns the distance covered.
    float flyToward(Fleet& fleet, glm::vec2 aim, float runway, float seconds, float boost, bool brake) const;
private:
    void startDocking(Fleet& fleet);
    NodeId chooseDestination(const Fleet& fleet);
    NodeId groupOf(NodeId node) const;
    bool welcome(const Fleet& fleet, const Node& node) const;
    void pursue(Fleet& fleet);
    void discover();
    void replenish(bool free = false);
    void raid(const Fleet& winner, const Fleet& loser, NodeId node);
    void report(std::string text);
    void thinkStrikes();
    void thinkWars();
    void thinkDiplomacy();
    bool startOperation(Mission kind, FactionId attacker, NodeId target, float needed);
    std::vector<FleetId> availableMilitary(FactionId major) const;
    void tickOperations(float seconds);
    void siege(Operation& operation);
    void endOperation(const Operation& operation, float cooldown);
    void thinkReprisals();
    float defenseOf(NodeKind kind) const;
    bool busy(FactionId major) const;

    std::map<NodeId, Node> m_nodes;
    std::map<FleetId, Fleet> m_fleets;
    std::vector<PendingCombat> m_combats;
    std::vector<Engagement> m_engagements;
    std::vector<EscortMission> m_escorts;
    float m_joinTimer = 0;
    std::vector<Event> m_events;
    std::vector<PatrolSlot> m_slots;
    std::map<PlayerKey, std::map<FactionId, float>> m_standing;
    std::map<PlayerKey, FactionId> m_member;
    float m_patrolTimer = 0;
    float m_strategyTimer = 0;
    std::vector<Operation> m_operations;
    std::deque<NewsItem> m_news;
    std::deque<NewsItem> m_economyNews;
    std::map<std::pair<FactionId, FactionId>, unsigned> m_raids;
    std::map<std::pair<FactionId, FactionId>, Treaty> m_treaties;
    std::map<FactionId, float> m_cooldown;
    std::uint32_t m_nextOperation = 1;
    std::map<FactionId, float> m_treasury;
    Stats m_stats;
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
