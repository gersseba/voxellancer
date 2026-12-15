---
type: quickstart
title: Quickstart
description: Repository orientation and task-routing map — what Voxellancer is, how to build, run and test it, and which wiki page to read for each kind of change.
tags: [quickstart, build, cmake, vcpkg, game-modes, onboarding]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
sources:
  - id: openwiki-source-68180d68a9748362b67ca1a4
    resource: repo://.vscode/tasks.json
  - id: openwiki-source-d44494ef3e497fea81240ef8
    resource: repo://CMakeLists.txt
  - id: openwiki-source-23775c3de52f3ab95a13cb8b
    resource: repo://README.md
  - id: openwiki-source-d364d949938a433276255c32
    resource: repo://src/main.cpp
  - id: openwiki-source-4b8e7dce368774e92d99ea30
    resource: repo://test/CMakeLists.txt
  - id: openwiki-source-d4939e4b14b37d83d28e6f47
    resource: repo://tools/agent-check.cmake
  - id: openwiki-source-2c1d10bd52d032cd62ce51a3
    resource: repo://tools/agent-check.ps1
  - id: openwiki-source-e5f16f12834d4a9e509c9cf3
    resource: repo://tools/run-web.py
  - id: openwiki-source-2d91624eff54e273af6563a8
    resource: repo://vcpkg.json
  - id: openwiki-source-0b4864f8b98013d73ea2ee48
    resource: repo://web/CMakeLists.txt
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
---

# Quickstart

Voxellancer is a voxel-based space combat game with an authoritative client-server architecture. The **client** (`voxellancer-client`) is a graphical application that can either host an in-process simulation or connect to a headless **dedicated server** (`voxellancer-server`) over TCP. Both share the same world-simulation code, so offline play and multiplayer run identical physics, AI, and damage logic.

## Orientation

| Area | What lives there |
|---|---|
| `src/main.cpp` | CLI parsing, game-mode dispatch, window/GL/context init, main loop |
| `src/gamestate/` | Client-side game states and scenes (intro, gameplay) |
| `src/world/`, `src/simulation/`, `src/physics/`, `src/collision/` | Server-side simulation kernel, physics, collision detection |
| `src/campaign/conquest/` | The conquest campaign (host/client session, world map, fleets, battles, economy) |
| `src/combat/` | The generic Combat encounter runner used by scripted scenarios and conquest |
| `src/voxel/`, `src/worldobject/`, `src/equipment/` | Voxel clusters, ships, weapons/shields/engines, damage pipeline |
| `src/ai/`, `src/input/`, `src/ui/` | AI tasks, player input, HUD/UI stack |
| `src/scripting/` | Embedded Lua bindings and event polls |
| `src/server/`, `src/protocol/` | Dedicated server protocol and TCP transport |
| `src/web/` | Emscripten/WebGPU port (effect lab / browser game) |
| `test/` | bandit unit-test suite |
| `tools/` | `agent-check` build/test/run harness plus auxiliary tooling |
| `data/` | ini/property-driven game data (ships, equipment, scenarios) |

## Prerequisites

- **Visual Studio 2022** (the `agent-check` harness selects the VS 2022 x64 generator for the main tree; the codebase requires C++17)
- **CMake ≥ 3.21**
- **vcpkg** in manifest mode (`vcpkg.json` at the root pins the dependency set)

The root `CMakeLists.txt` resolves these packages: `glm`, `OpenGL`, `GLEW`, `glfw3`, `SFML 3` (audio, network, system), `Lua`, `OpenMP`, and `bandit` (test-only). SFML 3 targets are mapped back to the legacy `sfml-*` names the sources link against. The OpenGL stack (GLEW/GLFW) is skipped when compiling under Emscripten. These libraries are provided through the vcpkg manifest (`vcpkg.json`), which the agent-check harness locates via `VCPKG_ROOT`.

## Build, test, and run — the `agent-check` harness

The supported entry point for Windows checks is **`tools/agent-check.ps1`**, a thin wrapper that forwards to the cross-platform CMake script **`tools/agent-check.cmake`**:

```powershell
# Configure + build all four toolchains (client, server, web-if-Emscripten, tests)
.\tools\agent-check.ps1 -Mode Build -Verbose

# Build and execute the full bandit suite (all_tests)
.\tools\agent-check.ps1 -Mode Test

# Run a game mode after ensuring the build is up to date
.\tools\agent-check.ps1 -Mode Run -Scenario combat
.\tools\agent-check.ps1 -Mode Run -Scenario scenario -ScenarioName defense
.\tools\agent-check.ps1 -Mode Run -Scenario effectlab
.\tools\agent-check.ps1 -Mode Run -Scenario conquest -ConquestHost 127.0.0.1:24680

# Auxiliary tools (e.g. ship-design validation)
.\tools\agent-check.ps1 -Mode Tool -ToolName shipDesigns
```

The same harness runs without PowerShell: `cmake -P tools/agent-check.cmake` with `-DVL_MODE=…`. It requires `VCPKG_ROOT` (or an explicit `-DVCPKG_ROOT`) and drives the vcpkg CMake toolchain. Under the hood it configures two build trees — a Ninja **host-tools** tree for code generators (`gridaao-generator`, `voxelizer`) and a **VS 2022 x64** main tree — then drives the requested targets. In Run mode `-Scenario` selects among `contract-run`, `scenario`, `effectlab`, and `conquest`.

