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
everything around it (menus, route, economy, loadouts, a simulated world).
The live implementation is **Conquest**, a continuously simulated solar
system in `src/campaign/conquest/`. Its host owns one campaign state, connected
players, and combat missions started on demand.

- **Combat** (`src/combat/`): a scene behaves like an executable script. A
  `CombatSetup::environment` (`CombatEnvironment`, `combatenvironment.h`) says what the
  place looks like: cover (layout, density, size), clouds (density, opacity, billow size,
  colours, lightning), drifting rocks or wreckage with dust, and bodies in the distance.
  Only the cover is simulated. Conquest fills it in `environmentAt`
  (`conquestenvironment.cpp`) from the biome of the fight, whose look is an entry of
  `data/campaign/biomes.ini`, and from the sun, planets, moons and known bases nearby; it
  travels to a separate combat process inside the plan, and the combat server sends it once
  to everybody who joins (message 17, opaque to the protocol). On the client
  `CombatBackdrop` draws it: bodies and drifting pieces follow the eye by a share so that
  nobody reaches them, clouds are see-through cubes sorted back to front in two sizes.
  `-scenario biome-<name>` starts a skirmish in any of the biomes.
  `CombatSpec` defines the setup (hostile and allied ships, their AI, cover) and the
  exit conditions (all hostiles destroyed; no friendly left: players, allies and
  reinforcements; an optional time limit; an optional "ally must survive"). A scene needs
  no player, so AI-only battles run, and it goes on after the players are lost while
  any friendly lives. `start()` registers the runner with the world, which calls it after every update, so nobody
  polls it; a `CombatListener` (`addListener`) gets `onCombatTick` each tick and `onCombatFinished`
  once. `ConquestArena` is such a listener. `abort()` ends it early with outcome `Aborted` and the state at that moment. `CombatRunner` plays it and reports a
  `CombatResult`: outcome, hostiles defeated, surviving allies, elapsed ticks, each
  player's ship state and the equipment carried by destroyed hostiles. It knows
  nothing about campaigns, credits, routes or loot.
  `CombatSpec::seed` decides all AI randomness of a fight (`combat/fightseed.h`), so a seed repeats it.
  `CombatSetup` / `CombatScenario` (`combatscenario.h`) describe a scenario as data
  and build it: each `CombatShipSetup` has a `ShipLoadout` (`shiploadout.h`: hull key, resolved gun/shield/
  reactor values, rockets; no campaign types, built by `combat::buildShip` in
  `shipbuilder.h`; the campaign translates its `OwnedShip` through
  `conquest::toLoadout`, scenarios may use `conquest::stockLoadout`), side (player, ally,
  hostile), position, yaw, squad and a `CombatAi` (archetype, `ShootingSkill`
  lead/tracking/accuracy, engagement range, or `passive` for no AI). Unset AI values
  default from the hull. The runner remembers each ship's AI, so `resumeAi` hands a
  ship back to the same configuration. `CombatScenario::addGroup` lets further ships join a running fight on either side; a
  group (0 = friendly, 1 = hostile, then joins in order) reports `groupActors`, `groupAlive`
  and `groupRockets`. `ConquestCombatScenario`, `LargeCombatScenario`
  and `WeaponRangeScenario` are `CombatScenario`s; a conquest `Plan` carries
  `fleetAi`/`hostileAi` lists parallel to its ships. `AiDuelScenario` is a
  `CombatScenario` too: one two-ship duel with the normal exit conditions. The AI comparison is
  sixteen of them, each in its own `voxellancer-server --scenario ai-duel --duel N` process
  that `--scenario ai-comparison` starts and summarises.
  Ending a fight early: the menu's **End combat** entry (shown only while a fight runs)
  calls `ConquestSession::requestEndCombat`, a replica sends `CommandKind::EndCombat`, and
  the host aborts the arena. The campaign gets the state as it stands through `endCombat`
  and, for now, counts the enemy party as defeated. A pilot whose flagship is lost
  takes over a living wingman after two seconds (`ConquestArena::takeOverWingman`,
  `TcpServer::reassignPlayer`; the server keeps the connection because of
  `Campaign::staysWithoutShip`) and spectates (free camera, no HUD) once none is left.
  A guest who joined with a fleet spectates.
