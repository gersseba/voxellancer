#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/vec3.hpp>

#include "ai/basictasks/fighttask.h"
#include "combat/combat.h"
#include "combat/shiploadout.h"
#include "procedural/coverlayout.h"
#include "world/basescenario.h"
#include "utils/handle/handle.h"

class Ship;
class Squad;
class WorldObject;

enum class CombatSide { Player, Ally, Hostile };

// How one ship is flown by the AI. Unset values are filled in from the hull and the setup. Nothing says who is
// aboard: a campaign turns its crew into these numbers.
struct CombatAi {
    // Unset: the doctrine of the hull's class.
    std::optional<AiArchetype> archetype;
    PilotRank pilot = PilotRank::Regular;
    // The captain's, who fires the rockets, and the guns of a ship without gunners.
    ShootingSkill skill = ShootingSkill::defaults();
    // One entry per crew station in the order of the hull (stationBefore); empty: all are manned and the gunners
    // shoot with `skill`. This also holds for the player's ship.
    std::vector<StationAi> stations;
    // Unset: the setup's engagement range.
    std::optional<float> engagementRange;
    // No AI task: the ship holds still.
    bool passive = false;
};

// One ship of a combat. Nothing here depends on a campaign: a campaign translates its own ship records
// into a ShipLoadout.
struct CombatShipSetup {
    ShipLoadout loadout;
    std::string name;
    CombatSide side = CombatSide::Hostile;
    glm::vec3 position{0.0f};
    // Rotation about the up axis in radians; 0 points along -Z.
    float yaw = 0.0f;
    // Ignored for the player's ship, but for the stations.
    CombatAi ai;
    // Ships with the same side and squad id fly as one squad; -1 for none.
    int squad = -1;
    // Unset keeps the ship's own HUD and lock-on defaults.
    std::optional<bool> tracked;
    bool invulnerable = false;
    // Removes every weapon from the hardpoints (a target, or a range that mounts its own gun).
    bool unarmed = false;
    // Weapon energy that is never spent.
    bool unlimitedEnergy = false;
};

// A scenario as data: who fights, where, with which AI, and under which exit conditions. The campaign
// builds one for each fight and the menu and test scenarios build their own.
struct CombatSetup {
    // The first ship on the Player side is the one the player flies; there may be none.
    std::vector<CombatShipSetup> ships;
    // Hostiles and allies hold position until a target is this close or they are hit; 0 engages at once.
    float engagementRange = 0.0f;
    bool failIfAllyLost = false;
    std::optional<std::uint64_t> timeLimitTicks;
    procedural::CoverLayout coverLayout = procedural::CoverLayout::Empty;
    std::uint64_t coverSeed = 0;
    procedural::CoverArena coverArena;
    // Decides every random choice of the fight. Unset: each load draws a new one (combat::newFightSeed).
    std::optional<std::uint64_t> seed;
    // AI ships start up to this far (units) and this much turned (radians) from their place, without coming closer
    // to each other than their spacing allows. The player's ship always starts at its place.
    float positionJitter = 0.0f;
    float yawJitter = 0.0f;
    // How the AI ships of each side fight together.
    FleetStyle friendlyStyle, hostileStyle;
};

// Plays a CombatSetup with the combat layer. Conquest fights, large battles and the weapon range are all
// this class (or a thin subclass that adds its own queries).
class CombatScenario : public BaseScenario {
public:
    CombatScenario(World& world, CombatSetup setup);
    ~CombatScenario() override;

    // Registers a listener with the runner (now, or once the scenario is loaded). It must outlive the scenario.
    void addListener(CombatListener* listener);
    // Ships that join a running fight as a group: they take the friendly (Player and Ally) or the hostile side
    // and the other side's AI notices them. Positions are the setups' own. Returns the group's index.
    // The scenario's own ships form group 0 (friendly, the player first) and group 1 (hostile).
    std::size_t addGroup(CombatSide side, std::vector<CombatShipSetup> ships);
    std::size_t groupCount() const { return m_groups.size(); }
    // The ship at `index` of a group while it is alive.
    std::optional<voxellancer::protocol::EntityId> groupMember(std::size_t group, std::size_t index) const;
    // Entity ids of a group's ships in setup order (also of ships that are destroyed by now).
    std::vector<voxellancer::protocol::EntityId> groupActors(std::size_t group) const;
    std::vector<bool> groupAlive(std::size_t group) const;
    // The rockets every ship of a group has left; a ship that is gone keeps the stock it had when the fight started.
    std::vector<std::vector<rockets::Stack>> groupRockets(std::size_t group) const;
    // A bit per crew station (see CombatAi::stations) that a ship of the group lost in this fight; for a
    // ship that is gone, until the moment it was defeated.
    std::vector<std::uint32_t> groupStationsLost(std::size_t group) const;
    bool finished() const { return m_runner && m_runner->finished(); }
    CombatRunner* runner() const { return m_runner.get(); }
    Ship* playerShip() const { return m_player; }
    // The ship built for `m_setup.ships[index]`, or null once it is destroyed or before the scenario loaded.
    Ship* ship(std::size_t index);
    const CombatSetup& setup() const { return m_setup; }
    // The seed of the fight that was loaded last.
    std::uint64_t seed() const { return m_seed; }

protected:
    void populateWorld() override;

    // Builds, configures and names the ship of a setup; the caller places it in the world.
    std::unique_ptr<Ship> buildEntry(const CombatShipSetup& entry);
    static CombatShip aiEntry(const CombatShipSetup& entry, std::unique_ptr<Ship> ship);

    CombatSetup m_setup;
    std::vector<CombatListener*> m_listeners;
    std::unique_ptr<CombatRunner> m_runner;
    Ship* m_player = nullptr;

private:
    struct Group {
        std::vector<Handle<WorldObject>> handles;
        std::vector<voxellancer::protocol::EntityId> actors;
        std::vector<std::vector<rockets::Stack>> startRockets;
        std::vector<std::uint32_t> startStations;   // a bit per manned station
    };
    // Moves the ships of a setup a little from their places; `m_placed` numbers them over all groups.
    void jitter(std::vector<CombatShipSetup>& ships);

    std::uint64_t m_seed = 0;
    std::uint32_t m_placed = 0;
    std::vector<Handle<Ship>> m_ships;
    std::vector<Group> m_groups;
    std::map<std::pair<int, int>, std::shared_ptr<Squad>> m_squads;
};
