#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "procedural/coverlayout.h"
#include "conquestcalendar.h"
#include "conquestcommand.h"
#include "conquesteconomy.h"
#include <glm/vec2.hpp>

#include "conquestworld.h"

namespace conquest {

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
 *   Contact  the player sailed up to a fleet: attack, demand cargo or ransom of a convoy, or leave; the world waits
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
    // The hold is counted in fiftieths of a space: a unit of cargo or a captive takes one space (CargoScale), a
    // weapon a tenth, and a rocket, shield, reactor or thruster part, or a mod, a fiftieth.
    static constexpr unsigned CargoScale = 50, CaptiveSpace = 1;
    static constexpr std::uint32_t StartCredits = 800;
    // Fitting targets besides the hardpoints 0..n-1; CrewSlot + n is the n-th crew station.
    static constexpr int ShieldSlot = 100, ReactorSlot = 101, LauncherSlot = 102, ThrusterSlot = 103, CrewSlot = 104;

    explicit ConquestSession(std::uint32_t seed = 1);
    virtual ~ConquestSession() = default;

    // Another player of the campaign of `primary`: shares its world and wrecks, with a fleet, wallet
    // and jobs of its own. The world is ticked by the primary only (see tickWorld()).
    ConquestSession(ConquestSession& primary, conquest::PlayerKey player);
    // Makes the world shared even before a second player joins: a lost fleet then respawns at home
    // instead of starting the whole campaign over.
    void setShared(bool shared) { m_shared = shared; }
    conquest::PlayerKey player() const { return m_player; }
    // Takes this player's fleet off the shared world (the player disconnected).
    void leave() { m_world.removePlayer(m_player); }
    bool debugCommands() const { return m_debugCommands; }

    // Runs a command as the (single) player of this session; a replica has no rules to run it by.
    virtual bool execute(const Command& command);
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
    bool load(wire::Reader& in, float awaySeconds, bool renown = true);

    virtual void update(float deltaSeconds);
    // With several players on one world, the host advances the world once with tickWorld() and then
    // hands the resulting events to every session's advance() that is on the map. The world must
    // not run while any player is in a briefing or fight (see fighting()).
    std::vector<Event> tickWorld(float deltaSeconds);
    void advance(const std::vector<Event>& events);
    bool fighting() const { return m_mode == Mode::Briefing || m_mode == Mode::Combat; }
    // This player's pending combat, if any.
    const PendingCombat* ownCombat() const;

    // One player's part of a save (wallet, fleet, jobs and where the fleet is) and its counterpart,
    // which puts the player on the shared world; false if it does not fit.
    // Starts the player over on the shared world (a new fleet at home).
    void respawn();
    void savePlayer(wire::Writer& out) const;
    // `renown`: whether the data holds it; a player of an older save gets what the fleet they own takes.
    bool loadPlayer(wire::Reader& in, bool renown = true);
    Mode mode() const { return m_mode; }
    const ConquestWorld& world() const { return m_world; }
    // For headless simulation: removes the player and hands out the world, which then only
    // runs through catchUp().
    // The host feeds played fights from the world it runs.
    ConquestWorld& hostWorld() { return m_world; }
    ConquestWorld& detachedWorld() { m_world.removePlayer(m_player); return m_world; }
    std::optional<FleetId> playerFleet() const { return m_world.playerFleet(m_player); }
    const std::string& message() const { return m_message; }
    // A popup of the escort mission or a fight that others joined (kind: 0 info, 1 success, 2 bad).
    struct Notice {
        std::string text;
        std::uint8_t kind = 0;
        float remaining = 0;
    };
    const Notice& notice() const { return m_notice; }
    void notify(std::string text, std::uint8_t kind = 0);
    // The escort mission of this player, if any (a replica gets it with the state).
    const EscortMission* escortMission() const;
    // Contact: starts escorting the convoy that was reached (only the player's own ward).
    virtual bool escortContact();
    // Fleets that joined the played fight: the ships of the enemy's reinforcements, and the outcomes of the
    // friendly fleets that fought beside the player (reported when the fight ends).
    void reinforce(unsigned hostiles);
    void setAllyOutcomes(std::vector<FleetOutcome> outcomes) { m_allyOutcomes = std::move(outcomes); }
    unsigned generation() const { return m_generation; }

