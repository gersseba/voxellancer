---
type: architecture
title: Conquest Campaign and Combat Encounters
description: How the Conquest campaign's authoritative world/session, host and replication layers meet the generic Combat scenario runner, and how a fight is spun up, joined and settled back into the strategic game.
tags: [conquest, combat, campaign, networking, session, world, economy, battle, arena, persistence]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
sources:
  - id: openwiki-source-f19e28cb09a96b832fdcb0b4
    resource: repo://src/campaign/conquest/combatinstance.h
  - id: openwiki-source-270948003f6c70a23e2178f7
    resource: repo://src/campaign/conquest/conquestarena.cpp
  - id: openwiki-source-3ef2d2b471d559c3b2c9af44
    resource: repo://src/campaign/conquest/conquestarenaplan.h
  - id: openwiki-source-fc2c8c0ec76c0c6b09284f86
    resource: repo://src/campaign/conquest/conquestbalance.h
  - id: openwiki-source-d11a26902225626503d077a2
    resource: repo://src/campaign/conquest/conquestbattle.h
  - id: openwiki-source-0fc311836739dda00d96a1be
    resource: repo://src/campaign/conquest/conquestclient.h
  - id: openwiki-source-eac5269d3921b62844be0b77
    resource: repo://src/campaign/conquest/conquesthost.cpp
  - id: openwiki-source-d39976daa87df6ed5e88d6c1
    resource: repo://src/campaign/conquest/conquestreplica.h
  - id: openwiki-source-dbf533e0fb12e1fdcae089ba
    resource: repo://src/campaign/conquest/conquestsession.cpp
  - id: openwiki-source-2943be09b5ee352a2e5bb98c
    resource: repo://src/campaign/conquest/conquestsession.h
  - id: openwiki-source-5ce779201e1d4122ac059593
    resource: repo://src/campaign/conquest/conquestworld.cpp
  - id: openwiki-source-11252417a53c33de043349c4
    resource: repo://src/campaign/conquest/conquestworld.h
  - id: openwiki-source-51a753f4569cfbdbf18cd10f
    resource: repo://src/campaign/conquest/remotecombat.cpp
  - id: openwiki-source-cc3620c3fd71de207538a0c7
    resource: repo://src/campaign/conquest/remotecombat.h
  - id: openwiki-source-0336ab0ced716dcbbcea256f
    resource: repo://src/campaign/conquest/ui/conquestmap.h
  - id: openwiki-source-89791ed568fedd9971656929
    resource: repo://src/campaign/conquest/ui/conqueststation.h
  - id: openwiki-source-1bd0aea33ec2e53e34f130b1
    resource: repo://src/combat/combat.cpp
  - id: openwiki-source-88a1750ad9a5b78456803ebe
    resource: repo://src/combat/combat.h
  - id: openwiki-source-21608aca6b96796ce1f3d78a
    resource: repo://src/combat/combatscenario.h
  - id: openwiki-source-d7e655816c142f53959b17fe
    resource: repo://src/combat/shipbuilder.h
  - id: openwiki-source-11effaa43ec0e9d1206994a9
    resource: repo://src/gamestate/gameplay/gameplay.cpp
  - id: openwiki-source-f3b131cfec992caceffcc7b6
    resource: repo://src/server/main.cpp
  - id: openwiki-source-bef2730dba3fdee3d91ce3b3
    resource: repo://test/campaign/testconquest.cpp
  - id: openwiki-source-dbd79dcaa1fceda375735748
    resource: repo://test/campaign/testconquestnetwork.cpp
  - id: openwiki-source-c337b9cb863d2b3f07a2199e
    resource: repo://test/combat/testcombat.cpp
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
---

# Conquest Campaign and Combat Encounters

Conquest is the only campaign in the tree, and it exercises every layer of
the game at once: a strategic 2D solar system (`ConquestWorld`) that runs on
an authoritative host, per-player `ConquestSession` state with its own fleet,
wallet, jobs and crew, and a generic combat layer (`src/combat`) that plays
out individual fights. The combat layer stays deliberately ignorant of
credits, routes or loot: a campaign builds a spec, starts a runner, and reads
a result.

## The combat layer

