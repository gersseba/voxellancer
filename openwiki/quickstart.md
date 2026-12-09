---
type: quickstart
title: Voxellancer quickstart
description: Routes contributors to relevant architecture, content, scripting, and validation documentation and summarizes the current build workflow.
tags: [quickstart, navigation, development, gameplay]
sources:
  - id: openwiki-source-68180d68a9748362b67ca1a4
    resource: repo://.vscode/tasks.json
  - id: openwiki-source-d44494ef3e497fea81240ef8
    resource: repo://CMakeLists.txt
  - id: openwiki-source-23775c3de52f3ab95a13cb8b
    resource: repo://README.md
  - id: openwiki-source-4b8e7dce368774e92d99ea30
    resource: repo://test/CMakeLists.txt
  - id: openwiki-source-2c1d10bd52d032cd62ce51a3
    resource: repo://tools/agent-check.ps1
  - id: openwiki-source-2d91624eff54e273af6563a8
    resource: repo://vcpkg.json
generated: { by: "copilot", at: "2026-11-19T09:46:20.407Z" }
verified:
  - by: openwiki/0.7.2
    at: 2026-11-19T09:46:20.407Z
---

# Voxellancer quickstart

Voxellancer is a C++ OpenGL prototype space-combat game built around editable
voxel ships. Lua scripts define scenarios and missions; native Contracts and
Conquest campaigns also drive reusable combat sessions. INI properties and
CSV/compact VXL clusters describe ships and equipment. Runtime data paths are
relative to the repository root.

## Find the right guide

| If you need to change... | Start here |
|---|---|
| Startup, input, game states, cameras, or rendering | [Application runtime and game states](architecture/runtime.md) |
| Contracts missions/rewards, Conquest strategy, or shared combat sessions | [Campaigns and reusable combat](architecture/campaigns-and-combat.md) |
| Client/server startup, authority, TCP protocol, replication, or prediction | [Client-server simulation](architecture/client-server-simulation.md) |
| World updates, spawning, collision ordering, or lifecycle | [World simulation and object lifecycle](architecture/world-simulation.md) |
| Shields, generator loss, damage, or structural breakage | [Voxel ships, collision, and damage](concepts/voxel-ships-and-damage.md) |
| Ships, equipment defaults, dual colors, or CSV/VXL formats | [Data-defined content authoring](workflows/content-authoring.md) |
| An original ship from a visual style and role brief | [Reference-driven ship creation](workflows/ship-creation.md) |
| Live gun/effect tuning or deterministic effect captures | [Combat-effects tooling](development/combat-effects.md) |
| Lua scenarios, mission APIs, bindings, or scriptable object keys | [Lua scenarios and mission scripting](integrations/lua-scripting.md) |
| CMake configuration, dependencies, or the test harness | [Build and test workflow](development/build-and-test.md) |

## Source layout

- `src/` contains the engine and game runtime.
- `data/` contains content and assets loaded by name at runtime.
- `test/` contains Bandit suites and Python content/tool tests.
- CMake independently gates graphical client, headless server and test targets.
- `tools/agent-check.cmake` is the cross-platform build/test/run entrypoint.
- `.github/skills/` defines task workflows, including reference-driven ships.

The native game starts at its menu and launches the relevant local campaign
server on demand. Browser solo Contracts instead uses paired in-memory
streams and an authoritative simulation inside the browser; it does not need
a hosted game server. See the runtime/networking guides before changing
startup, transport or authority.

Ship assets live in `data/worldobjects/ships/<name>/`: INI, compact VXL and,
for generated ships, reference/provenance files. A voxel has one functional
role and an independent visual color. Generic mounts describe layout; INI
equipment defaults describe the loadout. Campaign roster integration is
separate from adding a model.

## Build, test, or run

Install the C++ build prerequisites and bootstrap vcpkg. The harness discovers
it from explicit configuration, an existing build's toolchain or standard
locations such as `~/vcpkg`; `VCPKG_ROOT` is optional. The root `vcpkg.json`
manifest pins a registry baseline; Bandit is a separate bundled test dependency. See
[build and test](development/build-and-test.md) for platform setup.

From the repository root:

```sh
git submodule update --init
cmake -P tools/agent-check.cmake
```

Test mode checks the combat/Contracts source boundary, builds `all_tests` and
executes it. It does not separately build the game executable or run Python
suites. Release is the default; use `-DCONFIG=Debug` or
`-DBUILD_DIR=<path>` before `-P` as needed.

```sh
cmake -DMODE=Run -DRUN=LocalServer -P tools/agent-check.cmake
```

This builds and opens the native menu flow. To connect two separate clients,
run `StartServer` first, then `StartClient` in separate terminals. Run mode
defaults to `StartClient` if no selector is supplied. The harness also offers
`LocalContracts`, `ShieldShowcase`, `AiComparison`, `WeaponRange`,
`LocalLargeCombat` and `MultiplayerLargeCombat`; see the build guide for
options and output ownership.

VS Code exposes **start game**, **start browser game** and **start effect lab**.
These launch/build their respective runtime surfaces, not the test suite.
The PowerShell script remains a compatibility wrapper around the CMake harness.
See [build and test](development/build-and-test.md) for focused/headless suites,
browser prerequisites and benchmarks.
