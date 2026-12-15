---
type: architecture
title: Client-server simulation and replication
description: Explains how Voxellancer runs an authoritative simulation server, connects the graphical client over TCP or an in-process loopback, and presents replicated state with interpolation and bounded prediction.
tags: [architecture, networking, simulation, client, server]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
sources:
  - id: openwiki-source-d44494ef3e497fea81240ef8
    resource: repo://CMakeLists.txt
  - id: openwiki-source-8926abec0d4cf04126788739
    resource: repo://src/client/inputpredictor.cpp
  - id: openwiki-source-18f8ead36ee6202ab5e3f24e
    resource: repo://src/client/localserverprocess.cpp
  - id: openwiki-source-b82ef5c901a3fbc4495245b4
    resource: repo://src/client/main.cpp
  - id: openwiki-source-2ce52da9cc930020be899541
    resource: repo://src/client/snapshotinterpolator.cpp
  - id: openwiki-source-cf58f241ea68f7f08c05fa0f
    resource: repo://src/client/tcpclient.cpp
  - id: openwiki-source-dd6600ebcef6778c27688c55
    resource: repo://src/gamestate/gameplay/running/gameplayrunning.cpp
  - id: openwiki-source-d364d949938a433276255c32
    resource: repo://src/main.cpp
  - id: openwiki-source-36328e859be5e981e9b4d833
    resource: repo://src/protocol/serverprotocol.h
  - id: openwiki-source-f3b131cfec992caceffcc7b6
    resource: repo://src/server/main.cpp
  - id: openwiki-source-bd9ee3e5f4c4b40eba3d2469
    resource: repo://src/server/tcpserver.cpp
  - id: openwiki-source-1d45275644c29e0703c39d51
    resource: repo://src/server/tcpserver.h
  - id: openwiki-source-5755e4066d8d2af940b39780
    resource: repo://src/simulation/simulationsession.cpp
  - id: openwiki-source-7b722948afd514b26fa2b16c
    resource: repo://src/utils/simulationtickrunner.h
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
---

# Client-server simulation and replication

Voxellancer separates authoritative gameplay state from graphical presentation.
`voxellancer-server` owns the simulation and accepts client input; `voxellancer`
renders the game, samples player input, and displays the server's replicated
world. The separately built `voxellancer-client` is a headless transport and
integration probe, not the graphical game client: it connects to a port, sends a
demonstration input command, and waits for it to be acknowledged and reflected in
a later snapshot. The detailed world update order is covered in
[world simulation](world-simulation.md), while this page follows data between the
processes.

## Runtime boundary

The standalone server creates a `World::Mode::Server`, loads shared game data
and the selected scenario, and owns a `SimulationSession` and `TcpServer`.
During normal operation, simulation advancement and network polling run
sequentially on the same server thread.

Normal graphical startup opens the main menu. From the menu, singleplayer and
multiplayer are launched through callbacks that spawn a sibling
`voxellancer-server` with `LocalServerProcess` and connect asynchronously,
without blocking the menu. `LocalServerProcess` resolves the matching
`voxellancer-server` executable next to the running client, builds scenario
arguments, starts the child process, and stops it on exit. Conquest singleplayer
spawns `voxellancer-server --scenario conquest --listen`; Conquest multiplayer
hosting adds `--lobby`. The connection runs on a worker thread
(`std::async`/future) and is handed back to the graphical thread for polling and
presentation once established. Startup errors are shown and logged, and owned
server processes are stopped on exit.

The synchronous pre-GLFW connection remains only for non-menu paths such as
`--local-singleplayer`, `--server-preview`, and `--multiplayer-client` used by
benchmarks and integration probes. There, `connectToLocalServer` reserves a free
loopback port, starts the server, and blocks until a `TcpClient` connects before
the window is created. The menu-driven path does not use this synchronous route.