`src/combat/combat.h` defines the reusable encounter boundary. A
`CombatSpec` is the scene as data: hostile and allied `CombatShip` entries
(each with an AI archetype, shooting skill, optional engagement range and a
`passive` flag for targets that hold still), an `engagementRange` that holds
both sides' fire until a target closes in, failure conditions
(`failIfAllyLost`, `timeLimitTicks`) and procedural cover
(`procedural::CoverLayout`, a seed and a `CoverArena`). `CombatRunner`
takes the world and the player entity ids, spawns hostiles, allies and cover
on `start()`, and then follows the world's own update observer: it re-evaluates
the exit conditions after every world update without any outside polling.

The runner reports through `CombatListener` (`onCombatTick` every tick,
`onCombatFinished` once) and fills a `CombatResult` with the outcome
(`Success` when every hostile is gone, `Failure` when no friendly ship is
left, `Aborted` when the scene was ended from outside), per-ship voxel
counts for the players, ally and reinforcement survival, elapsed ticks, and
the equipment of destroyed hostiles as `salvage`. A scene needs no player:
AI-only fights run identically, and the fight continues after every player
ship is lost as long as any friendly AI ship lives. `addReinforcements` and
`addHostileReinforcements` drop new groups into a running fight and wire
their targeting into the opposing side, and `resumeAi` hands a ship a
player stopped flying back to its configured AI. `clearWorld` is the
cleanup helper that removes everything except a list of keepers.

`CombatScenario` (`src/combat/combatscenario.h`) is the `BaseScenario`
subclass that turns a `CombatSetup` — named ships on a side with a loadout,
position, yaw, AI and flags such as `invulnerable` or `unarmed` — into the
running scene. It builds each ship from a `ShipLoadout`, groups the two
starting sides as group 0 (friendly, player first) and group 1 (hostile),
and exposes later arrivals as numbered groups with per-ship alive flags and
remaining rockets. Conquest fights, the large-combat scenario and the
weapon range are all this class or a thin subclass of it. Ships themselves
come from `combat::buildShip` (`src/combat/shipbuilder.h`), which fits a
hull from the roster with guns, shield, energy tier, rockets and hull
strength from a `ShipLoadout`, and `combat::formation` lays a fleet out in
a V behind a given depth. The scene's cover comes from
`procedural::generateCoverLayout` / `buildCover`
(`src/procedural/covergenerator.h`, `coverlayout.h`), so arena debris is
deterministic per seed and independent of the encounter fought in it.

## The Conquest stack

```mermaid
flowchart LR
    subgraph Server["Server process"]
        Host["ConquestHost"]
        World["ConquestWorld"]
        Session["ConquestSession (authority)"]
        Arena["CombatInstance"]
        Host --> Session
        Session --> World
        Host --> Arena
    end
    subgraph Client["Client process"]
        Conn["ConquestClient"]
        Replica["ConquestReplica"]
        Conn --> Replica
    end
    Replica -->|"commands"| Host
    Host -->|"layout, state, combat port"| Conn
    Arena -->|"combat server port"| Client
```

*One Conquest host serves the strategic session over TCP; each client holds a
replica of the session and is handed the port of a fight when one concerns
it.*

`ConquestWorld` (`conquestworld.h` and its `conquestworld*.cpp` parts) is the
simulation of one solar system: nodes on elliptical orbits around a sun
(planets, stations, moons, belts, hidden wrecks), fleets that sail between
them, and the faction wars, treasuries, patrol replacement and crime/heat
model that drive the strategic game. It runs in real time only while at
least one player fleet exists on the map. When two fleets of different
factions meet, the world auto-resolves the fight with
`resolveBattle`/`LiveBattle` (`conquestbattle.h`) — unless a player is
involved, in which case it opens a `PendingCombat` that locks both fleets
until the combat layer reports back or the time-out expires. Passing fleets
can join either side of a live fight, and a player can convert a running AI
engagement into a played one. `completeCombat` applies the outcome and
removes fleets left without ships; `catchUp` plays up to `MaxAwaySeconds`
of idle time when a saved world is picked up again.