    // Only on the map: sail to a node (following it along its orbit) or to any point in space.
    // False if the node is unknown or cannot be a destination.
    virtual bool travel(NodeId destination);
    virtual bool travelTo(glm::vec2 point);
    // How many times faster than normal the map runs, 1 to MaxPace. It falls back to normal when the fleet arrives or
    // stops, and once for every hostile fleet that comes close. With several players on the map it stays normal.
    static constexpr unsigned MaxPace = 6;
    virtual void setPace(unsigned pace);
    unsigned pace() const { return m_pace; }
    // Seconds at normal speed until the fleet arrives where it is heading, if that can be told.
    std::optional<float> arrivalSeconds() const;
    // Join either side of a live AI engagement and convert it into a played combat.
    virtual bool joinEngagement(std::uint32_t engagement, bool firstSide);
    // Only on the map: sail up to another fleet and follow it. On arrival the mode becomes
    // Contact, offering attackContact() and leaveContact().
    virtual bool intercept(FleetId target);
    FleetId contactFleet() const { return m_contact; }
    // Contact: opens a fight against the fleet (a standing penalty if its owners were not hostile).
    virtual bool attackContact();
    virtual void leaveContact();
    // What a fleet of traders, miners or smugglers can be made to give up when the player demands it: the cargo
    // it carries (a good and an amount, derived from the fleet, no simulation behind it) or a ransom. `chance`
    // is that it gives in, the higher the stronger the player's fleet is against it; otherwise it fights.
    struct Demand {
        bool possible = false;
        Good good = Good::Ore;
        unsigned cargo = 0;
        std::uint32_t ransom = 0;
        float chance = 0;
    };
    Demand demandOf(FleetId fleet) const;
    // Contraband in the hold is found by the customs of a lawful base (see dock()).
    unsigned customs();
    // What a yard asks for a hull: the list price plus the premium of a strained base.
    std::uint32_t hullBuyPrice(std::uint8_t hull) const;
    static float compliance(float strengthRatio);
    // Cargo can only be made out (hover card, scan) from this close to a fleet.
    static constexpr float ScanRange = 0.2f;
    // Contact: scans the fleet's hold. Customs of lawful bases scan the player's the same way when docking.
    virtual bool scanContact();
    // Contact: demands the cargo (ransom false) or a ransom (true). A fleet that gives in is left alone
    // for a while, a lawful victim thinks worse of the player; one that refuses opens fire.
    virtual bool demandContact(bool ransom);
    // The camera on the map, one continuous zoom: fully out shows the whole system, closer in it follows
    // the player's fleet (plus a pan). The view is local to a client and not part of the game state.
    static constexpr float MinZoom = 0.09f, MaxZoom = 5.0f;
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
    float sightOf(const Fleet& fleet) const;
    static float revealOf(float distance, float range);

    // Docking: only an idle fleet at a trading node that is not held by an enemy.
    bool canDock() const;
    virtual bool dock();
    // A base outside the map for trying gear: one ship of the hull, unlimited funds and every item of every tier on
    // the shelf. Undocking leaves it like any other base.
    void enterVirtualBase(std::uint8_t hull);
    bool virtualBase() const { return m_virtualBase; }
    // Ships without a captain stay in the hangar, any other station may be empty. A player who is aboard no ship takes
    // one over.
    virtual void undock();
    // A hidden wreck, once found, can be salvaged once for rare gear; a base of someone else can
    // be stormed with the whole fleet and then pays its yearly tax to the player.
    bool canSalvage() const;
    virtual bool salvage();
    bool canClaim() const;
    virtual bool claim();
    NodeId dockedAt() const { return m_dock; }
    Tab tab() const { return m_tab; }
    void setTab(Tab tab) { m_tab = tab; }
    const Market* market() const;
    // Per-unit prices at the docked station, with the owner's attitude towards the player.
    std::uint32_t buyPrice(Good good) const;
    std::uint32_t sellPrice(Good good) const;
    // The player's standing with a major faction, -100..100.
    float standing(FactionId faction) const { return m_world.standing(m_player, faction); }

