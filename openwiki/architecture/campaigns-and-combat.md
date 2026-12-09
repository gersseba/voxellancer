---
type: architecture
title: Campaigns and combat ownership
description: Explains reusable combat scenes, Contracts progression, and the separate Conquest world, session, network host and persistence boundaries.
tags: [campaign, combat, contracts, conquest, authority, persistence]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
---

# Campaigns and combat ownership

Combat is the flight-and-shooting simulation; campaigns decide why a fight
happens and what its result means. `src/combat/combat.h` defines the reusable
boundary. `CombatSpec` supplies hostile and allied ships, AI settings, cover,
engagement distance and optional failure conditions. `CombatRunner` spawns the
scene, evaluates it once per simulation tick and returns a `CombatResult` with
outcome, survivors, elapsed ticks, player hull state and removed-hostile
equipment. It does not award credits or advance a route.

## Contracts

`ContractsCampaign` adapts `ContractRun` to the variant-neutral `Campaign`
interface consumed by `TcpServer`. The interface exposes player membership,
controlled/view actors, combat activity, hostility, action packets and status
packets. The adapter decodes contract actions, delegates validation to the run,
and requests refreshed ship content after an accepted repair.

`ContractRun` owns the route, station economy, player loadouts, inventory,
mission deployment, rewards and checkpoints. Its route combines attack,
encounter and base nodes; `contractlevel` and `contractthreat` select the
encounter specification. Deployment builds a `CombatSpec`; completion consumes
the result rather than moving route or loot logic into `CombatRunner`.

The loadout records equipment per mount cell, shield selection and upgrade
stacks. Shop and fitting actions modify this authoritative state and
`applyLoadout` projects it onto the actual world ship. Reward choices can grant
credits, weapons, shield equipment or damage/shield/energy upgrades. Salvage
rolls use equipment recorded from destroyed hostiles, and remain campaign policy.
The solo checkpoint restores a station state rather than a fight in progress;
see [client-server simulation](client-server-simulation.md).

## Conquest layers

Conquest is implemented, not just a planned campaign variant. It uses its own
strategic session/host transport rather than a `Campaign` adapter for the map:

| Layer | Responsibility |
|---|---|
| `ConquestWorld` | Seeded nodes, lanes, orbiting bodies, fleets, movement, contacts, pending battles, faction wars and treasuries |
| `ConquestSession` | Player fleet, mode transitions, briefing/report flow, docking, market, jobs, crew, gear, ownership and commands |
| `ConquestHost` / `ConquestClient` | Authoritative strategic session and replicated layout/state with command acknowledgements |
| `ConquestArena` | Temporary authoritative combat server for a player fight |

Session simulation advances only in map mode. Docking, contact, briefing,
combat and reports therefore do not run the strategic world as if map travel
were continuing. The session supports both flying a briefing and auto-resolving
it. Non-player fleet battles are resolved in the strategic layer; player
contacts lock the participants until the caller supplies the result or the
pending encounter expires.

Owned hulls, crew, equipment and cargo interact: ships need captains to field,
shipyard stock depends on the base and faction, fitting validates hull/mount
capabilities, and wages accrue by played world years and are settled at docking.
The roster and economy are separate from the model's INI default loadout.
Consult `conquestsession`, `conquesteconomy`, `conquestcrew` and `conquestwar`
before adding new progression policy.

## Conquest hosting and combat hand-off

The native host accepts one greeted player over loopback. It advances the
session in 1/30-second steps while that player is connected, caps accumulated
catch-up time at 0.25 seconds, and publishes changed layout/state. A malformed
message closes the connection.

Entering combat creates a `ConquestArena`, with its own server world,
`SimulationSession` and combat `TcpServer` on an ephemeral port. The host
announces that port; the graphical client joins using remote-preview rendering.
The arena does not simulate before a player joins. Join timeout preserves the
unfought fleets, whereas disconnecting after joining counts as a lost flagship.
The arena's small `FightCampaign` adapter supplies combat hostility/actor
information, not the strategic economy.

`ConquestHost` loads a versioned save, autosaves after 30 seconds of connected
play and saves on destruction only if someone played. It writes through a
temporary file; a terminally lost campaign removes its save. Invalid saves
currently leave a newly constructed campaign, and write/rename failures are
not consistently surfaced: do not infer durable persistence from a UI action
alone. Session loading applies bounded away-time catch-up; crew wage policy is
tested separately to avoid charging unplayed years as ordinary wages.

## Extension boundaries and checks

`tools/check-contract-boundary.cmake` rejects campaign references in
`src/combat/`, variant-specific code in the common interface, and campaign
includes outside an explicit seam list. The harness runs this check. New
campaign behavior belongs in its variant; new reusable combat conditions belong
in `CombatSpec`/`CombatRunner`. Combat specifications are currently native C++;
the Lua mission system is a different integration.

`test/combat/testcombat.cpp` covers success, player loss, ally survival, time
limits and salvage. `test/campaign/testconquest.cpp` covers world timing,
contacts, economy, crew, strategic wars, save/load and replica behavior.
Contract integration coverage lives in `test/server/testtcpserver.cpp`.
For mechanics inside a fight, see [world simulation](world-simulation.md);
for ship data, see [content authoring](../workflows/content-authoring.md).