`ConquestSession` (`conquestsession.h` and its `conquestsession*.cpp`
parts) is one player's game on that world: the fleet, credits, cargo,
captives, equipment inventory, crew roster, jobs and the mode machine
(`Map`, `Docked`, `Briefing`, `Combat`, `Report`, `Contact`, `Ended`).
World simulation advances only in map mode — docking, contacts, briefings,
fights and reports freeze the strategic world rather than letting it run
on — and a session can fly a briefing or auto-resolve it, with the latter
settled by `resolveBattle` on the session's own random state. The roster
and economy are separate from the ship INI defaults: hulls, loadouts, gear
tiers, prices, crew needs and wages live in `conquesteconomy.h`,
`conquestcrew.h`, `conquestfleet.h` and `conquestfactions.h`, and the
calendar (`conquestcalendar.h`, one year per HAVEN revolution) drives
recurring wage and tax payments. `ConquestBalance` (`conquestbalance.h`)
is the headless harness that simulates whole worlds and player progressions
to keep the economy and the AI war in range; `conquestsessiondetail.h` and
`conquestworlddetail.h` hold the helpers and tuning constants the
implementation files share.

Persistence is per-campaign: `ConquestSession::save`/`load` (in
`conquestsessionwire.cpp`) serialize the world and the player to a byte
stream, refuse to save when there is no fleet left, and let the world run
for the time it was away on load. The save file itself
(`conquestsave.cpp`) writes the world state through the same wire helpers
with a magic number and version, so a mismatched or corrupt save is
discarded rather than half-applied. The host autosaves when a player docks
and every 30 seconds of connected play, writes through a temporary file
that is renamed over `conquest.sav`, and on shutdown saves only if somebody
actually played; a campaign whose fleet is gone for good removes its save.
An unreadable save leaves the freshly built campaign in place, and write or
rename failures are not surfaced, so a UI action alone does not prove the
campaign was persisted. The server executable keeps the campaign in
`conquest.sav` by default; `VL_CONQUEST_SAVE=off` (or another path)
redirects or disables it, `VL_COMBAT_PROCESSES=on` moves fights into
separate processes, and `VL_CONQUEST_DEBUG` enables the session's debug
commands.

## Hosting, replication and the client

`ConquestHost` is the authoritative server side. It listens on a TCP port
(loopback for single player, any interface for a multiplayer lobby), keeps
one `ConquestSession` per player keyed by the identity the client greets
with, and validates every action the players send as a typed `Command`
(`conquestcommand.h`) against their session. A single-player game starts at
once; a multiplayer game waits in the lobby until every connected player is
ready, and the server ends when the host — the first player on the server's
own machine — leaves.

Every `update` the host accepts new connections, pumps and decodes each
peer's messages (`Hello`, `Ready`, `Command`; a malformed message closes
the link), detaches players that left, then advances the game. The world
runs in fixed 1/30-second steps and only while its host is connected —
catch-up time is capped at 0.25 s so a slow frame cannot skip through the
map — and in multiplayer it also pauses while every pilot is docked or in a
fight. After the strategic step the host drives the combat hand-off (see
below) and publishes: layout goes out whenever a session's
`layoutRevision` moves, state every 0.05 s with the command acknowledgement
piggybacked so a client never flashes back to stale data, and a combat
message carries the arena port, the world's halted flag and the join offers
for a running fight. The server executable's `runConquest` loop calls this
`update` in real time (about 5 ms between iterations), waits up to two
minutes for the first player, and stops once the host has left.

`ConquestClient` is the player's end: it connects, keeps a `ConquestReplica`
(a `ConquestSession` subclass that runs no rules — every action is encoded
as a command and handed to the server's sink, and the only local prediction
is the mode change that makes a button press feel immediate), and learns the
lobby, the combat port and the join offers for a running fight from the
host. `ConquestConnection` is the non-blocking, length-prefixed TCP link;
`conquestwire.h` provides the byte reader/writer both sides use, and
`writeLayout`/`readLayout` and `writeState`/`readState` on the session and
the world (in `conquestsessionwire.cpp` and `conquestworldwire.cpp`) encode
the layout and state snapshots the replica decodes.