    std::uint32_t credits() const { return m_credits; }
    unsigned cargo(Good good) const { return m_cargo[static_cast<std::size_t>(good)]; }
    // Prisoners of destroyed crews, by the major faction they belong to; each takes CaptiveSpace of the hold.
    const std::map<FactionId, unsigned>& captives() const { return m_captives; }
    unsigned captiveCount() const;
    // What the docked base pays for one captive of this faction (0: it does not want them). Their own faction
    // pays a ransom, a lawful base a bounty for criminals, and a freeport of the outlaws takes anybody cheaply.
    std::uint32_t ransomPrice(FactionId captive) const;
    virtual bool ransomCaptives(FactionId captive, unsigned count);
    // Whole spaces in use (rounded up) and in total; cargoLoad() counts fiftieths of a space.
    unsigned cargoUsed() const;
    unsigned cargoCapacity() const;
    unsigned cargoLoad() const;
    // Fiftieths of a space still free; a virtual base has no limit.
    unsigned cargoFree() const;
    virtual bool buy(Good good, unsigned amount);
    virtual bool sell(Good good, unsigned amount);

    const std::vector<OwnedShip>& ships() const { return m_ships; }
    // The hulls the docked station's owner builds and sells.
    std::vector<std::uint8_t> shipsForSale() const;
    virtual bool buyShip(std::uint8_t hull);
    virtual bool sellShip(std::size_t index);