There is no longer a browser-specific `LocalContractSession`: the contracts
campaign was removed, and `src/client/localcontractsession.cpp` no longer
exists. In-process replication is still supported generically through
`LocalStream::createPair()`, which returns two paired endpoints polled on the
same thread; `TcpClient::connectInProcess` and the `TcpServer` in-process
constructor use a pair instead of a TCP socket. Conquest has its own strategic
host/replica connection and a temporary combat-server hand-off; see
[campaigns and combat](campaigns-and-combat.md).

With `--target-players`, the server accepts clients into a lobby before loading
the scenario or advancing simulation ticks. It waits for the configured number
of clients, then loads the selected scenario, assigns one ship actor to each
connection, sends actor assignments and initial snapshots, and broadcasts that
the world has started. The player target is bounded by the server's 16-client
limit, and the lobby wait has a deadline in benchmark mode. Without a
target-player lobby, the server follows its immediate scenario startup path.

## Server entrypoint

`voxellancer-server` is driven by `src/server/main.cpp`. Its usage is
`voxellancer-server [--scenario battle|benchmark|conquest|conquest-balance|ai-comparison|ai-duel [--duel index]] [--listen] [--lobby] [--listen-port port] [--target-players count]`.
`--listen` (or `--listen-port`, or `--target-players`) is required for any
networked scenario; the standalone AI experiments (`ai-comparison`, `ai-duel`)
and `conquest-balance` run without a listener. The server builds a headless
`SimulationSession` and ticks it in a loop (`runServer`): each iteration
advances the session by the elapsed wall-clock time, then calls
`server.poll()`. It also emits per-second network statistics gathered from
`server.clientStatistics()`.

The scenario selects the interest radius and scenario population: `benchmark`
uses a 1,500-unit radius (large combat), everything else uses the 650-unit
default. The benchmark/large-combat path integrates `BenchmarkProfiler`
(scoped CPU metrics such as `ServerPoll` and `ServerSnapshotBuild`, plus
counters) and writes a JSON report of per-tick simulation and network-poll
timings.

## Authoritative simulation

`SimulationTickRunner` advances at a fixed 30 Hz. A single advance runs at most
five catch-up ticks; any remaining elapsed time stays in the accumulator for a
later advance. The server queues bounded, sequenced input commands and applies
them at simulation tick boundaries before updating the world. Collision,
damage, weapon effects, missions, object lifecycle, and resulting transforms
are server-owned; clients send input intent, not authoritative transforms or
damage outcomes.

The graphical client schedules remote input two simulation ticks ahead. The
server validates each command against the assigned ship (actor validity and
protocol encoding) and rejects it when the per-actor queue is full, applies
accepted state at a tick boundary via `advanceToTick`, and acknowledges each
result. Input is therefore ordered against simulation ticks rather than
render-frame timing.

## TCP protocol and replication flow

The transport uses SFML TCP sockets (or a paired `LocalStream` in-process). The
server binds to the local host by default, or to all interfaces when constructed
with `anyInterface` (used by Conquest multiplayer hosting). It allows up to 16
clients. Each TCP frame has a four-byte little-endian payload length followed by
a protocol-version byte and a message-type byte. The current protocol version is
39 (`voxellancer::protocol::ProtocolVersion`); a version mismatch is rejected
rather than negotiated. TCP supplies reliable, ordered delivery for all
messages; there is no separate UDP snapshot channel.

At 30 simulation ticks per second, the server sends snapshots every two ticks
(15 Hz). Each client receives entities within its interest radius, plus its
assigned actor; the normal battle radius is 650 world units, while the
large-combat/benchmark server path uses 1,500. Snapshots are per-client baseline
deltas. When an entity first becomes visible, the server also sends its
definition key, voxel state, and equipment state. Subsequent equipment changes
and authoritative voxel damage/removal, shield-hit, weapon-fired, and
mission-state events use separate typed messages. Projectile impacts also have
authoritative events. Snapshot state includes transforms, velocities,
shield/hull/energy fractions, scale, maximum mass, and engine state. Campaign
actions and status remain validated server-side rather than being inferred from
presentation.

