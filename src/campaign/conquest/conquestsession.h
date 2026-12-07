#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "conquesteconomy.h"
#include <glm/vec2.hpp>

#include "conquestworld.h"

namespace conquest {

// Everything a player can ask of the game. A remote client sends these to the server session,
// which validates and executes them.
enum class CommandKind : std::uint8_t {
    Travel, TravelTo, LeaveFocus, Dock, Undock, Buy, Sell, BuyShip, SellShip, SetWeapon, SetShield,
    AcceptJob, BeginCombat, Retreat, Acknowledge, DebugEndCombat
};

struct Command {
    CommandKind kind = CommandKind::Undock;
    std::int32_t a = 0, b = 0, c = 0;
    float x = 0, y = 0;
};

// What the combat layer has to play when the player's fleet meets another fleet.
struct CombatBriefing {
    std::uint32_t combatId;
    NodeId node;
    std::string place;
    std::string enemy;
    FactionId faction;
    // Ships spawned for this fight; a bigger fleet is fought in waves.
    unsigned hostiles;
    unsigned enemyStrength;
    unsigned allies;
};

/**
 * A playable conquest game: the living map, the player's fleet and wallet, and the flow
 * around combat. Pure logic, no rendering; the client shows it and runs the combat
 * missions it asks for.
 *
 *   Map      the world runs in real time while the player sails the solar system
 *   Docked   at a station: trade cargo, take jobs, buy ships, fit weapons; the world waits
 *   Briefing the fleet met another one; the world is frozen until combat starts or you retreat
 *   Combat   the caller plays the briefing with the combat layer and reports back
 *   Report   shows the outcome; acknowledge() returns to the map
 *   Ended    the player lost the fleet; acknowledge() restarts the campaign
 *
 * A session is either the game itself (on the server, or local) or a replica that only shows
 * what the server sent: its actions are sent as Commands and its state arrives with readState().
 */
class ConquestSession {
public:
    enum class Mode { Map, Docked, Briefing, Combat, Report, Ended };
    enum class Tab { Market, Jobs, Shipyard, Hangar };

    // Longest simulated step per update call; a slow frame is not allowed to skip through the map.
    static constexpr float MaxStepSeconds = 0.1f;
    static constexpr unsigned MaxShips = 5, MaxWave = 8, MaxActiveJobs = 3, OffersPerStation = 3;
    static constexpr std::uint32_t StartCredits = 800, SalvagePerShip = 60;

    explicit ConquestSession(std::uint32_t seed = 1);
    // A replica of a session running elsewhere; send receives every command the player issues.
    using CommandSink = std::function<void(const Command&)>;
    explicit ConquestSession(CommandSink send);

    bool remote() const { return static_cast<bool>(m_send); }
    // Runs a command as the (single) player of this session; only on a real session.
    bool execute(const Command& command);
    // Changes whenever the layout of nodes known to the player changes; the layout is resent then.
    unsigned layoutRevision() const { return m_layoutRevision; }
    void writeLayout(wire::Writer& out) const;
    void readLayout(wire::Reader& in);
    void writeState(wire::Writer& out) const;
    void readState(wire::Reader& in);

    void update(float deltaSeconds);
    Mode mode() const { return m_mode; }
    const ConquestWorld& world() const { return m_world; }
    std::optional<FleetId> playerFleet() const { return m_world.playerFleet(LocalPlayer); }
    const std::string& message() const { return m_message; }
    unsigned generation() const { return m_generation; }

    // Only on the map: sail to a node (following it along its orbit) or to any point in space.
    // False if the node is unknown or cannot be a destination.
    bool travel(NodeId destination);
    bool travelTo(glm::vec2 point);
    // The planet whose surroundings are shown in detail, or 0 for the whole solar system.
    NodeId focus() const { return m_focus; }
    // Leaves the detail view and sails out of the planet's neighbourhood.
    bool leaveFocus();
    // The camera on the map: eased toward the focused planet or the full system.
    glm::vec2 viewCenter() const { return m_viewCenter; }
    float viewZoom() const { return m_viewZoom; }

    // Docking: only an idle fleet at a trading node that is not held by an enemy.
    bool canDock() const;
    bool dock();
    void undock();
    NodeId dockedAt() const { return m_dock; }
    Tab tab() const { return m_tab; }
    void setTab(Tab tab) { m_tab = tab; }
    const Market* market() const;
    // Per-unit prices at the docked station, with the owner's attitude towards the player.
    std::uint32_t buyPrice(Good good) const;
    std::uint32_t sellPrice(Good good) const;
    // The player's standing with a major faction, -100..100.
    float standing(FactionId faction) const { return m_world.standing(LocalPlayer, faction); }

    std::uint32_t credits() const { return m_credits; }
    unsigned cargo(Good good) const { return m_cargo[static_cast<std::size_t>(good)]; }
    unsigned cargoUsed() const;
    unsigned cargoCapacity() const;
    bool buy(Good good, unsigned amount);
    bool sell(Good good, unsigned amount);

    const std::vector<OwnedShip>& ships() const { return m_ships; }
    bool buyShip(std::uint8_t hull);
    bool sellShip(std::size_t index);
    bool setWeapon(std::size_t ship, std::size_t slot, std::uint8_t weapon);
    bool setShield(std::size_t ship, std::uint8_t shield);

    const std::vector<Job>& jobs() const { return m_jobs; }
    bool acceptJob(std::uint32_t id);
    unsigned activeJobs() const;

    const CombatBriefing* briefing() const { return m_briefing ? &*m_briefing : nullptr; }
    void beginCombat();
    // The fleet breaks off; only from the briefing.
    void retreat();
    // The flagship (first ship) is the one the player flies; allies are the other ships.
    void endCombat(bool flagshipAlive, unsigned alliesLeft, unsigned hostilesLeft);
    void acknowledge();

    // Testing shortcut: ends the running fight with a fixed result (a: 1 victory, 0 defeat). The
    // server only honours it when debug commands are enabled (host: VL_CONQUEST_DEBUG is set).
    void debugEndCombat(bool victory);
    void setDebugCommands(bool enabled) { m_debugCommands = enabled; }
    std::optional<bool> takeForcedResult() { auto r = m_forcedResult; m_forcedResult.reset(); return r; }

    static const char* factionName(FactionId faction) { return conquest::factionName(faction); }

private:
    static constexpr conquest::PlayerKey LocalPlayer = 1;

    void build();
    bool send(const Command& command) const;
    float priceFactor(bool buying) const;
    void trade(float value);
    void updateFocus();
    void updateView(float deltaSeconds);
    void handleEvents();
    void deliverJobs();
    void refillOffers(NodeId node);
    void syncStrength();
    bool pay(std::uint32_t amount);
    bool fail(const char* reason);

    ConquestWorld m_world;
    std::uint32_t m_seed;
    Mode m_mode = Mode::Map;
    Tab m_tab = Tab::Market;
    NodeId m_dock = 0;
    NodeId m_focus = 0, m_suppressed = 0;
    glm::vec2 m_viewCenter{0};
    float m_viewZoom = 1.0f;
    std::optional<CombatBriefing> m_briefing;
    std::string m_message;
    unsigned m_generation = 0;
    unsigned m_layoutRevision = 0;
    CommandSink m_send;
    bool m_debugCommands = false;
    std::optional<bool> m_forcedResult;

    std::uint32_t m_credits = 0;
    std::array<unsigned, GoodCount> m_cargo{};
    std::vector<OwnedShip> m_ships;
    std::vector<Job> m_jobs;
    std::uint32_t m_nextJob = 1;
    std::mt19937 m_random;
};

}