    // The armoury: gear bought but not fitted. A weapon, shield, reactor or thruster of a Mk, or a mod.
    struct Item {
        enum Kind : std::uint8_t { Weapon, Shield, Reactor, Mod, Launcher, Thruster, Rocket };
        std::uint8_t kind = Weapon;
        std::uint8_t id = 0;    // catalog id, energy or thruster tier, rocket type, or gear::Mod for a mod
        std::uint8_t mk = 1;
        // Shields, reactors and thrusters come as parts for one voxel each, and rockets one by one: a stack of
        // `voxels` of them. Stacks of the same kind, id and Mk merge.
        std::uint16_t voxels = ReferenceVoxels;
        bool modSlot = false;   // a gun or launcher whose mod slot was bought
        bool stacks() const { return kind == Shield || kind == Reactor || kind == Thruster || kind == Rocket; }
        bool operator==(const Item& other) const {
            return kind == other.kind && id == other.id && mk == other.mk && voxels == other.voxels && modSlot == other.modSlot;
        }
    };
    // Gear sized to a hull: the item for its shield, reactor or thruster voxels (other gear is unchanged).
    static Item sizedFor(Item item, std::uint8_t hull);
    // Fiftieths of a space the whole item (a stack counts all its parts) takes in the hold.
    static unsigned spaceOf(const Item& item);
    const std::vector<Item>& inventory() const { return m_items; }
    // The docked station owner's stock (Mk I-IV and the mods of its faction family).
    std::vector<Item> armouryStock() const;
    std::uint32_t buyPriceOf(const Item& item) const;
    std::uint32_t sellPriceOf(const Item& item) const;
    // Rockets: the rocket types (catalog ids) the docked base sells, by its type and the year, and the
    // purchase of rockets into a ship's bay (a rocket above the launcher's Mk is bought but not fired).
    std::vector<std::uint8_t> rocketStock() const;
    std::uint32_t rocketBuyPrice(std::uint8_t type, unsigned launcherMk) const;
    std::uint32_t rocketSellPrice(std::uint8_t type, unsigned launcherMk) const;
    virtual bool buyRocket(std::size_t ship, std::uint8_t type, unsigned count);
    virtual bool sellRocket(std::size_t ship, std::size_t stack, unsigned count);
    // Moves a stack one place earlier (-1) or later (+1) in the firing order.
    virtual bool moveRocket(std::size_t ship, std::size_t stack, int direction);
    // Shields, reactors and thrusters are made for the ship they are bought for.
    virtual bool buyGear(std::size_t stockIndex, std::size_t forShip = 0);
    virtual bool sellGear(std::size_t inventoryIndex);
    // The trade screen's transfers: `count` units of a stock item bought, or of an inventory item sold. A unit is
    // one weapon, mod or launcher, or one part or rocket of a stack.
    virtual bool buyItems(std::size_t stockIndex, unsigned count);
    virtual bool sellItems(std::size_t inventoryIndex, unsigned count);
    // Puts `count` parts of an inventory stack into the voxels of the shield, reactor or thruster slot. The voxels
    // that give way go back to the inventory: the weakest ones when upgrading, the strongest when downgrading.
    virtual bool assignParts(std::size_t ship, int slot, std::size_t inventoryIndex, unsigned count);
    // Moves rockets between the inventory and the ship's launcher (the bay holds LauncherCapacity spaces).
    virtual bool loadRockets(std::size_t ship, std::size_t inventoryIndex, unsigned count);
    virtual bool unloadRockets(std::size_t ship, std::size_t stack, unsigned count);
    // Fits the item to a hardpoint (slot), ShieldSlot or ReactorSlot; the old part returns to the inventory.
    virtual bool fitGear(std::size_t ship, int slot, std::size_t inventoryIndex);
    // Takes gear (what 0) or its mod (what 1) off a slot into the inventory; a reactor cannot be removed.
    virtual bool unfitGear(std::size_t ship, int slot, int what);
    // Every gun and launcher has room for one mod, but the slot has to be bought first. The price of the one in a
    // hardpoint or LauncherSlot; 0 if there is none to buy (nothing fitted, bought already, too low a Mk for mods).
    std::uint32_t modSlotPriceOf(const OwnedShip& ship, int slot) const;
    virtual bool buyModSlot(std::size_t ship, int slot);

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
    virtual bool hire(std::size_t offerIndex);
    // Sends a crew member away: from a ship, or (ship == ships().size()) from the reserve.
    virtual bool dismiss(std::size_t ship, std::size_t crewIndex);
    // Moves somebody from the reserve (crew in the hold) to a place on the ship that is still open for their
    // role. The player is a captain: the ship the player joins becomes the flagship that the player flies.
    // `station` is the crew voxel to serve at; whoever holds it moves into the hold. Without one it is the first
    // free station of their role.
    virtual bool assignCrew(std::size_t ship, std::size_t reserveIndex, std::size_t station = NoStation);
    // The player takes over this ship, which leads the fleet from then on. Its captain changes to the ship the player
    // leaves.
    virtual bool flyShip(std::size_t ship);
    // Moves a crew member of the ship into the hold; they take a cargo space (the player does not).
    virtual bool unassignCrew(std::size_t ship, std::size_t crewIndex);
    // Injured crew recover by real time, docked or not. Once fit they return to the station that is kept for them,
    // if it is repaired and the fleet is not in a fight.
    void heal(float seconds);
    // Crew in the hold take one cargo space each; the player does not.
    unsigned crewInHold() const;
    // Faction membership: one at a time, joined at the bar of a base the faction owns, left for free.
    // Members are welcome at the faction's bases and refused by its enemies.
    FactionId membership() const { return m_world.member(m_player); }
    FactionId barFaction() const;
    bool canJoinFaction() const;
    virtual bool joinFaction();
    virtual bool leaveFaction();
    static constexpr float JoinStanding = 20.0f;
    // From this standing on a military base sells Mk V gear.
    static constexpr float ArsenalStanding = 50.0f;
    const std::vector<CrewMember>& crewReserve() const { return m_reserve; }
    // Ships that can leave the hangar: the flagship and every ship with a captain. These fight and
    // sail with the fleet; the others wait in the hangar.
    std::vector<OwnedShip> fieldedShips() const;
    std::vector<std::size_t> fieldedIndices() const;
    // Renown is earned by beating fleets, finishing jobs and taking bases, and is never lost. It sets how much the
    // player can lead: the ratings (shipPower) of the ships that sail may add up to the command limit.
    float renown() const { return m_renown; }
    unsigned commandRank() const { return commandRankOf(m_renown); }
    // Unlimited funds (for trying things out) lift the limit as well.
    float commandLimit() const { return m_unlimitedFunds ? CommandRanks.back().limit : commandLimitOf(commandRank()); }
    float commandUsed() const;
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
    virtual bool acceptJob(std::uint32_t id);
    // Gives an accepted job back at any base. A shipment is handed over again, and what is missing of it is paid for;
    // the issuer thinks worse of the player.
    virtual bool abandonJob(std::uint32_t id);
    // Shipments of accepted delivery jobs belong to somebody else: they cannot be sold or used for another job.
    unsigned consigned(Good good) const;
    unsigned sellable(Good good) const { return cargo(good) - std::min(cargo(good), consigned(good)); }
    // The docked base has posted a job to collect this good, so it sells none of it.
    bool wantedHere(Good good) const;
    unsigned activeJobs() const;

