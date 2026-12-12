# Engine and client/server architecture

This document describes the current implementation, including its limitations.
The networking path is a local TCP prototype, not a production internet
multiplayer service.

## Flight plane

`utils/flightplane` defines XZ at Y = 0, +Y up, and heading-preserving leveling.
`God::spawn` projects and levels ships before collision checks; projectiles and
wreckage keep their transforms. Non-combat ships apply engine-based plane
return and leveling in `Ship::update`. AI tasks report combat explicitly, so
fighting remains three-dimensional. Player-controlled ships are excluded from
AI assistance. Local player input, authoritative input application, and client
prediction use the same leveling controller. The input protocol carries
`SuspendAutoLevel` for mouse steering even when steering axes are zero;
manual angular input also bypasses leveling. Player assistance never changes
altitude.

## Combat and campaign separation

Naming: **combat** is everything where a ship flies and shoots. **Campaign** is
everything around it (menus, route, economy, loadouts, a simulated world). A campaign
has variants, each in its own folder: **contracts** (the turn-based roguelike, live
today) and **conquest** (a continuously simulated solar system, planned in
`src/campaign/conquest/`). A server hosts one **game**: one campaign state, its
connected players, and combat missions started on demand.

- **Combat** (`src/combat/`): a scene behaves like an executable script. A
  `CombatSpec` defines the setup (hostile and allied ships, their AI, cover) and the
  exit conditions (all hostiles destroyed, all players lost, an optional time limit,
  an optional "ally must survive"). `CombatRunner` plays it and reports a
  `CombatResult`: outcome, hostiles defeated, surviving allies, elapsed ticks, each
  player's ship state and the equipment carried by destroyed hostiles. It knows
  nothing about campaigns, credits, routes or loot.
- **Campaign interface** (`src/campaign/campaign.h`): what the server hosts around
  combat. A campaign builds specs, starts runners, turns results into rewards and
  its next state, and exchanges opaque action and status packets with its clients.
  `TcpServer` depends only on this interface. A turn-based variant reacts to actions;
  a live variant advances its simulation in `update()`.
- **Contracts** (`src/campaign/contracts/`): `ContractRun` (run state, route,
  rewards, economy, damage persistence, loot rolls), `ContractsCampaign` (the
  adapter), `contractlevel`/`contractthreat` (which spec to build for a node) and
  `ui/` (`StationOutfitter`, route and market screens). The player's ship is a
  server-side `ShipLoadout` (weapon per mount, shield, upgrade stacks); shop
  actions are validated against it and `ContractRun::applyLoadout` configures the
  world ship from it, including at deploy.