<!-- openwiki: mermaid parse failed and this diagram was converted to a text fence so it does not break rendering. Fix the diagram source and restore the mermaid fence. Parser error: Heuristic: an unescaped angle bracket inside a label breaks rendering; rephrase the label. -->
```text
flowchart TD
    subgraph Harness["agent-check harness (tools/agent-check.cmake)"]
        B[Build] -->|client, server, web, all_tests| T[VS2022 main tree]
        Tst[Test] -->|all_tests only| T
        R[Run] -->|contract-run / scenario / effectlab / conquest| T
        Tool -->|shipDesigns, csvZip, docs| Aux
    end
    subgraph Targets["CMake targets"]
        C[voxellancer-client<br/>graphical client]
        S[voxellancer-server<br/>headless dedicated server]
        SV[voxellancer-shipviewer<br/>asset preview]
        W[voxellancer-web<br/>Emscripten/WebGPU effect lab]
        AT[all_tests + engine_tests<br/>voxel_tests, worldobject_tests]
    end
    T --> C & S & SV & AT
    B -.->|if emcmake available| W
```

Build gating is option-driven: `OPTION_BUILD_CLIENT` builds the graphical client **and** shipviewer, `OPTION_BUILD_SERVER` the headless server, `OPTION_CREATE_TEST` the bandit suite. The web build is a separate project (`web/CMakeLists.txt`) driven through Emscripten (`emcmake`) and produces `voxellancer-web.html`; the dedicated server is not available under Emscripten. See [Build, Test, and Tooling](development/build-and-test.md) for the full matrix.

## Game modes (client CLI)

`voxellancer-client --mode <mode>` selects what the executable runs; the default is the interactive **menu**:

| Mode | Flag(s) | Purpose |
|---|---|---|
| Menu *(default)* | — | Interactive main menu; conquest can be launched from here |
| `contract-run` | `--file <contract.ini>` | Headless contract execution — runs a scenario contract, optionally records a deterministic replay (`--record`), and can exit after N seconds (`--headless-seconds`) |
| `scenario` | `--scenario <name>` | Run a named scripted scenario (defaults to `combat`) |
| `combat` | — | Alias that starts the default combat scenario |
| `conquest-menu` | — | Open the conquest campaign menu inside the client |
| `conquest-host` | `--host`, `--port`, `--min-players`, `--max-players`, `--spectators`, `--campaign-slots` | Host a networked conquest campaign |
| `conquest-join` | `--join <address>` (repeatable) | Join a conquest campaign as a client |
| `effect-lab` | — | Browser-oriented effect tuning lab (also the WebGPU build) |
| `benchmark` | `--benchmark-name <n>` | Run a performance benchmark and exit |

Common flags: `--server <addr:port>` joins a dedicated server instead of hosting locally, `--player <name>`, `--fullscreen`, `--vsync`, `--fov`, `--data <dir>` (repeatable), `--language`. Multiplayer without a `--server` makes the client spawn a local `voxellancer-server` process and connect to it.

<!-- openwiki: mermaid parse failed and this diagram was converted to a text fence so it does not break rendering. Fix the diagram source and restore the mermaid fence. Parser error: Heuristic: an unescaped angle bracket inside a label breaks rendering; rephrase the label. -->
```text
flowchart LR
    CLI[voxellancer-client --mode] --> Menu[menu<br/>default]
    CLI --> CR[contract-run<br/>headless contracts]
    CLI --> SC[scenario / combat]
    CLI --> CQ[conquest-menu]
    CLI --> CQH[conquest-host]
    CLI --> CQJ[conquest-join]
    CLI --> EL[effect-lab]
    CLI --> BM[benchmark]
    Menu -->|conquest launcher| LSP[spawn local<br/>voxellancer-server]
    CQH & CQJ --> Net[conquest session over TCP]
    SC & CR --> Combat[Combat encounter runner]
    Combat --> Sim[World simulation<br/>shared with server]
```

## VS Code tasks

`.vscode/tasks.json` now contains only three convenience **shell** tasks — `start game` (`voxellancer-client.exe`), `start effect lab` (`tools/run-web.py --effect-lab-only`), and `start browser game` (`tools/run-web.py --game-only`). Building and testing are driven through the `agent-check` harness above rather than dedicated VS Code build tasks.

## Where to go next

Pick the page that matches the change you want to make:

| I want to… | Read |
|---|---|
| Understand how the client boots, parses CLI flags, and runs the main loop | [Application Runtime and Game States](architecture/runtime.md) |
| Understand the authoritative server, networking, snapshots, and prediction | [Client-Server Simulation and Networking](architecture/client-server-simulation.md) |
| Change world update logic, physics, movement, or collision | [World Simulation, Physics, and Collision](architecture/world-simulation.md) |
| Work on the conquest campaign or combat encounters | [Conquest Campaign and Combat Encounters](architecture/campaigns-and-combat.md) |
| Touch AI tasks, input handling, or HUD/UI | [AI Tasks, Input, and HUD/UI](architecture/ai-and-ui.md) |
| Modify ships, voxels, equipment, or the damage pipeline | [Voxel Ships, Equipment, and Damage](concepts/voxel-ships-and-damage.md) |
| Build, test, or use the tooling in detail | [Build, Test, and Tooling](development/build-and-test.md) |
| Tune combat effects, particles, or shaders in the Effect Lab | [Combat Effects, Particles, and the Web Effect Lab](development/combat-effects.md) |
| Write Lua missions or scenarios | [Lua Scripting and Missions](integrations/lua-scripting.md) |
| Add or tune game data (weapons, shields, engines, config) | [Authoring Game Data and Config](workflows/content-authoring.md) |
| Create and validate a new ship | [Creating and Validating Ships](workflows/ship-creation.md) |