    // What came of the last fight, line by line, for the report.
    struct Debrief {
        enum class Tone : std::uint8_t { Plain, Good, Bad };
        struct Line {
            std::string label, value;
            Tone tone = Tone::Plain;
        };
        std::string title;
        Tone outcome = Tone::Plain;
        std::vector<Line> lines;
    };
    const Debrief& debrief() const { return m_debrief; }

    const CombatBriefing* briefing() const { return m_briefing ? &*m_briefing : nullptr; }
    // What lies between the fleets where the briefed fight takes place: rocks in belts and rings, wreckage in debris
    // fields, now and then a stray line of rocks in open space.
    procedural::CoverLayout combatCover() const;
    virtual void beginCombat();
    // The fleet breaks off; only from the briefing.
    virtual void retreat();
    // Settles the briefed fight without flying it; the whole fleet fights, no penalty.
    virtual void autoResolve();
    // The enemy ships the combat layer has to spawn for the current briefing.
    std::vector<OwnedShip> hostileWave() const;
    // The flagship (first ship) is the one the player flies; allies are the other ships. The report is about the
    // fleet as fieldedShips() sent it in; without one nothing is known but the losses.
    void endCombat(bool flagshipAlive, unsigned alliesLeft, unsigned hostilesLeft, const FleetReport& report = {});
    virtual void acknowledge();

    // Joining another pilot's fight (the host decides who may). The session shows the combat view
    // without a briefing of its own; `endAssist` brings it back to the map.
    enum class Assist : std::uint8_t { None, Wingman, Spectator, Fleet };
    void beginAssist(Assist kind);
    // True if this player's fleet is within half the detection range of the other player's fleet.
    bool closeToFight(const ConquestSession& other) const;
    Assist assisting() const { return m_assist; }
    // The report is about the fleet that was sent into the fight (fielded order).
    // `won`: every enemy is gone, see loseShips.
    void endAssist(const FleetReport& report, bool won);

    // Testing shortcut: ends the running fight with a fixed result (a: 1 victory, 0 defeat). The
    // server only honours it when debug commands are enabled (host: VL_CONQUEST_DEBUG is set).
    virtual void debugEndCombat(bool victory);
    // True while this session's own fight is running and can be ended early (not as a guest or assist).
    bool canEndCombat() const { return m_mode == Mode::Combat && m_assist == Assist::None; }
    // Ends the running fight now: the combat reports its current state and the campaign settles the rest
    // (for now the enemy party counts as defeated). A replica asks the server; the host picks the request
    // up through takeEndRequest().
    virtual void requestEndCombat();
    bool takeEndRequest() { const bool r = m_endRequested; m_endRequested = false; return r; }
    // Testing shortcut: adds credits (the server only honours it when debug commands are enabled).
    virtual void debugGrant(std::uint32_t credits);
    void debugRenown(float renown);
    void setDebugCommands(bool enabled) { m_debugCommands = enabled; }
    // The player's cheat settings: an invulnerable flagship in combat and unlimited funds (every purchase is
    // free). A replica sends them to the server when they change; the server reports them back in its state.
    virtual void setOptions(bool invulnerable, bool unlimitedFunds);
    bool invulnerable() const { return m_invulnerable; }
    bool unlimitedFunds() const { return m_unlimitedFunds; }
    bool canAfford(std::uint32_t price) const { return m_unlimitedFunds || m_credits >= price; }
    std::optional<bool> takeForcedResult() { auto r = m_forcedResult; m_forcedResult.reset(); return r; }