- **Campaign interface** (`src/campaign/campaign.h`): what the server hosts around
  combat. A campaign builds specs, starts runners, turns results into rewards and
  its next state, and exchanges opaque action and status packets with its clients.
  `TcpServer` depends only on this interface. A turn-based variant reacts to actions;
  a live variant advances its simulation in `update()`.
- **Conquest** (`src/campaign/conquest/`): `ConquestWorld` is a
  coarse solar-system simulation (nodes, lanes, fleets as plain data) with no
  `Campaign` adapter. `ConquestSession` wraps it with the map
  flow (map, briefing, combat, report, end), `ConquestCombatScenario` plays a briefing
  through `CombatRunner`, and `ui/ConquestMapView` renders the voxel top-down map, `ui/ConquestMap` is the label overlay and `ui/ConquestStation` the docked market/jobs/shipyard/hangar/armoury screen. `conquestcalendar.h` defines the planetary year (`YearSeconds`, one HAVEN orbit of world time, which only advances in map mode and not while docked, in combat or away), and `conquestcrew` the crew roles, per-hull requirements, wages, signing fees and `crewEffects`. `OwnedShip::crew` is per ship; ships without a captain stay in the hangar (`ConquestSession::fieldedShips`), the bar (`barOffers`, `hire`, `dismiss`) rotates every two years, wages accrue into `wageDebt` once per year in `update()` and are paid at `dock()`, and `rollLoot` drops gear, mods, convoy cargo, captives (`m_captives`, `CaptiveSpace` hold units each, ransomed via `ransomCaptives`) and rescued crew from destroyed enemy ships. `ConquestHost(..., multiplayer)` serves a lobby (Lobby/Start messages, one `Peer` per connection; the first loopback peer is the host, guests are read-only and the world runs only while the host is connected) and saves on the host's docking. `demandContact` resolves cargo/ransom demands on convoys; `JobKind` covers Deliver, Bounty, Raid, SearchDestroy and Collect. `equipment/gear` defines Mk tiers, prices and mods; `Weapon` applies the mod to every shot, `WorldObjectComponents` the reactor mods, and Redline's core failure is queued through `WorldLogic::queueVoxelDestruction` so voxel removal stays in the damage phase. Choose **Conquest**
  in the main menu: click a planet to travel, ENTER to engage, The map is one continuous zoom (`zoomView`/`setZoom`/`panView`, a local per-client view: `viewCenter`/`viewZoom` applied by `mapspace::Frame`, fed by the mouse wheel through `InputHandler::onScrollEvent`): fully out it rests on the sun and shows planets only, closer in it follows the player's fleet and `detailed()` (with hysteresis) reveals stations and moons (`nodeShown`). Fleets other than the player's, a contact or a pending fight are detected within `sightRange` of the player's fleet (growing with the square root of the fleet rating): `fleetReveal` ramps 0→1 between 100% and 75% of it (drawn with `VoxelCluster::setFade`, a dithered discard in the voxel shader), `fleetLabelled` (markers, picking) holds from 75% and `fleetKnown` (composition, course) from 50%. The map is lit by `mapLighting` (`conquestmaplighting.h`: the sun as the main light, a constant ambient glow and a lamp on every drawn station that is not secret or still hidden), which `ConquestMapView::lighting` converts to a world-space `VoxelLighting` for the current zoom and pan; `GamePlayScene` hands it to `VoxelRenderer::setLighting` for that frame only, and the shared voxel shader (`voxelFragmentColorLit`) shades planets and moons (`VoxelCluster::setRoundness`) as spheres with a day and a night side. Combat keeps the classic `lightdir` lighting plus `VoxelLighting::fill` (`vfx.filllight`), which lifts dark hulls and sides facing away from the light. `ConquestMapView::updateEffects` adds cosmetic voxel particles: the sun's sparks and solar flares (arches of small particles; the Corona biome is drawn by them rather than as a voxel cloud, and their counts, timing, size and reach are the `MapEffectSettings` groups edited live in the F3 menu's MAP section, owned by `GamePlay` and saved per group through `SettingsStore`), engine exhaust, and now and then a shot with a small hit for fights that are close to the player's fleet or under the pointer. Belts, trojans and debris fields are not one object but a group of pieces (`syncField`): the rocks of the combat cover generator and broken hull parts, which drift and tumble; rings are flat dust. Nebulae, storms and anomalies are see-through fields of small loose voxels drawn by `MapCloudRenderer` right after the skybox, behind everything else: one instance per grid cell in view, whose place, size and colour the vertex shader (`shader/effects/mapcloud.vert`) computes from noise, in a dim coarse layer and a fine one (voxels double in size when zoomed out); `MapStorms` decides where lightning strikes inside nebulae and ion storms. `conquestmapfleets.h` (`mapfleets`) says how large a fleet is drawn and where: fleets that would overlap are spread out on screen only, and the scene, the overlay and picking all use the same places. It ticks only while a player fleet is on the map; players
  who disconnect are removed. Fleets are lists of roster ships with loadouts and health (`conquestfleet`); fleets of hostile factions auto-resolve in a seeded round-based battle (`conquestbattle`) in which shields recharge, a broken side retreats with its survivors and damage heals at bases. A player can also auto-resolve a briefing (key A, shown with its win odds) without any flagship penalty. Map fleets are interactable: the player intercepts a fleet (`Intercept` command, the world follows it and emits `Contact`), the session freezes in `Contact` mode and offers `Attack` (engages a pending combat) or `LeaveContact`. Non-player fleets dock at bases over `DockSeconds` (`dockProgress`, still interactable) and are hidden while `docked`; fleet speed scales with the slowest hull and fleet size (`fleetSpeedFactor`). The strategic layer lives in `conquestwar.cpp` (member functions of `ConquestWorld`): raider fleets that beat lawful fleets raise node `heat` (which fades; police are drawn to hot bases) and count as raids per (criminal faction, victim); after `StrikeRaids` raids the victim's military fleets launch a `Strike` `Operation` on the raiders' base. Relations between lawful majors drift apart (`relation()` = fixed relation plus drift) until war; at war each side's strategist scores enemy bases (planets only once their stations and moons are lost), marches an `Assault` there, resolves a siege against the base's fleets and regrowing `Node::defense` garrison with `resolveBattle`, flips the owner on success, and a ceasefire follows. Player-held bases: `ConquestWorld::claimBase` (key T, `Claim` command) resolves the player's fielded ships against the idle fleets and garrison of a station or moon and sets `Node::owner` to `PlayerFaction` with `holder` and `formerOwner` (which still decides stock, bar and garrison); `incomeOf` is paid each year by `ConquestSession::collectIncome`, and `thinkReprisals` lets the former owner assault the base. `NodeKind::Wreck` nodes are hidden until discovered and `ConquestSession::salvage` (key S, `Salvage` command) loots each once (`Node::looted`). Owners, heat, looted/holder flags, fleet missions and a short news feed travel in the state message. The world thinks every `StrategyCheckSeconds` of simulated time, so it advances only while a player is connected. Patrol fleets are rebuilt from a per-major-faction treasury (`ConquestWorld::treasury`; bases pay `baseIncome` per second, raiders loot beaten fleets, a replacement costs `CostPerRating` per rating point, a lawful faction below `ExhaustedTreasury` ends its wars) and `Stats` counts the events. `ConquestWorld::save/load` (`conquestsave.cpp`) and `ConquestSession::save/load` write everything except the layout and the player fleet, which a session rebuilds from the same seed; `ConquestHost` keeps it in a save file (`VL_CONQUEST_SAVE`, default `conquest.sav`) every 30 s and on exit, and `catchUp` plays the time away in 1 s steps (capped at `MaxAwaySeconds`) before the player returns. `voxellancer-server --scenario conquest-balance` (`VL_BALANCE_SEEDS`, `VL_BALANCE_HOURS`) runs `simulateConquest` headless and prints event rates per game hour. With `VL_BALANCE_PROGRESSION=1` it runs `simulateProgression` instead: four scripted spending policies (swarm, elite, mixed, steady) over the same income, reporting net worth, wages and the auto-resolver's win chance against a pirate fleet per hour. `Node::base` (`BaseType` in `conquestbase.h`, replicated in the layout) sets what a base does: Hub (civil hulls, large commodity stock, most jobs), Yard (full roster, Mk III and tier 2-3 mod fitting), Military (non-civil hulls, Mk IV, mods), Settlement (planets: mixed hulls, Mk III, likely mods, large stock) and Outpost; `composeFleet` biases garrison and patrol archetypes by the home base (`homeBias`), and the map draws each type from `data/voxelcluster/bases/<hub|yard|military|outpost>.csv`; `armouryStock` derives a deterministic rotating stock from seed, node and year, and `rollLoot` only drops carried parts that survive. **Economy** (`conquesteconomysim.cpp`, `ConquestWorld::economyStep` every `EconomyStepSeconds`): per trading node, stock relaxes toward an effective target (producers scale with input satisfaction but never below `ProductionFloor`, needs and others with `routeHealth`), and `pressure`, `readiness`, `blockaded` and `worst` are derived from the shortage; `Market::priceFactor` (curve 2.2/1.0/0.55) plus `premium` set prices. Convoys (`Fleet::cargo`) load at `loadConvoy` and settle at `unloadConvoy`; lost convoys cost route health and post economy news (`economyNews`, `strainCauses` feed the UI). `ConquestSession::workshops` gates Yard/Military gear by readiness; Blockade/Escort jobs, bounties by `Fleet::notoriety`, `scanContact` (`ScanRange`) and dock-time `customs` live in `conquestsession.cpp`. **Live battles and escorts** (`conquestbattle.cpp` `LiveBattle`, `conquestengagement.cpp`): `autoResolve` is gone; a pending combat that nobody plays becomes an `Engagement` that `tickEngagements` steps every `LiveBattle::TickSeconds` and syncs back to the fleets. `joinFights` lets armed Idle AI fleets within `JoinSightRange` join a side (up to `MaxJoinersPerSide`); in a played fight joiners are reported through `takeFriendlyArrivals`/`takeHostileArrivals` and `ConquestHost::feedArena` spawns them into the arena (`CombatRunner::addHostileReinforcements`, `ConquestArena::addAllies`/`addHostiles`), with `keepCombat` stopping the world from settling the fight itself, and ally outcomes come back through `setAllyOutcomes`. `Fleet::guard` makes a fleet follow and join the fights of its ward. `EscortMission` (`spawnWard`, `startEscort`, `abortEscort`, `tickEscorts`) drives the player escort job; the events `EscortStarted/Aborted/Failed/Completed` are turned into popups and pay by `ConquestSession::handleNotices`. The multiplayer host pauses the world only while all sessions are docked or fighting. The headless `conquest-balance` run reports price, strain and floor/range violations. **Roster and gear tiers**: `data/campaign/roster.txt` (ship keys; a hull's id is its line) plus each ship folder's INI, model and `conquest.ini` (read by `conquesteconomy.cpp`, which also takes the default loadout from it) give 84 hulls with class, variant, mounts, energy, shield, speed, price and the tier range of weapons, shields and reactors; `equipment.ini` holds the tier curves (`gear.h`, six tiers, damage growing faster than energy) and `factions.ini` the palette and design style of each faction. `tools/generate-ships.py` regenerates every roster ship model and INI from them (`--only key,key`, `--sheet out.png`); a test checks that mounts, speed and archetype of each ship match the roster. **Rockets**: `equipment/rocketcatalog` defines six rocket types (tier, fixed warhead damage, blast radius, range, speed, turn rate, seeker cone, size, cooldown, price) and the single launcher mount (Mk I-VI fires rockets of its tier or lower; the launcher Mk scales a rocket's damage, range and homing, see `gear::rocketDamage`); `equipment/rocketbay` is the per-ship bay (capacity by hull, purchase order, shared cooldown) plus the AI's accuracy-scaled `choose`. `OwnedShip::launcher`/`rocketStock` are bought and reordered in the armoury (key T toggles the rocket view; `BuyRocket`/`SellRocket`/`MoveRocket`), `armEnemy` gives hostiles a fixed loadout, `ConquestCombatScenario` builds each ship's bay and reports the rockets left to `applyRocketsLeft`. `WorldObject::warheadDamage` and `splashRadius` make a rocket splash that damage (full per voxel near the impact, falling to zero at the blast radius) instead of dealing collision energy; the F3 virtual base (a `ConquestSession::enterVirtualBase` station: one practice ship, unlimited funds, `armouryStock`/`rocketStock` listing every tier; closing it restarts the weapon range with the fit) tunes rockets (key K, `equipment/rockettuning`) like guns. Players fire with `FireSecondary` (no target needed), and snapshots carry `rocketRounds`/`rocketReady` for the HUD.
  **Factions** (`conquestfactions`) are fixed: three major factions (the lawful
  Federation and Alliance, and the criminal Outlaws), each with constant
  sub-factions (police, navy, energy, shipyards, mining, trade, raiders, pirates, rebels,
  smugglers), a static relation table and a
  per-player standing that actions change and that ripples to allies and enemies. The 30 roster ships (ten per major
  faction) form the hull table of `conquesteconomy`; each hull has default loadouts per
  archetype (guns, shield, energy tier) that fleets pick from for variation, and a shipyard
  only sells the hulls of its owner. The player starts in the Federation fighter. Every node
  has an owner; some are exceptions or hidden until discovered. Patrol fleets travel by role. A patrol slot with a budget of `CapitalFleetBudget` or more is a home fleet: it does not roam and returns to its base after a fight. Renown (`ConquestSession::earnRenown`) sets the command limit, which decides which captained ships are fielded (`fieldedIndices`); saves of version 10, from before renown, still load and start with the renown their fleet takes.
  **Server authority:** choosing Conquest > Singleplayer forks `voxellancer-server --scenario
  conquest`, whose `ConquestHost` runs the session at 30 Hz for one player (it exits when the
  player leaves). `ConquestClient` holds a replica `ConquestSession`: commands are sent to the
  host (`conquestwire` messages over `ConquestConnection`), and layout/state come back.
  Combat runs on the server: on `BeginCombat` the host starts a `ConquestArena` (its own combat `TcpServer` on a free port, announced to the client via `Message::Combat`). The client joins that port as a remote preview and returns to the map when the session leaves Combat mode. `ConquestSession` is the authority: it holds the rules and runs commands (`execute`, typed `run` overloads). `ConquestReplica` (`conquestreplica.{h,cpp}`, not in the web build) derives from it, shows the state a server sends, overrides every player action to send the typed command instead, and extrapolates the map between states; `ConquestClient` owns one. A client `World` owns its local player, skybox, particles and combat effects as one `ClientPresentation` (`world/clientpresentation.h`, absent from the headless server); gameplay code reaches the world through `GamePlay::world()`, and UI classes get it injected. The host talks to the fight only through `CombatInstance` (`combatinstance.h`): plan at start, then live messages (`addAllies`, `addHostiles`, `addGuest`, `abort`, `forceResult`) and reads of its latest state, so the campaign keeps running and can feed a running fight. `ConquestArena` is the in-process implementation. `RemoteCombatInstance` (`remotecombat.{h,cpp}`) runs the same fight in a child `voxellancer-server --combat-instance <port>` (own `World` singleton, own player port) over a loopback `Connection`: the host sends the plan (`encodePlan`) and later control messages, the child reports a `Status` about every 0.1 s; tickets chosen by the host identify added fleets and guests. Enable with `VL_COMBAT_PROCESSES=on` on the server (POSIX only; a failed spawn falls back to the in-process arena). Starting the child blocks the host until it is ready (follow-up: make that asynchronous). The arena waits for exactly one client (30 s join timeout: nothing is fought); a drop-out mid-fight counts as a lost flagship. For testing, a server started with `VL_CONQUEST_DEBUG` set accepts `DebugEndCombat` and ends the fight with a fixed result (UiScript: `endcombat win|lose`); without the variable the command is rejected.
  **Commands:** player actions are typed structs in `conquestcommand.h` (`cmd::Buy`, `cmd::FitGear`, ...). A replica session encodes them into the fixed `Command` wire record; the authoritative session `decode`s them, which is the single place where ranges are validated, and runs them through `ConquestSession::run`. New kinds are appended to `CommandKind`.

  **Multiplayer:** `--lobby` opens `ConquestHost` on all interfaces. Players greet with a persistent identity and ready up (`Message::Ready`); the game starts when all are ready. Each player has a `ConquestSession` (the host's is the primary that owns the `ConquestWorld`; the others are constructed with `ConquestSession(primary, PlayerKey)` and share its world) and their own `PlayerKey` fleet, wallet and jobs. The host ticks the world once (`tickWorld`, then `advance` per session) unless some session is in a briefing or fight or every session is docked. A routed shared-campaign player is restored by `recoverFleet` (pre-fight ships at `OwnedShip::condition` 0.25, loot cleared); docking resets condition. One fight at a time runs in a `ConquestArena` (bound to all interfaces) for the player it concerns, and the others get a world state (0 running, 1 waiting for a fight, 2 all docked). The same Combat message carries an offers bitmask (1 wingman, 2 spectate, 4 own fleet; `ProtocolVersion` 15): `ConquestHost::joinOffers` grants it to Map-mode sessions while the arena runs, `Command{JoinFight}` requests it, and `ConquestArena::addGuest` registers a late joiner that `TcpServer::allowLateJoiners` then binds to a wingman, a spectator slot (input ignored) or reinforcement ships added by `CombatRunner::addReinforcements`. `ConquestSession::beginAssist`/`endAssist` bracket the guest's time in the fight; one guest is served at a time. A save (`SaveVersion` 7) holds the world, the host's player and one blob per other identity; players that leave are stored and restored by identity.
  When a player is involved, both fleets are locked in a `PendingCombat` until the
  caller plays it with `src/combat/` and reports back (`completeCombat`); a time-out
  auto-resolves it and a leaving player cancels it. It needs no change to `src/combat/`.

Code outside `src/campaign/` reaches campaign behavior through
`gamestate/gameplay/gameplay.cpp` (session and combat hand-off),
`gamestate/gameplay/gameplayscene.cpp` (map and station overlays), and
`campaign/campaign.h` (the small combat-server adapter used by Conquest arenas).
Combat specs are built in C++ today; a Lua loader for `CombatSpec` is not
implemented yet.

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

### Platform layer

Platform specifics live in `src/platform/` so generic code does not branch on
the OS or on web: `platform::ChildProcess` (spawn/stop helper processes on
POSIX and Windows; unsupported on web, where `supported()` is false),
`platform::IsWeb`, and `platform::setCursorVisible`. `ConquestClient` has the
same public API on every platform; on web it is a stub whose `connect*` calls
fail with an error. Combat-instance child processes speak a versioned
protocol (`instancewire::ProtocolVersion`); a mismatching campaign is refused
with a `Failed` reply.

Large conquest classes are split by domain into several files
(`conquestsession*.cpp`, `conquestworld*.cpp`) sharing a `*detail.h` header.

## Startup paths

### Main menu and graphical startup

Normal startup opens `MainMenu` without starting a network server.
`MainMenuState` offers Conquest, Scenarios, Resume, Settings, and Exit, plus End combat while a Conquest fight runs. Conquest
selection starts its dedicated host process and asynchronous client connection;
host/join choices use the Conquest protocol and lobby. Scenarios remain fully
local. Menu input suppresses gameplay device polling and sends neutral remote
input; it never pauses the authoritative campaign simulation.

The client loads an empty local scenario and one non-simulated presentation
ship for the existing camera/HUD attachment. Server snapshots move that ship;
remote replicas supply visible world geometry. Selecting a local scenario
neutralizes remote input and keeps polling the connection while simulating the
local world. Remote snapshots and events do not modify that world; local
simulation pauses in the menu. The campaign client continues independently.
P opens the menu to pause a local scenario; F6 and F7 switch local
scenarios, but are disabled in the remote session.

`UiFont` renders the generated Voxellancer Flight atlas in menu, HUD, loading,
and intro screens. It preserves case, batches strings as triangles, restores
the surrounding GL state, and releases context-bound resources on rebuild.
The checked atlas is 8x10 cells; retained `FontSize` enums are layout metrics,
not voxel geometry. No runtime font dependency was added.

`HUD` now keeps local aim and mission-notification state while
rendering screen-space controls through `UiPainter`, shared with `CombatHud`.
The voxel `Hudget` hierarchy and `data/hud/` meshes/fonts have been retired;
ship-damage previews still visualize actual voxel ship data. Ships shown outside
of the world (hangar, combat HUD damage panel, developer console and ship viewer)
all go through `ShipPreview`, which draws a `ShipModel` or live cells with the
world's `VoxelRenderer` inside a screen rectangle; its `ShipView` maps cells to
the screen for mount markers and clicks. See the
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

`voxellancer.exe -local-singleplayer` chooses an ephemeral loopback port,
starts the matching sibling `voxellancer-server.exe` with the battle
scenario, and retries the connection for up to ten seconds. The game stops the
child server when it exits. This path bypasses the menu for direct
authoritative-play testing. Large-combat benchmarks retain their synchronous
pre-graphics connection path, benchmark scenario, and reporting behavior;
saved menu preferences are not loaded in benchmark mode.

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
version 43 and a message-type byte. There is no version negotiation: peers with
different protocol versions reject each other's packets.
Equipment states and projectile contents carry the gear tier (`mk`) for the client's looks only.

On connection, the server assigns a generation-protected entity ID for a ship,
sends that actor ID, then sends an initial snapshot and the content for newly
visible entities. Runtime pointers and `Handle<T>` values are process-local
and are never serialized.

The main message families are:

| Direction | Data |
|---|---|
| Client to server | Sequenced, tick-stamped input commands and snapshot-resync requests. |
| Server to client | Lobby player-count/world-start status; actor assignment; snapshot deltas and input acknowledgements; full entity voxel/equipment content; equipment updates; voxel damage/removal, projectile-impact, shield-hit, weapon-fired and mission-state events. |

The graphical client loads general.playerShipUndestroyable from saved settings and synchronizes it on connection and when changed. Damager skips both shield and voxel damage for protected local actors; enemies remain damageable. Protection defaults off and is not an anti-cheat policy for competitive play.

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
non-owner voxels (bullets in flight excepted), choosing the nearest voxel within the shortest equipped gun
range, or the range itself when the ray is clear. Manual fire compensates each
profiled gun for inherited shooter velocity when an intercept is possible.
When the crosshair picks an enemy voxel (`GamePlayScene::leadAim`, on the lead
ghost or on the ship itself as set by `gameplay.aimMode`), the client instead
sets `FireWithLead` alongside `FirePrimary`, sends the generational target ID
and puts the voxel's cell in `firePoint`. The server resolves that target and
cell, or the surviving voxel nearest to it, and computes one intercept per gun
from current simulation state; missing or ineligible targets do not fall back
to manual fire. Hardpoint aiming limits, cooldowns, line-of-fire checks, and
collisions remain authoritative.
Non-finite and more-than-10,000-unit fire points are rejected, as are zero ones
without `FireWithLead`.

Remote solo and co-op clients use existing weapon-fire, shield-hit, and
voxel-damage events for combat audio. The mixer combines cues from the same
ship and category, rejects distant cues, and plays at most 12 combat voices
at a time, of which at most eight can be spatial world sounds. The local
pilot's hits and gunfire take priority. Visual effects keep their separate
budgets; audio selection does not affect the simulation or network protocol.

`WorldObjectComponents` owns the shared weapon-energy reserve. Ship properties
`weaponEnergyCapacity` and `weaponEnergyRegeneration` opt into a reactor;
absent/zero capacity retains legacy unlimited firing. Optional
`weaponEnergyDelay` (default zero) pauses recharge after a shot; leaving it
unset lets a configured reactor recharge while firing.
Weapons load optional `general.energyCost` (legacy default zero), check
affordability before spawning, and spend once per successful trigger, including
a complete scatter volley. Reactor-equipped ships rotate starting hardpoints
after energy-spending requests to avoid starving later mounts, even across
empty firing attempts. Input is consumed before
world updates on the authoritative 30 Hz tick; recharge accounts for the
portion of an update remaining after the recovery delay.
`EnergyGeneratorVoxel` uses voxel type `0x7`. Components retain configured reactor
capacity separately from the live/original generator fraction; that fraction
scales effective capacity and regeneration. Removing the last generator never
turns a finite reactor into the legacy unlimited mode. Equipment replication
includes generator cells and the HUD distinguishes energy generators with E.

Shield properties optionally define `general.rechargeDelay` (default zero).
Positive absorbed damage restarts it. Once a shield breaks, recovery waits for
five seconds without positive damage to the ship, or the configured delay if
longer; hits on the exposed hull restart the wait. This applies to both
gun damage and registered rocket hits. Collision damage is processed
before component updates, so the hit tick does not shorten that quiet period.
Explicit `shieldslotN.equipped` chooses a validated mountable default; omitting
it preserves the prior first-mountable fallback. Campaign code validates and
applies authored equipment before combat; client presentation and firing
requests cannot grant resources.

Snapshots are emitted every two simulation ticks (15 Hz). Each client has a
baseline and receives entity additions/changes/removals relative to that
baseline. The server filters snapshots to entities within its configured
interest radius around the controlled actor, while always including that
actor. A snapshot entity record carries a generation-safe ID, kind, transform,
velocities, shield/hull fractions, scale, maximum mass, and engine state.
The record includes a canonical hostile-contact boolean. The campaign combat
adapter supplies authoritative enemy IDs, never a client-side asset-name guess
or "every other ship is hostile". GamePlayScene
projects those contacts into enemy brackets/labels or screen-edge cues without
creating local simulation ships. Removal/interest filtering removes their
markers with the corresponding replica. This is combat identification, not a
general replicated faction/target-lock system.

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
it reaches hull voxels. Guns spend shield HP continuously; a rocket
uses the configured hit capacity (five by default) before breaking it.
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
`CombatEffectRenderer` expands each box into triangle strips on the CPU and draws
them with `glMultiDrawArrays`, avoiding instanced attributes that some drivers
mishandle. It uses one GLSL 330 source per effect shader on native and macOS;
`WebShaderSource` translates that source to GLSL ES 3.00 for WebGL2 at load time.
There are no geometry shaders or simulation dependencies. The virtual base's effects tuning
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
`TuningModel` (the virtual base's tuning tab, drawn by `ConquestStation`) and the settings menu bind their own rows to it; only the
bindings and layout differ.
General preference labels, choices, live updates, and persistence also derive
from one descriptor list. Editing/reset invokes the binding immediately;
saving is a separate action. Cached local gun overrides are refreshed before
input/simulation, so new/replaced guns use them on the next shot; in-flight
projectiles retain their captured damage profile.

`EffectSequence` drives one production effect at a fixed frame rate, supports
deterministic seeking/restart, and never starts a simulation world. Shield
fixtures are shared with the existing editor preview; transient-only rendering
disables idle decoration without changing shield settings. The browser's
`?scenario=effect-lab` entry exits normal startup before `Game`/audio
construction and exposes explicit frame stepping and schema-based overrides.
`tools/capture-effects.mjs` owns a temporary browser and loopback server and
writes every requested frame plus configuration/metrics and a visual report.
The only browser-specific pieces are launch/control and image capture; effect
geometry, timing, validation, and OpenGL/WebGL rendering remain shared.
The shield range scenario (F7, `ConquestCombatScenario::practice()`) places the
player in a fighter against two idle cruisers.

### Guns

The eight catalog weapons bind one projectile INI to each gun. `WeaponProfile`
loads speed, range, material-specific HP budgets, mass, propagation radius/
angle/fraction, and pellet bounds. `Gun` emits deterministic scatter volleys,
inherits launch-ship velocity, and applies physical recoil. Optional hardpoint-group `.equipped`
chooses the initial compatible weapon; omitted values retain legacy selection.
`hardpointCellX_Y_Z.equipped` overrides the group for a specific voxel cell;
the value `none` leaves that mount empty but still usable.
Armor uses voxel type `0x1`, 150 HP, and density 3; its server-side material
flag is copied when voxels split. Clients need only replicated appearance/HP.

`WorldLogic` resolves movement/collisions of ships, objects and rockets first,
then `Mover` sweeps bullets in stable entity order. Bullets bypass the discrete
collision detection. Exact voxel contacts and shields spend one continuous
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
on the dirty objects every `SplitIntervalSec` (0.1 s), while wrecking a
beaten ship (`Ship::defeat`) stays immediate. `tools/gun-impact-gallery.py` renders shots at a voxel
cube (0 and 45 degrees; dump with `VL_GUN_GALLERY=<file> all_tests --only="fires each gun config"`).
See the [weapon reference](6_weapons_and_shields_concept.md) for values and limits.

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
