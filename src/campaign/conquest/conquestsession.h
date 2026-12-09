#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "conquestcalendar.h"
#include "conquesteconomy.h"
#include <glm/vec2.hpp>

#include "conquestworld.h"

namespace conquest {

// Everything a player can ask of the game. A remote client sends these to the server session,
// which validates and executes them.
enum class CommandKind : std::uint8_t {
    Travel, TravelTo, Dock, Undock, Buy, Sell, BuyShip, SellShip, BuyGear, SellGear,
    AcceptJob, BeginCombat, Retreat, AutoResolve, Acknowledge, DebugEndCombat, Intercept, Attack, LeaveContact,
    FitGear, UnfitGear, Refit, Hire, Dismiss, DebugGrant, Options, Salvage, Claim,
    BuyRocket, SellRocket, MoveRocket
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
    // Chance (0..1) that the fleet wins if the fight is auto-resolved.
    float odds = 0;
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
 *   Contact  the player sailed up to a fleet: attack, trade (not implemented) or leave; the world waits
 *   Ended    the player lost the fleet; acknowledge() restarts the campaign
 *
 * A session is either the game itself (on the server, or local) or a replica that only shows
 * what the server sent: its actions are sent as Commands and its state arrives with readState().
 */
class ConquestSession {
public:
    enum class Mode { Map, Docked, Briefing, Combat, Report, Ended, Contact };
    enum class Tab { Market, Jobs, Shipyard, Hangar, Armoury, Bar };

    // Longest simulated step per update call; a slow frame is not allowed to skip through the map.
    static constexpr float MaxStepSeconds = 0.1f;
    static constexpr unsigned MaxWave = 8, MaxActiveJobs = 3, OffersPerStation = 3;
    static constexpr std::uint32_t StartCredits = 800;
    // Fitting targets besides the hardpoints 0..n-1.
    static constexpr int ShieldSlot = 100, ReactorSlot = 101, LauncherSlot = 102;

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

    // The campaign for the save file: the world, the player's fleet, wallet and jobs. Saving is
    // refused (false) when there is no fleet, like after a defeat. Loading replaces the whole
    // campaign (a bad save starts a new one and returns false) and lets the world run for
    // `awaySeconds` of the time it was not played.
    bool save(wire::Writer& out) const;
    bool load(wire::Reader& in, float awaySeconds);

    void update(float deltaSeconds);
    Mode mode() const { return m_mode; }
    const ConquestWorld& world() const { return m_world; }
    // For headless simulation: removes the player and hands out the world, which then only
    // runs through catchUp().
    ConquestWorld& detachedWorld() { m_world.removePlayer(LocalPlayer); return m_world; }
    std::optional<FleetId> playerFleet() const { return m_world.playerFleet(LocalPlayer); }
    const std::string& message() const { return m_message; }
    unsigned generation() const { return m_generation; }

    // Only on the map: sail to a node (following it along its orbit) or to any point in space.
    // False if the node is unknown or cannot be a destination.
    bool travel(NodeId destination);
    bool travelTo(glm::vec2 point);
    // Only on the map: sail up to another fleet and follow it. On arrival the mode becomes
    // Contact, offering attackContact() and leaveContact().
    bool intercept(FleetId target);
    FleetId contactFleet() const { return m_contact; }
    // Contact: opens a fight against the fleet (a standing penalty if its owners were not hostile).
    bool attackContact();
    void leaveContact();
    // The camera on the map, one continuous zoom: fully out shows the whole system, closer in it follows
    // the player's fleet (plus a pan). The view is local to a client and not part of the game state.
    static constexpr float MinZoom = 1.0f, MaxZoom = 5.0f;
    glm::vec2 viewCenter() const { return m_viewCenter; }
    float viewZoom() const { return m_viewZoom; }
    void zoomView(float factor);
    void setZoom(float zoom);
    // Moves the view away from the fleet by a distance in map units; recenterView() returns to it.
    void panView(glm::vec2 delta);
    void recenterView() { m_pan = glm::vec2(0); }
    // Zoomed in far enough to see the stations, moons and bases around the planets (with hysteresis).
    bool detailed() const { return m_detailed; }
    // Stations and moons orbiting a planet only show when detailed; everything else always does.
    bool nodeShown(const Node& node) const;
    // Fleets are only detected within a range of the player's fleet that grows with their size. They fade
    // in between 100% and 75% of that range (fleetReveal 0..1); from 75% on they are solid and get their
    // marker (fleetLabelled), from 50% on their composition and course are known (fleetKnown). The
    // player's own fleet and fleets in contact or in a pending fight are always fully known.
    float fleetReveal(FleetId id) const;
    bool fleetVisible(FleetId id) const { return fleetReveal(id) > 0; }
    bool fleetLabelled(FleetId id) const { return fleetReveal(id) >= 1.0f; }
    bool fleetKnown(FleetId id) const;
    static float sightRange(const Fleet& fleet);
    static float revealOf(float distance, float range);