    static const char* factionName(FactionId faction) { return conquest::factionName(faction); }

protected:
    // For ConquestReplica: an empty session that shows state it is given and runs no rules.
    struct ReplicaTag {};
    explicit ConquestSession(ReplicaTag);
    // Moves the map on during update(): the authority ticks its world, a replica extrapolates.
    virtual void advanceWorld(float deltaSeconds);
    void build();
    void resetPlayer();
    // A routed fleet in a shared campaign: the ships from before the fight, badly damaged, back at home.
    void recoverFleet();
    // Runs one decoded command on the authoritative session (see execute).
    bool run(const cmd::Travel&);
    bool run(const cmd::TravelTo&);
    bool run(const cmd::Dock&);
    bool run(const cmd::Undock&);
    bool run(const cmd::Buy&);
    bool run(const cmd::Sell&);
    bool run(const cmd::BuyShip&);
    bool run(const cmd::SellShip&);
    bool run(const cmd::BuyGear&);
    bool run(const cmd::SellGear&);
    bool run(const cmd::AcceptJob&);
    bool run(const cmd::AbandonJob&);
    bool run(const cmd::FlyShip&);
    bool run(const cmd::SetPace&);
    bool run(const cmd::BeginCombat&);
    bool run(const cmd::Retreat&);
    bool run(const cmd::AutoResolve&);
    bool run(const cmd::Acknowledge&);
    bool run(const cmd::Intercept&);
    bool run(const cmd::Attack&);
    bool run(const cmd::Escort&);
    bool run(const cmd::LeaveContact&);
    bool run(const cmd::Demand&);
    bool run(const cmd::RansomCaptives&);
    bool run(const cmd::FitGear&);
    bool run(const cmd::UnfitGear&);
    bool run(const cmd::BuyModSlot&);
    bool run(const cmd::BuyItems&);
    bool run(const cmd::SellItems&);
    bool run(const cmd::AssignParts&);
    bool run(const cmd::LoadRockets&);
    bool run(const cmd::UnloadRockets&);
    bool run(const cmd::Hire&);
    bool run(const cmd::Dismiss&);
    bool run(const cmd::AssignCrew&);
    bool run(const cmd::UnassignCrew&);
    bool run(const cmd::JoinFaction&);
    bool run(const cmd::LeaveFaction&);
    bool run(const cmd::BuyRocket&);
    bool run(const cmd::SellRocket&);
    bool run(const cmd::MoveRocket&);
    bool run(const cmd::JoinFight&);
    bool run(const cmd::JoinEngagement&);
    bool run(const cmd::Salvage&);
    bool run(const cmd::Claim&);
    bool run(const cmd::Options&);
    bool run(const cmd::DebugGrant&);
    bool run(const cmd::DebugEndCombat&);
    bool run(const cmd::EndCombat&);
    float priceFactor(bool buying) const;
    void trade(float value);
    void updateView(float deltaSeconds);
    void resetView();
    void handleEvents(const std::vector<Event>& events);
    void handleNotices(const std::vector<Event>& events);
    void deliverJobs();
    void refillOffers(NodeId node);
    std::uint32_t scaleReward(std::uint32_t reward) const;
    void earnRenown(float amount);
    void autoCrew();
    // What became of the people at destroyed stations.
    struct Casualties {
        unsigned dead = 0, injured = 0;
        std::string text() const;   // " 1 CREW DEAD, 2 INJURED.", or empty
    };
    // Settles a fight: rockets and destroyed stations of the ships that came back, and the loss of the others.
    Casualties settleFleet(const FleetReport& report, const std::vector<std::size_t>& fielded, const std::vector<std::size_t>& lost, bool won);
    // The same when a fight was not played: how much hull is left per fielded ship decides how likely a station was hit.
    Casualties settleFleet(const std::vector<float>& health, const std::vector<std::size_t>& fielded, std::vector<std::size_t>& lost, bool won);
    // Marks stations as destroyed and decides what became of the people there. The player is never hurt.
    void loseStations(OwnedShip& ship, std::uint32_t stations, Casualties& casualties);
    // Dead, or injured and into the hold.
    bool wound(CrewMember member, Casualties& casualties);
    // Sends the people who are fit again back to the stations kept for them; returns how many.
    unsigned returnCrew();
    // The first ship with an open place for the role, or ships().size().
    std::size_t openPlace(std::uint8_t role) const;
    // Makes sure the player serves somewhere: old data and a lost flagship leave the player in the hold.
    void ensurePlayer();
    void refreshOffers();
    void payWages();
    void chargeYear();
    // Removes ships. Whoever holds the field picks up the people whose stations are intact, and they wait in the hold
    // unhurt; the crew of a ship lost in a defeat is wounded as if every station was hit. `stations`: a bit per
    // destroyed station by index into `m_ships`; a ship that is not in it counts as wholly destroyed.
    void loseShips(std::vector<std::size_t> lost, const std::map<std::size_t, std::uint32_t>& stations, bool won, Casualties& casualties);
    void rollLoot(const FleetShips& destroyed, FactionId faction);
    // Moves the accepted jobs of a kind against `faction` on by `count`; returns what was paid.
    std::string advanceJobs(JobKind kind, FactionId faction, unsigned count);
    void syncStrength();
    // Slows a fast map down where the player has to decide something.
    void watchPace();
    void concludeCombat(const CombatBriefing& brief, const FleetShips& destroyedShips, const FleetShips& enemyShips);
    void writeDebrief(const CombatBriefing& brief, const FleetShips& destroyed, unsigned enemyLeft, std::uint32_t salvage,
        const std::string& rewards);
    void reportCasualties(const Casualties& casualties);
    bool pay(std::uint32_t amount);
    bool fail(const char* reason);