- **Conquest** (`src/campaign/conquest/`): `ConquestWorld` is a
  coarse solar-system simulation (nodes, lanes, fleets as plain data) with no
  `Campaign` adapter. `ConquestSession` wraps it with the map
  flow (map, briefing, combat, report, end), `ConquestCombatScenario` plays a briefing
  through `CombatRunner`, and `ui/ConquestMapView` renders the voxel top-down map, `ui/ConquestMap` is the label overlay and `ui/ConquestStation` the docked market/jobs/shipyard/hangar/armoury screen. `conquestcalendar.h` defines the planetary year (`YearSeconds`, one HAVEN orbit of world time, which only advances in map mode and not while docked, in combat or away), and `conquestcrew` the crew roles, per-hull requirements, wages, signing fees and `crewEffects`. `OwnedShip::crew` is per ship; ships without a captain stay in the hangar (`ConquestSession::fieldedShips`), the bar (`barOffers`, `hire`, `dismiss`) rotates every two years, wages accrue into `wageDebt` once per year in `update()` and are paid at `dock()`, and `rollLoot` drops gear, mods, convoy cargo, captives (`m_captives`, `CaptiveSpace` hold units each, ransomed via `ransomCaptives`) and rescued crew from destroyed enemy ships. `ConquestHost(..., multiplayer)` serves a lobby (Lobby/Start messages, one `Peer` per connection; the first loopback peer is the host, guests are read-only and the world runs only while the host is connected) and saves on the host's docking. `demandContact` resolves cargo/ransom demands on convoys; `JobKind` covers Deliver, Bounty, Raid, SearchDestroy and Collect. `equipment/gear` defines Mk tiers, prices and mods; `Weapon` applies the mod to every shot, `WorldObjectComponents` the reactor mods, and Redline's core failure is queued through `WorldLogic::queueVoxelDestruction` so voxel removal stays in the damage phase. Choose **Conquest**
  in the main menu: click a planet to travel, ENTER to engage, The map is one continuous zoom (`zoomView`/`setZoom`/`panView`, a local per-client view: `viewCenter`/`viewZoom` applied by `mapspace::Frame`, fed by the mouse wheel through `InputHandler::onScrollEvent`): fully out it rests on the sun and shows planets only, closer in it follows the player's fleet and `detailed()` (with hysteresis) reveals stations and moons (`nodeShown`). Fleets other than the player's, a contact or a pending fight are detected within `sightRange` of the player's fleet (growing with the square root of the fleet rating): `fleetReveal` ramps 0→1 between 100% and 75% of it (drawn with `VoxelCluster::setFade`, a dithered discard in the voxel shader), `fleetLabelled` (markers, picking) holds from 75% and `fleetKnown` (composition, course) from 50%. `ConquestMapView::updateEffects` adds cosmetic voxel particles: sun corona, engine exhaust, and tracers and hit bursts for pending combats. It ticks only while a player fleet is on the map; players
  who disconnect are removed. Fleets are lists of roster ships with loadouts and health (`conquestfleet`); fleets of hostile factions auto-resolve in a seeded round-based battle (`conquestbattle`) in which shields recharge, a broken side retreats with its survivors and damage heals at bases. A player can also auto-resolve a briefing (key A, shown with its win odds) without any flagship penalty. Map fleets are interactable: the player intercepts a fleet (`Intercept` command, the world follows it and emits `Contact`), the session freezes in `Contact` mode and offers `Attack` (engages a pending combat) or `LeaveContact`. Non-player fleets dock at bases over `DockSeconds` (`dockProgress`, still interactable) and are hidden while `docked`; fleet speed scales with the slowest hull and fleet size (`fleetSpeedFactor`). The strategic layer lives in `conquestwar.cpp` (member functions of `ConquestWorld`): raider fleets that beat lawful fleets raise node `heat` (which fades; police are drawn to hot bases) and count as raids per (criminal faction, victim); after `StrikeRaids` raids the victim's military fleets launch a `Strike` `Operation` on the raiders' base. Relations between lawful majors drift apart (`relation()` = fixed relation plus drift) until war; at war each side's strategist scores enemy bases (planets only once their stations and moons are lost), marches an `Assault` there, resolves a siege against the base's fleets and regrowing `Node::defense` garrison with `resolveBattle`, flips the owner on success, and a ceasefire follows. Player-held bases: `ConquestWorld::claimBase` (key T, `Claim` command) resolves the player's fielded ships against the idle fleets and garrison of a station or moon and sets `Node::owner` to `PlayerFaction` with `holder` and `formerOwner` (which still decides stock, bar and garrison); `incomeOf` is paid each year by `ConquestSession::collectIncome`, and `thinkReprisals` lets the former owner assault the base. `NodeKind::Wreck` nodes are hidden until discovered and `ConquestSession::salvage` (key S, `Salvage` command) loots each once (`Node::looted`). Owners, heat, looted/holder flags, fleet missions and a short news feed travel in the state message. The world thinks every `StrategyCheckSeconds` of simulated time, so it advances only while a player is connected. Patrol fleets are rebuilt from a per-major-faction treasury (`ConquestWorld::treasury`; bases pay `baseIncome` per second, raiders loot beaten fleets, a replacement costs `CostPerRating` per rating point, a lawful faction below `ExhaustedTreasury` ends its wars) and `Stats` counts the events. `ConquestWorld::save/load` (`conquestsave.cpp`) and `ConquestSession::save/load` write everything except the layout and the player fleet, which a session rebuilds from the same seed; `ConquestHost` keeps it in a save file (`VL_CONQUEST_SAVE`, default `conquest.sav`) every 30 s and on exit, and `catchUp` plays the time away in 1 s steps (capped at `MaxAwaySeconds`) before the player returns. `voxellancer-server --scenario conquest-balance` (`VL_BALANCE_SEEDS`, `VL_BALANCE_HOURS`) runs `simulateConquest` headless and prints event rates per game hour. With `VL_BALANCE_PROGRESSION=1` it runs `simulateProgression` instead: four scripted spending policies (swarm, elite, mixed, steady) over the same income, reporting net worth, wages and the auto-resolver's win chance against a pirate fleet per hour. `Node::base` (`BaseType` in `conquestbase.h`, replicated in the layout) sets what a base does: Hub (civil hulls, large commodity stock, most jobs), Yard (full roster, Mk III, refits and tier 2-3 mod fitting), Military (non-civil hulls, Mk IV, mods), Settlement (planets: mixed hulls, Mk III, likely mods, large stock) and Outpost; `composeFleet` biases garrison and patrol archetypes by the home base (`homeBias`), and the map draws each type from `data/voxelcluster/bases/<hub|yard|military|outpost>.csv`; `armouryStock` derives a deterministic rotating stock from seed, node and year, and `rollLoot` only drops carried parts that survive. **Economy** (`conquesteconomysim.cpp`, `ConquestWorld::economyStep` every `EconomyStepSeconds`): per trading node, stock relaxes toward an effective target (producers scale with input satisfaction but never below `ProductionFloor`, needs and others with `routeHealth`), and `pressure`, `readiness`, `blockaded` and `worst` are derived from the shortage; `Market::priceFactor` (curve 2.2/1.0/0.55) plus `premium` set prices. Convoys (`Fleet::cargo`) load at `loadConvoy` and settle at `unloadConvoy`; lost convoys cost route health and post economy news (`economyNews`, `strainCauses` feed the UI). `ConquestSession::workshops` gates Yard/Military gear by readiness; Blockade/Escort jobs, bounties by `Fleet::notoriety`, `scanContact` (`ScanRange`) and dock-time `customs` live in `conquestsession.cpp`. **Live battles and escorts** (`conquestbattle.cpp` `LiveBattle`, `conquestengagement.cpp`): `autoResolve` is gone; a pending combat that nobody plays becomes an `Engagement` that `tickEngagements` steps every `LiveBattle::TickSeconds` and syncs back to the fleets. `joinFights` lets armed Idle AI fleets within `JoinSightRange` join a side (up to `MaxJoinersPerSide`); in a played fight joiners are reported through `takeFriendlyArrivals`/`takeHostileArrivals` and `ConquestHost::feedArena` spawns them into the arena (`CombatRunner::addHostileReinforcements`, `ConquestArena::addAllies`/`addHostiles`), with `keepCombat` stopping the world from settling the fight itself, and ally outcomes come back through `setAllyOutcomes`. `Fleet::guard` makes a fleet follow and join the fights of its ward. `EscortMission` (`spawnWard`, `startEscort`, `abortEscort`, `tickEscorts`) drives the player escort job; the events `EscortStarted/Aborted/Failed/Completed` are turned into popups and pay by `ConquestSession::handleNotices`. The multiplayer host pauses the world only while all sessions are docked or fighting. The headless `conquest-balance` run reports price, strain and floor/range violations. **Rockets**: `equipment/rocketcatalog` defines six rocket types (tier, fixed warhead damage, blast radius, range, speed, turn rate, seeker cone, size, cooldown, price) and the single launcher mount (Mk I-V fires rockets of its tier or lower); `equipment/rocketbay` is the per-ship bay (capacity by hull, purchase order, shared cooldown) plus the AI's accuracy-scaled `choose`. `OwnedShip::launcher`/`rocketStock` are bought and reordered in the armoury (key T toggles the rocket view; `BuyRocket`/`SellRocket`/`MoveRocket`), `armEnemy` gives hostiles a fixed loadout, `ConquestCombatScenario` builds each ship's bay and reports the rockets left to `applyRocketsLeft`. `WorldObject::warheadDamage` and `splashRadius` make a rocket splash that damage (full per voxel near the impact, falling to zero at the blast radius) instead of dealing collision energy; the F2 developer outfitter tunes rockets (key K, `equipment/rockettuning`) like guns. Players fire with `FireSecondary` (no target needed), and snapshots carry `rocketRounds`/`rocketReady` for the HUD.
  **Factions** (`conquestfactions`) are fixed: three major factions (the lawful
  Terran Confederation and Frontier Alliance, and the criminal Outlaws), each with constant
  sub-factions (police, navy, energy, shipyards, mining, trade, raiders, pirates, rebels,
  smugglers), a static relation table and a
  per-player standing that actions change and that ripples to allies and enemies. The 30 roster ships (ten per major
  faction) form the hull table of `conquesteconomy`; each hull has default loadouts per
  archetype (guns, shield, energy tier) that fleets pick from for variation, and a shipyard
  only sells the hulls of its owner. The player starts in the Confederation fighter. Every node
  has an owner; some are exceptions or hidden until discovered. Patrol fleets travel by role.
  **Server authority:** choosing Conquest > Singleplayer forks `voxellancer-server --scenario
  conquest`, whose `ConquestHost` runs the session at 30 Hz for one player (it exits when the
  player leaves). `ConquestClient` holds a replica `ConquestSession`: commands are sent to the
  host (`conquestwire` messages over `ConquestConnection`), and layout/state come back.
  Combat runs on the server: on `BeginCombat` the host starts a `ConquestArena` (its own combat `TcpServer` on a free port, announced to the client via `Message::Combat`). The client joins that port as a remote preview and returns to the map when the session leaves Combat mode. The arena waits for exactly one client (30 s join timeout: nothing is fought); a drop-out mid-fight counts as a lost flagship. For testing, a server started with `VL_CONQUEST_DEBUG` set accepts `DebugEndCombat` and ends the fight with a fixed result (UiScript: `endcombat win|lose`); without the variable the command is rejected.
  **Multiplayer:** `--lobby` opens `ConquestHost` on all interfaces. Players greet with a persistent identity and ready up (`Message::Ready`); the game starts when all are ready. Each player has a `ConquestSession` (the host's is the primary that owns the `ConquestWorld`; the others are constructed with `ConquestSession(primary, PlayerKey)` and share its world) and their own `PlayerKey` fleet, wallet and jobs. The host ticks the world once (`tickWorld`, then `advance` per session) unless some session is in a briefing or fight or every session is docked. A routed shared-campaign player is restored by `recoverFleet` (pre-fight ships at `OwnedShip::condition` 0.25, loot cleared); docking resets condition. One fight at a time runs in a `ConquestArena` (bound to all interfaces) for the player it concerns, and the others get a world state (0 running, 1 waiting for a fight, 2 all docked). The same Combat message carries an offers bitmask (1 wingman, 2 spectate, 4 own fleet; `ProtocolVersion` 15): `ConquestHost::joinOffers` grants it to Map-mode sessions while the arena runs, `Command{JoinFight}` requests it, and `ConquestArena::addGuest` registers a late joiner that `TcpServer::allowLateJoiners` then binds to a wingman, a spectator slot (input ignored) or reinforcement ships added by `CombatRunner::addReinforcements`. `ConquestSession::beginAssist`/`endAssist` bracket the guest's time in the fight; one guest is served at a time. A save (`SaveVersion` 7) holds the world, the host's player and one blob per other identity; players that leave are stored and restored by identity.
  When a player is involved, both fleets are locked in a `PendingCombat` until the
  caller plays it with `src/combat/` and reports back (`completeCombat`); a time-out
  auto-resolves it and a leaving player cancels it. It needs no change to `src/combat/`.

Code outside `src/campaign/` includes it only at four seams:
`server/main.cpp` and `client/localcontractsession.cpp` (create the campaign),
`gamestate/gameplay/gameplay.cpp` (conquest session and combat hand-off) and
`gamestate/gameplay/gameplayscene.cpp` (show the base and map overlays).
`cmake -P tools/check-contract-boundary.cmake` enforces this list, keeps `src/combat/`
and `campaign.h` free of variant concepts, and runs as part of `tools/agent-check.cmake`.
The `Contract*` wire packets in `protocol/serverprotocol.h` and the contract hooks in
`GamePlayRunning` and `GamePlayScene` are the remaining client-side coupling. Combat
specs are built in C++ today; a Lua loader for `CombatSpec` is not implemented yet.

## Executables and ownership

| Target | Responsibility |
|---|---|
| `voxellancer` | Graphical game: OpenGL, input, HUD, audio, presentation, and local or remote-preview gameplay. |
| `voxellancer-server` | Headless authoritative simulation and optional loopback TCP listener. |
| `voxellancer-client` | Headless transport/integration probe; it is not the graphical game client. |
| `voxellancer-protocol` | Shared versioned packet encoding, entity identity, snapshots, inputs, and events. |

`SimulationSession` advances a `World` without owning a renderer. The server
build compiles out client-only scene, device-input, audio, and GPU voxel-render
code, while reusing the authoritative world, AI, collision, equipment,
scenario, mission, and script systems. This is a build boundary around shared
simulation code, not a complete data-model split: `WorldObject` and voxel
content still serve simulation and client presentation roles in the graphical
build.

## Startup paths

### Main menu and graphical startup

Normal startup opens `MainMenu` and automatically owns a local contracts
server. `-multiplayer-client` uses the same menu while connecting to port
27801 instead. Socket connection attempts run in a worker; ownership of the
connected `TcpClient` transfers to the graphical thread through a future.
All polling, prediction, input, and presentation remain on the graphical
thread. Closing during setup cancels further connection attempts and joins
the worker before stopping the owned server.

`MainMenuState` offers Contracts, Scenarios, Resume, Settings, and Exit.
Contracts requires lobby world-start, the assigned actor snapshot, and contract
status, not merely a TCP connection; local scenarios remain available without
one. Resume returns to the active mode. A disconnect returns an active
Contracts session to the menu but does not interrupt a local scenario.
Menu input suppresses gameplay device polling and sends neutral remote input;
it never pauses the authoritative simulation. Contracts enters the prepared
station session; it does not deploy until the party confirms a destination.

The client loads an empty local scenario and one non-simulated presentation
ship for the existing camera/HUD attachment. Server snapshots move that ship;
remote replicas supply visible world geometry. Selecting a local scenario
neutralizes remote input and keeps polling the connection while simulating the
local world. Remote snapshots and events do not modify that world; local
simulation pauses in the menu. Returning to Contracts rebuilds the presentation
ship and synchronizes current remote state. The server continues running in
both modes. P opens the menu to pause a local scenario; F1–F7 switch local
scenarios, but are disabled in the remote session.

`UiFont` renders the generated Voxellancer Flight atlas in menu, HUD, loading,
and intro screens. It preserves case, batches strings as triangles, restores
the surrounding GL state, and releases context-bound resources on rebuild.
The checked atlas is 8x10 cells; retained `FontSize` enums are layout metrics,
not voxel geometry. No runtime font dependency was added.

`HUD` now keeps local aim/selection and mission-notification state while
rendering screen-space controls through `UiPainter`, shared with `CombatHud`.
The voxel `Hudget` hierarchy and `data/hud/` meshes/fonts have been retired;
ship-damage previews still visualize actual voxel ship data. See the
[HUD/UI inventory and reusable-component roadmap](8_ui_elements.md) for all
implemented elements and the gaps before this becomes a full widget library.

### Separate local server and preview

Start the server and then the graphical game with `-server-preview`:

```powershell
.\build\agent-vcpkg-vs18-stable\Release\voxellancer-server.exe --listen --listen-port 27800
.\build\agent-vcpkg-vs18-stable\Release\voxellancer.exe -server-preview
```

The headless probe can connect instead of the graphical game:

```powershell
.\build\agent-vcpkg-vs18-stable\Release\voxellancer-client.exe --port 27800
```

Both current client paths connect to loopback; the server listener also binds
to loopback.

### One-command local singleplayer

`voxellancer.exe -local-singleplayer` uses the main-menu startup described
above. It chooses an ephemeral loopback port, starts the matching sibling
`voxellancer-server.exe` with `--scenario contracts`, and retries connection
for up to ten seconds without blocking the menu. Failures are logged and shown
in the bottom status line. The game stops the child server when it exits.
Large-combat benchmarks retain their synchronous pre-graphics connection path,
benchmark scenario, and reporting behavior; saved menu preferences are not
loaded in benchmark mode.

The local client starts its solo contracts server with `--solo-checkpoint`.
The server stores `solo-contract.checkpoint` in the game's user config
directory, replacing it only after writing the new file. Checkpoints include
the route, run rewards, inventory, loadout, shop offer, and surviving hull
cells, not voxel HP. They restore a docked ship with base shield and energy refills,
not an in-progress fight. Manual servers do not use this save unless opted in
for one pilot. Invalid or incompatible saves are rejected without overwriting
them; move the checkpoint out of the config directory to start fresh. The
checkpoint status layout is versioned independently of the network protocol;
existing protocol 30 and 31 checkpoints with that layout remain readable.

### Multiplayer lobby and player binding

Run `voxellancer-server --listen-port 27800 --target-players 2`, then connect
two graphical clients with `-server-preview`. With a target-player count set,
the server constructs an empty `World` and polls only the listener while
waiting; it does not load/populate the scenario or advance the simulation.
Clients receive lobby status packets and show `WAITING FOR PLAYERS n/2`.
Once full, the server creates the selected scenario, creates enough player
ships, assigns one unique ship entity to each connection, sends the world-start
status and initial snapshots, and begins its normal simulation loop. The
default scenario in lobby mode is battle; explicitly choosing
`--scenario benchmark` selects the seeded fleet scenario. Non-lobby standalone
and `--listen` paths retain the previous immediate scenario setup.

## Server simulation loop

The server loads the shared configuration, voxel definitions, world-object
properties, equipment, and projectiles, then creates a server-mode `World`, a
`SimulationSession`, and the selected scenario. Without `--listen`, it advances
an exact number of ticks for a headless benchmark and prints tick-time
percentiles, missed deadlines, entity counts, and backlog as JSON. With
`--listen`, it binds a non-blocking TCP listener and repeatedly:

1. measures elapsed time using a monotonic clock;
2. advances the simulation session;
3. accepts connections, receives commands, and emits acknowledgements, events,
   and snapshots;
4. sleeps briefly before the next iteration.

In lobby mode, listener acceptance and lobby status delivery run before any
scenario population; `SimulationSession::advance` is not called until the
target player count has connected and actor assignment is complete.
`SimulationTickRunner` advances authoritative state at 30 Hz. It runs at most
five catch-up ticks per `advance` call and retains any remaining accumulator as
backlog rather than skipping simulation time. The server loop currently runs
simulation and network polling on the same thread.

## TCP protocol and data flow

The transport is an SFML TCP stream. TCP provides reliable, ordered delivery;
there is no separate unreliable snapshot channel. Each application frame has a
four-byte little-endian payload length followed by a packet with protocol
version 37 and a message-type byte. There is no version negotiation: peers with
different protocol versions reject each other's packets.

On connection, the server assigns a generation-protected entity ID for a ship,
sends that actor ID, then sends an initial snapshot and the content for newly
visible entities. Runtime pointers and `Handle<T>` values are process-local
and are never serialized.

The main message families are:

| Direction | Data |
|---|---|
| Client to server | Sequenced, tick-stamped input commands, snapshot-resync requests, and contract actions (ready, purchases, personal invulnerability preference). |
| Server to client | Lobby player-count/world-start status; actor assignment; snapshot deltas and input acknowledgements; full entity voxel/equipment content and equipment-only updates; voxel damage/removal, projectile-impact, shield-hit, weapon-fired, mission-state events, and personal contract status. |

Contract actions are 23 bytes, including the selected catalog weapon and mount
cell for fitting, a route-node byte (255 outside node selection), and a reward
choice byte (zero outside reward claims). Byte 21 selects a shield build for
BuyShield (1--3; zero retains the default Mk2 purchase); other actions require
zero there. SellGun uses the weapon byte and sells a stored gun for half its
catalog price (rounded down), with server-side validation. New Run is a separate action.
Byte 22 requests Hull/Sphere shields only on Ready/New Run, when the solo server
permits it. UpgradeEnergy/Payload/Shield are station actions without item payloads.
Protocol 37 contract status is 554 bytes: the original 40-byte prefix
(including invulnerability at byte 39), personal offer ID, six inventory stack
counts, mount count, reserved byte, and 32 padded four-byte mount records,
followed at byte 183 by current/selected node, visited-node mask, node count,
and 32 padded eight-byte route records (kind, level, row, lane, outgoing mask).
A 40-byte section at byte 446 carries the run number, view entity, frozen summary duration,
earned credits, attack/kill/base/weapon counts, personal upgrade stacks and
reward offers, alive/claimed flags, and living/pending-reward counts.
The 41 bytes starting at byte 486 carry shield-build ID followed by eight
floats: current/capacity/regeneration/recharge-wait for shields, then the same
four weapon-energy values, repair price and missing blocks. The final 27 bytes
carry three six-byte loot cards (kind, item ID, credit amount), reactor stacks,
build TP and encounter TP. Reward choice wire values 1-3 select these cards,
not fixed reward categories. Decoding rejects empty reward cards, malformed
items, non-finite/negative resources and TP, and
reserves above capacity. These are personal authoritative HUD values, not
client-simulated resources; entity snapshots retain their existing shield fraction.
Inventory is bounded to 64 stored guns; at most 32 mounts are replicated.
Decoding rejects invalid weapon IDs, duplicate mount cells, excessive inventory,
backward/cyclic route edges, invalid selections, and nonzero reserved/padding
bytes. Input remains 52 bytes and entity snapshots
66 bytes. Both peers must be rebuilt together.
The graphical client loads
`general.playerShipUndestroyable` from saved settings and synchronizes it on
connection and when changed. ContractRun applies protection only to the
connection's assigned pilot. These sequenced preference actions are valid at
the station and during missions, even across a mission-number transition.
Damager skips both shield and voxel damage for protected objects; enemies
remain damageable. Protection defaults on for this prototype and is not an
anti-cheat policy for competitive play.

Input carries quantized movement and aim axes, button state, a target entity
where applicable, a monotonically increasing sequence, and a requested
simulation tick. The server checks the assigned actor and command sequence,
tick range, and queue bounds. It acknowledges the result and applies accepted
state at a simulation tick boundary; it never accepts client transforms, hits,
or damage as authoritative facts.

The 52-byte input command separates ship steering (`aimX`, `aimY`, `roll`)
from primary gun convergence (`firePoint`, three floats at bytes 40--51).
The fire point is an offset in ship-relative axes, measured in world units
independently of mesh scale. The client sends changed aim while firing, even
without a new snapshot. For manual fire, the server transforms the point using
its current ship pose. The client raycasts through the crosshair against
non-owner voxels, choosing the nearest voxel within the shortest equipped gun
range, or the range itself when the ray is clear. Manual fire compensates each
profiled gun for inherited shooter velocity when an intercept is possible.
When no nearer voxel is under the crosshair and it is lined up with the lead marker, the client instead
sets `FireWithLead` alongside `FirePrimary` and sends the cue's generational
target ID. The server resolves that target and computes one intercept per gun
from current simulation state; missing or ineligible targets do not fall back
to manual fire. Hardpoint aiming limits, cooldowns, line-of-fire checks, and
collisions remain authoritative.
Non-finite, zero, and more-than-10,000-unit fire points are rejected.

Remote solo and co-op clients use existing weapon-fire, shield-hit, and
voxel-damage events for combat audio. The mixer combines cues from the same
ship and category, rejects distant cues, and plays at most 12 combat voices
at a time, of which at most eight can be spatial world sounds. The local
pilot's hits and gunfire take priority. Visual effects keep their separate
budgets; audio selection does not affect the simulation or network protocol.

`WorldObjectComponents` owns the shared weapon-energy reserve. Ship properties
`weaponEnergyCapacity` and `weaponEnergyRegeneration` opt into a reactor;
absent/zero capacity retains legacy unlimited firing. Optional
`weaponEnergyDelay` (default zero) pauses recharge after a shot; contract ships
leave it unset so they recharge while firing.
Contract pilots and generated contract enemies opt in; existing unlimited-energy
scenario ships retain that behavior.
Weapons load optional `general.energyCost` (legacy default zero), check
affordability before spawning, and spend once per successful trigger, including
a complete scatter volley. Reactor-equipped ships rotate starting hardpoints
after energy-spending requests to avoid starving later mounts, even across
empty firing attempts. Input is consumed before
world updates on the authoritative 30 Hz tick; recharge accounts for the
portion of an update remaining after the recovery delay.
`EnergyGeneratorVoxel` uses prefix `0x0010`. Components retain configured reactor
capacity separately from the live/original generator fraction; that fraction
scales effective capacity and regeneration. Removing the last generator never
turns a finite reactor into the legacy unlimited mode. Equipment replication
includes generator cells and the HUD distinguishes energy generators with E.

Shield properties optionally define `general.rechargeDelay` (default zero).
Positive absorbed damage restarts it. Once a shield breaks, recovery waits for
five seconds without positive damage to the ship, or the configured delay if
longer; hits on the exposed hull restart the wait. This applies to both
continuous-HP and legacy registered-hit shields. Collision damage is processed
before component updates, so the hit tick does not shorten that quiet period.
Explicit `shieldslotN.equipped` chooses a validated mountable default; omitting
it preserves the prior first-mountable fallback. This prevents the expanded
contract catalog from changing the starting shield through sorting.
ContractRun validates authored shield/weapon catalogs, applies personal capacity
bonuses, and refills both reserves at bases without reviving dead pilots.
`StationOutfitter` renders the shield-build shop and independent flight meters;
neither presentation nor client firing requests can grant resources.

Snapshots are emitted every two simulation ticks (15 Hz). Each client has a
baseline and receives entity additions/changes/removals relative to that
baseline. The server filters snapshots to entities within a 650-unit radius of
the controlled actor (`ContractInterestRadius`, 2200 units, for contracts), while always including that actor. A snapshot entity
record is 66 bytes and carries a generation-safe ID, kind, transform,
velocities, shield/hull fractions, scale, maximum mass, and engine state.
The final byte is a canonical hostile-contact boolean. For contracts,
TcpServer derives it from ContractRun's authoritative enemy IDs, never from a
client-side asset-name guess or "every other ship is hostile". GamePlayScene
projects those contacts into enemy brackets/labels or screen-edge cues without
creating local simulation ships. Removal/interest filtering removes their
markers with the corresponding replica. This is contract identification,
not a general replicated faction/target-lock system.

Newly visible entities receive a separate content packet with a stable
definition key, voxel coordinates/color/density/current and maximum HP, and
equipment slot kind/group/cell/key. Later equipment changes use equipment-only
updates. Damage and removal events update the client's existing voxel
baseline; shield-hit events include ship-local impact coordinates and
projectile color for accurate presentation. Weapon and mission events carry
their authoritative event data for presentation. Projectile-impact events carry
the projectile definition, contact position/normal, scale, and tick, including
lethal hull contacts; range/lifetime expiry does not emit an impact.
They are bounded and interest-filtered, so clients never guess the impact
weapon from a nearby projectile that may already have disappeared.
If a client cannot apply a
snapshot delta against its baseline, it requests a full resynchronization. The
server resets that client's baseline and sends a fresh full snapshot and
content.

The implementation applies explicit bounds to clients, frame sizes,
replicated voxel/equipment state, event queues, and outgoing data. The server
currently accepts at most 16 clients. These are prototype limits, not tuned
deployment capacities.

## Client prediction and presentation

The graphical `GamePlayRunning` state polls the `TcpClient` once per rendered
update. It applies snapshot deltas and queues, decodes, and validates events.
It buffers input acknowledgements and server event streams for gameplay
presentation.

Remote entities are sampled between snapshots using position/velocity
interpolation and quaternion interpolation. The render timeline is buffered a
few ticks behind the newest snapshot; when it runs beyond the latest snapshot,
the interpolator extrapolates position and orientation for at most three ticks.
The controlled ship is predicted separately for up to eight ticks by replaying
pending inputs from the newest authoritative snapshot using replicated engine
power, mass, and local damping properties. Acknowledgements retire or reject
pending commands, and each new authoritative snapshot resets the prediction
base. This lightweight predictor does not simulate collisions or declare
combat outcomes.

`GamePlayScene` constructs render-only voxel proxies from replicated content,
updates their transforms and voxel HP, and resolves engine/weapon visuals from
the local equipment definitions. Server events drive bounded presentation
effects. These proxies and effects do not change authoritative simulation
state.

Each ship's `[general]` INI section selects `shield_type=HULL`, `SPHERE`, or
`NONE`. Hull shields cover exposed voxels; sphere shields enclose the ship's
bounds. Ships in the supplied scenarios have dedicated `0x000B` shield-generator
voxels, separate from other module roles. Each contributes an equal share of
equipped shield capacity; losing one scales current charge and maximum capacity
by the surviving fraction. Losing every generator leaves the shield inactive,
including after refits or base refills. Generator removals and positions replicate
to clients for module markers. Active shields intercept projectiles and absorb collision damage before
it reaches hull voxels. Profiled weapons spend shield HP continuously; legacy
unprofiled shots use the configured hit capacity (five by default) before
breaking it. The shield showcase sets all three shields to 100 legacy hits.
`CombatEffects`, owned only by presentation worlds, produces bounded,
instanced voxel boxes for gun flashes, projectile cores/trails, hull sparks,
and shield effects. Local gun/collision hooks and authoritative remote events
feed the same model. Trails follow observed projectile positions and fade
without generating false hits at expiry. Shield cells use cached exposed hull
faces or a sampled spherical surface. Idle silhouette glints/sweeps, merged
hit ripples, depletion fractures, and recovery sweeps are rebuilt in ship-local
coordinates, so translating/rotating ships do not leave their shields behind.
Projectile/impact work takes priority over idle decoration within the box budget.
Heavy-fire ship recoil and the optional camera kick are rendering offsets only;
they never modify ship transforms, aim, input, or authoritative simulation.
`CombatEffectRenderer` uses the same GLSL/instanced geometry on native and WebGL2,
with no geometry shaders or simulation dependencies. The F2 console's E page
edits client-local settings and shows an isolated animated preview.
`SettingsStore`, owned by `Game` before its gameplay scene, restores explicitly
saved weapon/effect groups. Stable group/field keys are independent of labels;
validated restoration is transactional. Saves merge only the selected menu/group
into the last saved snapshot and atomically replace `settings.ini`; edits and
resets never write it. Native storage uses the user configuration directory;
web storage uses `/persist/settings.ini` with IDBFS/IndexedDB, and save feedback
waits for the asynchronous flush (including failures). Reserved `weapon_*` and
`effects_*` sections avoid overriding equipment Properties on the authoritative
server. Saved gun tuning is restored into local instance overrides, not global
Properties, and applies before first use in a local scenario.
`SoundManager` categorizes Effects (default), Music, and Voice. Live
`audio.effectsEnabled` / `audio.musicEnabled` preferences mute existing and
future sounds without overwriting their logical gains; mission voice is separate.
There is currently no authored background music; future music playback should
use `SoundManager::Category::Music`.

Gun and effect editors share `ConfigurationField` metadata/validation and
`ConfigurationMenu` slider, fine-adjust, hit-testing, reset/save adapters.
`StationOutfitter` renders one generic row list; only bindings and layout differ.
General preference labels, choices, live updates, and persistence also derive
from one descriptor list. Editing/reset invokes the binding immediately;
saving is a separate action. Cached local gun overrides are refreshed before
input/simulation, so new/replaced guns use them on the next shot; in-flight
projectiles retain their captured damage profile.

`EffectSequence` drives one production effect at a fixed frame rate, supports
deterministic seeking/restart, and never starts a simulation world. Shield
fixtures are shared with the existing editor preview; transient-only rendering
disables idle decoration without changing shield settings. The browser's
`?scenario=effect-lab` entry exits normal startup before `Game`/Contracts/audio
construction and exposes explicit frame stepping and schema-based overrides.
`tools/capture-effects.mjs` owns a temporary browser and loopback server and
writes every requested frame plus configuration/metrics and a visual report.
The only browser-specific pieces are launch/control and image capture; effect
geometry, timing, validation, and OpenGL/WebGL rendering remain shared.
The shield showcase scenario (F7) places the player in a fighter
between two friendly cruisers, one using each shield shape.

### Profiled weapons and station outfitting

The six catalog weapons bind one projectile INI to each gun. `WeaponProfile`
loads speed, range, material-specific HP budgets, mass, propagation radius/
angle/fraction, and pellet bounds. `Gun` emits deterministic scatter volleys,
inherits launch-ship velocity, and applies physical recoil. Optional hardpoint-group `.equipped`
chooses the initial compatible weapon; omitted values retain legacy selection.
`hardpointCellX_Y_Z.equipped` overrides the group for a specific voxel cell;
the value `none` leaves that mount empty but still usable. The contract starter
uses two symmetric Pulse I mounts and leaves its other three mounts empty.
Armor uses voxel prefix `0x000A`, 150 HP, and density 3; its server-side material
flag is copied when voxels split. Clients need only replicated appearance/HP.

`WorldLogic` resolves legacy movement/collisions first, then `Mover` sweeps
profiled projectiles in stable entity order. These shots bypass legacy discrete
projectile collisions. Exact voxel contacts and shields spend one continuous
budget; shield overflow reaches hull once. Physical impacts use reference-speed
calibration once and transfer momentum. A partial physical shield hit resweeps
the remaining tick after slowing. At the first hull contact, a shot with `isBlast` runs one `splash::spread`
(`world/handler/splash.cpp`) and is consumed; other catalog shots keep the older
radius propagation in `Mover`. Rockets use the splash routine through
`DamageImpactGenerator`, so splash guns and rockets share one model. The damage is a total shared over the voxels of a full splash (`splash::normalization`); every voxel within one cell of the impact takes
the resulting core damage; it falls off linearly to zero at radius + 1 cells (radius is
clamped to 6). Tuning pages show the centre damage (total / normalization) for splash guns and rockets. Damage walks outward through connected voxels: surface voxels
facing the shooter are reached sideways along the exposed surface, while a hidden
voxel only takes what a surviving voxel in front of it passes on (leftover damage
times the penetration), so inner voxels cannot die before the hull around them.
A cone angle below 360 limits the walk to a cone along the shot, which makes
drilling shots. Radius zero damages only the struck voxel. Impacts carry
`noForward`, so the legacy `DamageForwarder` does not spread them again.
Scatter is bounded to eight pellets and 32 physical sweep steps per projectile
per tick. Resolved impacts reuse `Damager` and the removal/replication lifecycle.
Removed voxels only mark their object dirty: `WorldLogic` runs `SplitDetector`
on the dirty objects every `SplitIntervalSec` (0.1 s), while wrecking on a
destroyed crucial voxel stays immediate. Unprofiled weapons retain fixed-hit
legacy shield behavior. `tools/gun-impact-gallery.py` renders shots at a voxel
cube (0 and 45 degrees; dump with `VL_GUN_GALLERY=<file> all_tests --only="fires each gun config"`).
See the [weapon reference](6_weapons_and_shields_concept.md) for values and limits.

`ContractRun` owns personal credits, one random offer per station visit, inventory,
and mount swaps. Purchases never equip automatically. Fitting validates the
owning actor, phase, sequence, inventory, and exact mount cell before replacing
equipment and returning the previous gun to storage. Credits, inventory, and
equipment and route progress persist in local solo base checkpoints.
Checkpoint format 4 stores surviving cell coordinates only, both offer and loot
RNG states, and the repair loadout of every original mount, including destroyed
mounts. Formats 1-3 remain readable; their saved voxel HP is validated but ignored.
Missing mount loadouts in formats 1-2 fall back to authored weapons.
Format-1 packets migrate from their 407-byte layout and retain their shorter route.
`StationOutfitter` presents replicated ship
geometry as a hollow preview, exposes only mount selection, and waits for the
submitted action's acknowledgement before unlocking purchase/fitting controls.
It never changes authoritative equipment optimistically.
The ship preview compares replicated cells against the authored cluster selected
by `definitionKey`, not a cached first snapshot. Missing voxels draw as red ghost
wireframes with a count/legend, including immediately after loading a damaged
checkpoint; repaired ghosts disappear on the next content update. Preview framing
includes the missing cells so damage does not change the silhouette scale.

### Branching sector route

`ContractRun` generates a 32-node forward-only graph: a starting base, ten
three-lane rows, and a depth-11 finale. The 32-bit visited/link masks support
the final bit without shifting by 32. Intermediate attack variants and the
base/signal lanes vary per run. Adjacent-lane connections branch and merge;
each usable node retains a playable continuation despite disabled encounters.
All pilots share the graph, destination, and visited mask.

Station, Mission, Reward, Route, Complete, and Defeat are distinct authoritative phases.
`SelectNode` accepts only an implemented, connected destination; choosing
a different node clears every pilot's ready flag. The historical `mission`
field is now a monotonic route revision, advanced on changed selections,
travel, and mission resolution. This prevents a delayed ready action from
confirming a different destination. Rejected new-sequence actions still receive
an acknowledgement so a stale choice cannot leave the UI locked. Protection preferences remain independent
of that revision. All surviving pilots must ready before travel; shopping/fitting is
restricted to Station. Player movement/firing is disabled outside Mission on
both server and presentation client.

`ContractLevel` loads the three attack definitions from `[contractlevel1..3]`
in the existing configuration. Their reward, formation/layout and peaceful
signal flag drive deployment. `[contractenemy1..6]` define varied hulls and
weapon/shield/reactor profiles. `ContractThreat` measures weapon output over
5/20-second energy-limited windows, shield capacity/recovery, reactor reserves
and authored hull/mobility allowances. Fixed depth budgets determine enemy
count and scaling. Burst capacity is sized on discrete complete volleys and
checked before deployment. Destructible voxel barriers use the normal world
damage/replication lifecycle. Only enemy IDs count toward victory.

While a run exists, `God` snapshots surviving attached equipment before deleting
ships. The run drains the bounded queue, filters enemy IDs and sorts by entity
identity before per-module salvage rolls. Each pilot receives three shuffled,
server-owned offers; weapons only originate from intact installed mounts.
Generic upgrade/credit salvage keeps empty drops playable, with a cash choice
always available. Claims remain revision/sequence/phase checked and once-only.

New routes include one Distress Call and one other signal. Distress deployment
adds one mission-local wingman to the raiders' target list; the wingman targets
only the raiders and never counts as a player or hostile. The server includes
the rescue bonus in the credit offer only while the wingman survives and fixes
the final amount at victory. Normal encounter cleanup removes the wingman;
checkpoints and the wire format do not change.

Winning removes encounter entities, marks the selected node visited, and enters
Reward. Each living pilot claims exactly one personal credit, gun, or run-upgrade
offer; unchosen options are forfeited. Offers stay fixed, rejected requests are
acknowledged, full inventories cannot claim guns, and a claimed reward cannot
be paid again. Only after every living pilot chooses does the party enter Route,
or Complete after the terminal attack. It does not reroll
the shop or fully refill shields. Entering a Base node does both and opens
station services. Only missing cells persist across sorties and base checkpoints
until paid repair; surviving voxel HP recovers at encounter end and is not saved.
The server quotes `contracts.hullVoxelRepairPrice`
(default 1 CR) per missing voxel; armed mounts instead cost half the
last fitted weapon's catalog price, rounded down. A repair rebuilds missing cells
from the authored cluster through the normal special-voxel loader, reconfigures
mounts and engines, restores generator capacity and lost fitted guns, and heals
surviving voxels. Existing fittings and inventory are preserved. Unaffordable
repairs do not mutate the ship. Geometry revisions replicate reconstruction.
Payload upgrades scale each newly fired
projectile's finite impact budget; shields derive upgraded capacity from their
authored base HP without compounding, retaining their current charge fraction.
The two upgrade offers alternate after a random first offer. Bonuses are personal,
bounded to six stacks per type, and never mutate shared equipment properties.

TCP connection actor IDs remain stable participant identities. `ContractRun`
separately owns each participant's current ship. Inputs and acknowledgements
are routed through that ownership; clients cannot control the teammate they
spectate. Losing one ship keeps its connection alive and changes its view
entity to a survivor. Dead pilots cannot shop, fit, claim salvage, or confirm
travel, and base visits never respawn them. Losing every ship enters Defeat;
disconnecting a pilot removes only their ship and does not abort survivors.
Snapshot interest follows the view entity, or the origin when none remain;
an established empty world is not treated as an incomplete connection.

Complete/Defeat freeze summary statistics and allow unanimous New Run votes,
including dead pilots. Restart removes the old world and creates fresh ships
with new entity generations, inventory, economy, bonuses, stats, and graph,
preserving only connections, protection preferences, and monotonically
increasing action sequences/route revisions. Camera ownership changes clear
pending client prediction state; spectators never predict another pilot's inputs.
Signal nodes offer safe salvage or an authored combat encounter. There
is no event resolver or cross-restart save system yet.

## Remaining boundaries and validation

- The graphical game still constructs a local `World` and `Player`; remote
  preview pauses local simulation and uses the local player as a camera anchor.
  A larger refactor could separate camera/controller state from `World` and
  avoid constructing a duplicate local scenario for local singleplayer.
- `WorldObject`/voxel structures still combine simulation and presentation
  concerns in the client build. Further separation should preserve the current
  headless server build and proceed behind focused tests.
- Networking is loopback-only, unauthenticated, unencrypted, and TCP-based.
  Remote hosting requires a deliberate transport, security, reconnect, and
  overload design; this prototype should not be exposed as an internet server.
- The large-combat benchmark records server simulation, snapshot/network work,
  and per-client rendering/replication separately. These development-machine
  measurements are diagnostic leads, not target-hardware capacity guarantees.