    // Docking: only an idle fleet at a trading node that is not held by an enemy.
    bool canDock() const;
    bool dock();
    void undock();
    // A hidden wreck, once found, can be salvaged once for rare gear; a base of someone else can
    // be stormed with the whole fleet and then pays its yearly tax to the player.
    bool canSalvage() const;
    bool salvage();
    bool canClaim() const;
    bool claim();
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
    // The hulls the docked station's owner builds and sells.
    std::vector<std::uint8_t> shipsForSale() const;
    bool buyShip(std::uint8_t hull);
    bool sellShip(std::size_t index);

    // The armoury: gear bought but not fitted. A weapon, shield or reactor of a Mk, or a mod.
    struct Item {
        enum Kind : std::uint8_t { Weapon, Shield, Reactor, Mod, Launcher };
        std::uint8_t kind = Weapon;
        std::uint8_t id = 0;    // catalog id, energy tier, or gear::Mod for a mod
        std::uint8_t mk = 1;
        bool operator==(const Item& other) const { return kind == other.kind && id == other.id && mk == other.mk; }
    };
    const std::vector<Item>& inventory() const { return m_items; }
    // The docked station owner's stock (Mk I-IV and the mods of its faction family).
    std::vector<Item> armouryStock() const;
    std::uint32_t buyPriceOf(const Item& item) const;
    std::uint32_t sellPriceOf(const Item& item) const;
    // Rockets: the rocket types (catalog ids) the docked base sells, by its type and the year, and the
    // purchase of rockets into a ship's bay (a rocket above the launcher's Mk is bought but not fired).
    std::vector<std::uint8_t> rocketStock() const;
    std::uint32_t rocketBuyPrice(std::uint8_t type) const;
    std::uint32_t rocketSellPrice(std::uint8_t type) const;
    bool buyRocket(std::size_t ship, std::uint8_t type, unsigned count);
    bool sellRocket(std::size_t ship, std::size_t stack, unsigned count);
    // Moves a stack one place earlier (-1) or later (+1) in the firing order.
    bool moveRocket(std::size_t ship, std::size_t stack, int direction);
    // After a fight: the rockets each fielded ship (in fieldedShips() order) has left.
    void applyRocketsLeft(const std::vector<std::vector<rockets::Stack>>& left);
    bool buyGear(std::size_t stockIndex);
    bool sellGear(std::size_t inventoryIndex);
    // Fits the item to a hardpoint (slot), ShieldSlot or ReactorSlot; the old part returns to the inventory.
    bool fitGear(std::size_t ship, int slot, std::size_t inventoryIndex);
    // Takes gear (what 0) or its mod (what 1) off a slot into the inventory; a reactor cannot be removed.
    bool unfitGear(std::size_t ship, int slot, int what);
    // Raises the hull grade: carries higher Mk gear and a bigger power budget.
    bool refit(std::size_t ship);

    // The bar: people looking for work. The list rotates every two years and differs by station; it
    // also holds crew rescued from wrecks (they ask for no fee).
    struct Offer {
        CrewMember member;
        bool rescued = false;
    };
    const std::vector<Offer>& barOffers() const { return m_offers; }
    std::uint32_t hireFee(const Offer& offer) const;
    // Pays the signing fee; the new crew member takes the first ship with an open place for the role,
    // or waits in the reserve.
    bool hire(std::size_t offerIndex);
    // Sends a crew member away: from a ship, or (ship == ships().size()) from the reserve.
    bool dismiss(std::size_t ship, std::size_t crewIndex);
    const std::vector<CrewMember>& crewReserve() const { return m_reserve; }
    // Ships that can leave the hangar: the flagship and every ship with a captain. These fight and
    // sail with the fleet; the others wait in the hangar.
    std::vector<OwnedShip> fieldedShips() const;
    // Wages are due once a year (see conquestcalendar.h) while the world runs, and are paid at the next dock.
    std::uint32_t wageBillPerYear() const;
    std::uint32_t wageDebt() const { return m_debt; }
    std::uint32_t year() const { return yearOf(m_world.time()); }
    float yearProgress() const { return conquest::yearProgress(m_world.time()); }
    // The most unpaid wages the crew tolerates, in years of the bill; beyond it somebody quits.
    static constexpr unsigned DebtYears = 3;
    // The loot of the last fight, for the report.
    const std::string& lootNote() const { return m_loot; }