    ConquestWorld m_ownWorld;
    ConquestWorld& m_world;
    std::map<NodeId, std::uint8_t> m_ownWrecks;
    std::map<NodeId, std::uint8_t>& m_wrecks;   // the hull of each wreck
    std::uint32_t m_seed;
    conquest::PlayerKey m_player = 1;
    bool m_shared = false;
    Assist m_assist = Assist::None;
    NodeId m_home = 0;
    std::vector<OwnedShip> m_beforeCombat;
    Mode m_mode = Mode::Map;
    Tab m_tab = Tab::Market;
    NodeId m_dock = 0;
    FleetId m_contact = 0;
    glm::vec2 m_viewCenter{0}, m_pan{0};
    float m_viewZoom = 1.0f, m_zoomTarget = 1.0f;
    bool m_detailed = false, m_viewReady = false;
    std::optional<CombatBriefing> m_briefing;
    std::string m_message;
    Notice m_notice;
    std::optional<EscortMission> m_escortView;
    std::vector<FleetOutcome> m_allyOutcomes;
    unsigned m_generation = 0;
    unsigned m_layoutRevision = 0;
    bool m_debugCommands = false;
    bool m_invulnerable = false, m_unlimitedFunds = false;
    bool m_virtualBase = false;
    std::optional<bool> m_forcedResult;
    bool m_endRequested = false;

    std::uint32_t m_credits = 0;
    float m_renown = 0;
    std::array<unsigned, GoodCount> m_cargo{};
    std::vector<OwnedShip> m_ships;
    std::vector<Item> m_items;
    std::vector<CrewMember> m_reserve;
    std::vector<Offer> m_offers;
    std::vector<std::uint32_t> m_hired;     // seeds hired from the current rotation of the bars
    std::vector<CrewMember> m_rescued;
    std::map<FactionId, unsigned> m_captives;
    std::uint32_t m_debt = 0, m_lastYear = 0, m_hiredEpoch = 0;
    std::string m_loot;
    Debrief m_debrief;
    unsigned m_pace = 1;
    std::set<FleetId> m_alarmed;    // hostile fleets that have slowed the map down already
    std::vector<Job> m_jobs;
    std::uint32_t m_nextJob = 1;
    void collectIncome();
    const Node* fleetNode() const;
    std::mt19937 m_random;
};

}