```mermaid
sequenceDiagram
    participant C as TcpClient
    participant S as TcpServer
    participant W as SimulationSession
    C->>S: connect TCP or LocalStream
    S-->>C: actor assignment
    S-->>C: full snapshot baseline
    loop every simulation tick
        C->>S: input command two ticks ahead
        S->>W: validate and queue for actor
        W-->>S: apply at tick boundary
        S-->>C: input acknowledgement
        S-->>C: snapshot delta and typed events
    end
    C->>S: snapshot resync request
    S-->>C: full snapshot baseline
```

The diagram shows connection and actor setup, the per-tick input/snapshot loop,
and the resynchronization path.

If a client cannot apply a snapshot delta, it requests a resynchronization. On
the client, `requestSnapshotResync` clears the replica state, all pending
event queues, the entity contents, and the snapshot interpolator, resets the
snapshot sequence to zero, and sets a `resyncPending` flag. While that flag is
set, `processFrames` discards state-dependent messages from the old baseline
(voxel removal/damage, shield-hit, weapon-fired, mission-state, and
projectile-impact events) and skips any snapshot delta whose baseline sequence
is non-zero, until a full snapshot (baseline sequence zero) arrives and clears
the flag. There is no separate expected-revision sentinel; resynchronization is
driven by the pending flag plus the baseline sequence check. On the server, the
resync handler clears that connection's snapshot and equipment baselines, resets
its snapshot sequence, and immediately sends a full snapshot. The server also
rate-limits resync requests: a connection that has already resynced cannot
request another within the snapshot interval.

## Client presentation and prediction

The client interpolates position, orientation, velocity, engine state, and the
shield/hull/energy fractions between the two most recent snapshots
(`SnapshotInterpolator`). Rendering runs on a render tick that trails the newest
snapshot by an interpolation delay of 50 ms (`RemoteInterpolationDelaySeconds`).
When rendering beyond the newest snapshot, it extrapolates remote position and
orientation for at most 50 ms (`MaxPredictionSeconds`). Entity content changes
(definition, voxel, and equipment state) are drained per change and rebuilt into
renderable voxel clusters in the scene: each voxel's visuals come from
`remoteVoxelVisuals` (which resolves engine/weapon equipment visuals or falls
back to base slot colors), and the cluster center is the density-weighted
`remoteVoxelCenter`.

The controlled ship is predicted from the latest authoritative state, replicated
engine and mass data, and pending input commands, with a four-tick prediction
limit (`InputPredictor::MaxPredictionTicks`). Each later authoritative snapshot
becomes the new reconciliation point, and acknowledged commands are removed from
the pending queue. This prediction is presentation support, not a second
authority: it does not simulate collisions or decide combat outcomes.

`GamePlayRunning` consumes the replicated stream each frame: it polls the
`TcpClient`, drains acknowledgements and typed events, samples interpolated
replicas into `remoteReplicaSnapshots`, and runs `InputPredictor` for the
controlled actor. Remote input commands are queued two ticks ahead of the latest
snapshot tick with a one-tick prediction target, bounded by a 128-entry pending
queue.

## Operational limits and tests

The server listener binds only to the local host unless explicitly constructed
with `anyInterface`. The path has no authentication or encryption layer and is
intended for local development and LAN-style hosting, not internet hosting. The
simulation and socket polling also share one thread, so network-load and
hosting-capacity behavior must be measured before changing that ownership model.

Protocol encoding and validation are covered in `test/protocol`; server/client
flows, lobby startup, actor assignment, snapshots, resynchronization, and event
replication are covered in `test/server`; interpolation, voxel visuals, and
prediction have focused tests in `test/client`; and fixed-step/session behavior
is covered in `test/simulation`. See [application runtime](runtime.md) for
graphical startup and [build and test](../development/build-and-test.md) for
validation commands.