    const std::vector<Job>& jobs() const { return m_jobs; }
    bool acceptJob(std::uint32_t id);
    unsigned activeJobs() const;

    const CombatBriefing* briefing() const { return m_briefing ? &*m_briefing : nullptr; }
    void beginCombat();
    // The fleet breaks off; only from the briefing.
    void retreat();
    // Settles the briefed fight without flying it; the whole fleet fights, no penalty.
    void autoResolve();
    // The enemy ships the combat layer has to spawn for the current briefing.
    std::vector<OwnedShip> hostileWave() const;
    // The flagship (first ship) is the one the player flies; allies are the other ships.
    void endCombat(bool flagshipAlive, unsigned alliesLeft, unsigned hostilesLeft);
    void acknowledge();

    // Testing shortcut: ends the running fight with a fixed result (a: 1 victory, 0 defeat). The
    // server only honours it when debug commands are enabled (host: VL_CONQUEST_DEBUG is set).
    void debugEndCombat(bool victory);
    // Testing shortcut: adds credits (the server only honours it when debug commands are enabled).
    void debugGrant(std::uint32_t credits);
    void setDebugCommands(bool enabled) { m_debugCommands = enabled; }
    // The player's cheat settings: an invulnerable flagship in combat and unlimited funds (every purchase is
    // free). A replica sends them to the server when they change; the server reports them back in its state.
    void setOptions(bool invulnerable, bool unlimitedFunds);
    bool invulnerable() const { return m_invulnerable; }
    bool unlimitedFunds() const { return m_unlimitedFunds; }
    bool canAfford(std::uint32_t price) const { return m_unlimitedFunds || m_credits >= price; }
    std::optional<bool> takeForcedResult() { auto r = m_forcedResult; m_forcedResult.reset(); return r; }

    static const char* factionName(FactionId faction) { return conquest::factionName(faction); }

private:
    static constexpr conquest::PlayerKey LocalPlayer = 1;

    void build();
    bool send(const Command& command) const;
    float priceFactor(bool buying) const;
    void trade(float value);
    void updateView(float deltaSeconds);
    void resetView();
    void handleEvents();
    void deliverJobs();
    void refillOffers(NodeId node);
    std::uint32_t scaleReward(std::uint32_t reward) const;
    std::vector<std::size_t> fieldedIndices() const;
    void autoCrew();
    void refreshOffers();
    void payWages();
    void chargeYear();
    // Removes ships; each of their crew survives with a chance and returns to the reserve. Returns the dead.
    unsigned loseShips(std::vector<std::size_t> lost);
    void rollLoot(const FleetShips& destroyed, FactionId faction);
    void syncStrength();
    void concludeCombat(const CombatBriefing& brief, const FleetShips& destroyedShips, const FleetShips& enemyShips);
    bool pay(std::uint32_t amount);
    bool fail(const char* reason);

    ConquestWorld m_world;
    std::uint32_t m_seed;
    Mode m_mode = Mode::Map;
    Tab m_tab = Tab::Market;
    NodeId m_dock = 0;
    FleetId m_contact = 0;
    glm::vec2 m_viewCenter{0}, m_pan{0};
    float m_viewZoom = 1.0f, m_zoomTarget = 1.0f;
    bool m_detailed = false, m_viewReady = false;
    std::optional<CombatBriefing> m_briefing;
    std::string m_message;
    unsigned m_generation = 0;
    unsigned m_layoutRevision = 0;
    CommandSink m_send;
    bool m_debugCommands = false;
    bool m_invulnerable = false, m_unlimitedFunds = false;
    std::optional<std::int32_t> m_sentOptions;
    std::optional<bool> m_forcedResult;

    std::uint32_t m_credits = 0;
    std::array<unsigned, GoodCount> m_cargo{};
    std::vector<OwnedShip> m_ships;
    std::vector<Item> m_items;
    std::vector<CrewMember> m_reserve;
    std::vector<Offer> m_offers;
    std::vector<std::uint32_t> m_hired;     // seeds hired from the current rotation of the bars
    std::vector<CrewMember> m_rescued;
    std::uint32_t m_debt = 0, m_lastYear = 0, m_hiredEpoch = 0;
    std::string m_loot;
    std::vector<Job> m_jobs;
    std::uint32_t m_nextJob = 1;
    std::map<NodeId, std::uint8_t> m_wrecks;   // the hull of each wreck
    void collectIncome();
    const Node* fleetNode() const;
    std::mt19937 m_random;
};

}