The client game state (`GamePlay`) either holds a local `ConquestSession`
or a `ConquestClient`+`ConquestReplica` pair and switches its presentation
between the map (`ui/conquestmap*.h`) and the docked station screens
(`ui/conqueststation.h`) according to the session's mode. When the session
says a fight is available, the client connects to the announced port and
joins the combat world as a remote player.

## From briefing to battle and back

<!-- openwiki: mermaid parse failed and this diagram was converted to a text fence so it does not break rendering. Fix the diagram source and restore the mermaid fence. Parser error: Heuristic: a semicolon inside a label breaks rendering; rephrase the label. -->
```text
flowchart TD
    Briefing["Session in Briefing mode"] -->|"beginCombat"| HostCheck{"Host: fighter()"}
    HostCheck -->|"plan + arena"| Arena["ConquestArena or RemoteCombatInstance"]
    HostCheck -->|"arena failed"| Fallback["endCombat(true)"]
    Arena -->|"port"| ClientJoin["Client joins combat server"]
    ClientJoin -->|"player joined"| Sim["Simulation runs; fleets may join"]
    Sim -->|"hostiles destroyed"| Won["CombatOutcome::Success"]
    Sim -->|"friendly side wiped"| Lost["CombatOutcome::Failure"]
    Sim -->|"player dropped or fight aborted"| Abort["flagship lost or fleets unfought"]
    Won --> Settle["Host applies rockets, ally outcomes, endCombat"]
    Lost --> Settle
    Abort --> Settle
    Settle -->|"flagshipAlive"| Report["Session Report mode"]
    Settle -->|"flagship lost"| Ended["Session Ended or respawn"]
```

*A fight starts from a session briefing, runs as an isolated combat world the
player connects to, and its result is folded back into the strategic session.*

When a session reaches `Combat` mode the host builds a
`ConquestCombatScenario::Plan` from the briefing — the player's fielded
fleet, the hostile wave and the invulnerability flag — and starts a
`CombatInstance` (`combatinstance.h`). By default that is a `ConquestArena`
in the same process: it resets the world, creates a `SimulationSession` and
a one-player `TcpServer` on an ephemeral port, and waits for the player to
join before advancing the simulation. A player who never joins within the
time-out preserves both fleets unfought; a player who joined and then drops
is counted as having lost the flagship. The arena's `FightCampaign` adapter
supplies the combat `TcpServer` with hostility and actor information — not
the strategic economy — and guests (a wingman, a spectator or another
player's fleet) are admitted through the host while the fight runs.

`RemoteCombatInstance` (`remotecombat.h`) moves the fight into a separate
process: the host opens a loopback control port, launches the same
executable with `--combat-instance`, sends the plan over the wire
(`conquestarenaplan.h` encodes it), and receives status reports a few times
a second. The campaign never touches the combat world directly — every
feed (friendly or hostile arrivals, guests, a forced result, an abort) is a
message to the instance, and every read is from its latest reported state —
so a fight can be isolated without changing the campaign's flow. If the
process stops answering, the fight counts as lost.

Back on the host, `updateCombat` feeds the running arena from the world
(fleets that pass by join as allies or hostile reinforcements) and, once the
arena is finished, settles the fight into the session: the surviving
rockets, the ally outcomes and the flagship's fate go into
`ConquestSession::endCombat`, which rolls loot, advances jobs, moves the
mode to `Report` or `Ended` and, on a lost flagship in a shared campaign,
recovers the routed fleet at home instead of restarting the campaign.

## Testing and boundaries

`test/combat/testcombat.cpp` covers the runner's success, player loss, ally
survival, abort, time-limit and salvage paths, the scenario's AI assignment,
groups and listeners, and ship handling. `test/campaign/testconquest.cpp`
exercises the world's timing, contacts, economy, crew, wars, save/load,
replica and balance behaviour. `test/campaign/testconquestnetwork.cpp`
drives the host and client over real sockets: lobby start, command
replication, the world pausing while docked, a routed player's return, a
second player watching or joining a fight, per-player saves, the
join-timeout, the remote combat process and its protocol handshake.

For the combat scene itself see [world simulation](world-simulation.md);
for the voxel ships and damage model see [voxel ships and damage](../concepts/voxel-ships-and-damage.md);
for the client/server split see [client-server simulation](client-server-simulation.md).
