#pragma once

#include <array>
#include <cstdint>
#include <random>
#include <vector>

#include <glm/glm.hpp>

#include "ai/doctrine.h"
#include "utils/handle/handle.h"

class Ship;
class World;
class WorldObject;

enum class FleetTactic : std::uint8_t {
    Independent,   // everyone fights alone
    WingPairs,     // leader and wingman; the wingman attacks whoever follows its leader
    BattleLine,    // large ships hold a line, fighters screen it, bombers wait for an opening
    FocusFire,     // groups of three attack the weakest ship from different sides
    HitAndRun,     // attack together, scatter, regroup out of range, return
    Swarm,         // everyone rushes the nearest enemy from all sides; no leader and no retreat
    Convoy         // cargo ships run, armed ships stay between them and the attacker
};
constexpr std::array<const char*, 7> FleetTacticNames{
    "independent", "wingpairs", "battleline", "focusfire", "hitandrun", "swarm", "convoy"};

// How a fleet fights: its tactic and what its faction changes about every ship's doctrine (1 = nothing).
struct FleetStyle {
    FleetTactic tactic = FleetTactic::Independent;
    float range = 1.0f;      // preferred range
    float breakOff = 1.0f;   // how early damaged ships pull back

    void validate() const;
};

struct FleetOrder {
    Handle<WorldObject> target;   // attack this one first
    Handle<WorldObject> ward;     // stay near this ship
    glm::vec3 station{0};         // place beside the ward, in world axes
    bool formUp = false;          // hold the station instead of attacking
    bool regroup = false;         // fly to `rally`
    glm::vec3 rally{0};
    bool flank = false;           // come from `side` (an angle around the line to the target) instead of a free choice
    float side = 0;
};

// Gives every ship of one side a job once per second. The ships carry it out as their doctrine and pilot allow.
// It knows nothing about campaigns or factions.
class FleetCommander {
public:
    FleetCommander(World& world, const FleetStyle& style, std::uint64_t seed);

    const FleetStyle& style() const { return m_style; }
    // The tactic in use: one whose key ships are missing becomes wing pairs.
    FleetTactic tactic() const { return m_tactic; }
    // AI ships in order of rank; the first one of the highest rank whose captain lives leads.
    void add(Ship& ship, PilotRank rank);
    // A ship that takes no orders (a player's); the others protect it like a leader.
    void addPlayer(Ship& ship);
    // Called by the ships; plans when a second has passed.
    void update(std::vector<Handle<WorldObject>>& enemies);
    const FleetOrder& orderFor(const Ship& ship) const;
    void reportTarget(const Ship& ship, WorldObject* target);
    // Friends other than `except` that attack this target.
    unsigned attackers(const WorldObject* target, const Ship& except) const;
    const Ship* leader() const;
    // For a few seconds after the leader is lost everyone fights alone, unless a tactician is left to take over.
    bool confused() const;
    bool hasFriends(const Ship& ship) const;

private:
    struct Member {
        Handle<WorldObject> handle;
        PilotRank rank = PilotRank::Regular;
        bool player = false;
        ShipClass shipClass = ShipClass::Fighter;
        float startVoxels = 1;
        Handle<WorldObject> target;
        FleetOrder order;
    };
    using Enemies = std::vector<Ship*>;

    Member* find(const Ship& ship);
    const Member* find(const Ship& ship) const;
    std::vector<Member*> alive();
    FleetTactic fitting(const std::vector<Member*>& ships) const;
    void updateLeader(const std::vector<Member*>& ships);
    void guard(const std::vector<Member*>& ships);
    void pairs(std::vector<Member*> ships, const Enemies& enemies);
    void battleLine(const std::vector<Member*>& ships, const Enemies& enemies);
    void focusFire(const std::vector<Member*>& ships, const Enemies& enemies);
    void hitAndRun(const std::vector<Member*>& ships, const Enemies& enemies);
    void swarm(const std::vector<Member*>& ships, const Enemies& enemies);
    void convoy(const std::vector<Member*>& ships, const Enemies& enemies);
    float random(float from, float to);

    World& m_world;
    FleetStyle m_style;
    FleetTactic m_tactic;
    std::mt19937 m_random;
    std::vector<Member> m_members;
    Handle<WorldObject> m_leader;
    bool m_hadLeader = false;
    std::uint64_t m_nextPlan = 0, m_confusedUntil = 0, m_phaseUntil = 0, m_contactTick = 0;
    bool m_scattering = false;
    float m_phaseHealth = 0;
};

// Whether `ship` has its nose on `target` from close enough to be a threat.
bool threatens(const WorldObject& ship, const WorldObject& target);
// Whether none of its shields is up.
bool shieldsDown(WorldObject& ship);
