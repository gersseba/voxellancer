---
type: architecture
title: Application runtime and game states
description: How the voxellancer binaries boot (CLI parsing, SDL/GL context, main loop) and how the client-side game states and scenes are structured across native, web, and ship-viewer entrypoints.
tags: [runtime, game-state, rendering, startup, emscripten]
sources:
  - id: openwiki-source-68180d68a9748362b67ca1a4
    resource: repo://.vscode/tasks.json
  - id: openwiki-source-d44494ef3e497fea81240ef8
    resource: repo://CMakeLists.txt
  - id: openwiki-source-a9076e43ad02acc175f927f9
    resource: repo://src/display/stereorenderinfo.cpp
  - id: openwiki-source-c1511177dbb2a9aad890cfcb
    resource: repo://src/display/viewer.cpp
  - id: openwiki-source-a62414eaa8b8051f79fdaef8
    resource: repo://src/etc/cli/commandlineparser.cpp
  - id: openwiki-source-448ef4559a59258a81e23693
    resource: repo://src/etc/contextprovider.cpp
  - id: openwiki-source-1a440e915107d39ccb794aed
    resource: repo://src/gamestate/game.cpp
  - id: openwiki-source-bcd42dfabfea26e2f2d1eef3
    resource: repo://src/gamestate/game.h
  - id: openwiki-source-11effaa43ec0e9d1206994a9
    resource: repo://src/gamestate/gameplay/gameplay.cpp
  - id: openwiki-source-c9d05f4c55af65127be86b1f
    resource: repo://src/gamestate/gameplay/gameplay.h
  - id: openwiki-source-95b4fb8f8d6299d2b8ca5e79
    resource: repo://src/gamestate/gameplay/gameplayscene.h
  - id: openwiki-source-dd6600ebcef6778c27688c55
    resource: repo://src/gamestate/gameplay/running/gameplayrunning.cpp
  - id: openwiki-source-d5d344ba349e004f9911dbe7
    resource: repo://src/gamestate/gameplay/running/gameplayrunning.h
  - id: openwiki-source-d364d949938a433276255c32
    resource: repo://src/main.cpp
  - id: openwiki-source-cede60f89394d9a58088a982
    resource: repo://src/player.h
  - id: openwiki-source-8c010a28b68ba61be26a1a54
    resource: repo://src/shipviewer/main.cpp
  - id: openwiki-source-7b722948afd514b26fa2b16c
    resource: repo://src/utils/simulationtickrunner.h
  - id: openwiki-source-ad4c1bb134ad7c6457e50f84
    resource: repo://src/web/main.cpp
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
---

# Application runtime and game states

Voxellancer has three application entrypoints: the native `voxellancer` executable
(`src/main.cpp`), the Emscripten browser build (`src/web/main.cpp`), and a small
standalone ship viewer (`src/shipviewer/main.cpp`). All three share the same
client-side state machinery rooted in `Game`, but differ in how they create the
window/GL context, drive the frame loop, and select the initial session.

## Native startup (`src/main.cpp`)

`main` is a thin orchestrator around two phases: `initialize()` and `mainLoop()`.

```mermaid
flowchart TD
    subgraph boot [Boot]
        A[parse CommandLineParser] --> B[load config, controls, settings]
        B --> C[ContextProvider: SDL window + GL context]
        C --> D[load WorldObject / Equipment properties]
        D --> E{mode?}
    end
    E -->|--server-preview| F[ServerPreviewScenario]
    E -->|--scenario *| G[local scenario e.g. aiduel, largecombat, weaponrange]
    E -->|--conquest-menu| H[ConquestScenario menu]
    E -->|--conquest-init-host / --conquest-init-join| I[ConquestScenario init]
    E -->|default| J[MainMenuScenario]
    F & G & H & I & J --> K[create Game + GamePlay with scenario]
    K --> L[mainLoop]
    subgraph loop [Frame loop]
        L --> M[updateTimer delta]
        M --> N[Game::update deltatime]
        N --> O[Game::draw]
        O --> P[SDL_GL_SwapWindow + poll events]
        P --> M
    end
    O --> Q[shutdown: cancel connects, delete Game, stop servers, SDL_Quit]
```

### Command line and display configuration

`CommandLineParser` (in `src/etc/cli/commandlineparser.*`) accepts:

- `--player <name>` — multiplayer player name used by menu Contracts.
- `--scenario <name>` — direct local scenario (`aiduel`, `largecombat`,
  `weaponrange`, `server-preview`, `mainmenu`). `conquest-menu` enters the
  ConquestScenario as the host menu; `conquest-init-host` and
  `conquest-init-join` enter the ConquestScenario with a conquest JSON init
  file as host or join client.
- `--simulation-config <path>` — overrides `data/config.ini` for the local
  `SimulationSession` when running a direct scenario.
- `--conquest-init-file <path>` — the conquest JSON passed to
  `--conquest-init-host` / `--conquest-init-join`.
- `--output-timings <path>` — writes per-frame simulation/render timings to a
  file from the frame loop.
- `--fullscreen` — forces fullscreen regardless of `display.fullscreen`.
- `--width` / `--height` — override `display.width` / `display.height`.

`CommandLineParser::check()` rejects: a direct scenario that is not
`server-preview`, `mainmenu`, `conquest-menu`, `conquest-init-host`, or
`conquest-init-join` combined with `--fullscreen`; `--server-preview` combined
with any other option; and an unknown scenario name.

Display settings come from `data/config.ini` (`display.width`, `display.height`,
`display.fullscreen`), with CLI overrides applied on top. The SDL window is
created at `ViewPort(display.width, display.height)` and can be toggled to a
borderless fullscreen desktop mode at runtime with the configured key.

### Boot sequence details

1. `initialize()` loads the config ini, `InputConfigurator` controls, HUD
   settings, voxel properties, and `WorldObject` / `Equipment` properties.
2. `ContextProvider` (`src/etc/contextprovider.*`) initialises SDL, creates the
   SDL window and GL context, initialises GLEW, sets the viewport, and prints
   the GL version.
3. A `Game` is constructed with a new `GamePlay` whose initial scenario is
   chosen from the CLI (`makeInitialScenario`).
4. If the mode requires a remote connection (menu Contracts or Conquest host
   via the menu), a local `voxellancer-server` subprocess is started on demand
   by `LocalServerProcess` and the client connects asynchronously through
   `ConnectionFutures` — the menu is shown immediately rather than blocking
   before SDL.
5. `mainLoop()` runs until `Game::closing()` is set (e.g. Escape or window
   close), forwarding each measured frame delta to `Game::update` and calling
   `Game::draw` followed by `SDL_GL_SwapWindow`.

### Frame loop and timing

The loop obtains the delta from `updateTimer()` (an `SDL_GetPerformanceCounter`
delta passed through `PerformanceTimer::restrictToRange`), passes it to
`Game::update`, then calls `Game::draw` and swaps the window. `Game` forwards
that delta through the active `GameState` and updates its `Viewer`. The world
simulation does **not** advance on the render delta: `GamePlayRunning` drives
its local `SimulationSession`, which uses a fixed-tick `SimulationTickRunner`
(see `src/utils/simulationtickrunner.h`) to step the world at a fixed tick rate
regardless of frame rate.

`Viewer` (`src/display/viewer.*`) owns the current `View` (a `MonoView` on the
native path), applies the viewport, establishes back-face culling and clears
depth, then delegates drawing of the active scene and camera to that view.
There is no built-in stereo or Oculus path in the current native runtime; the
older `-stereo` flag has been removed.

## State hierarchy

`GameState` (`src/gamestate/gamestate.*`) is the base for every runtime state.
Each state delegates `scene()`, `cameraHead()`, `inputHandler()`, and
`update()`/`draw()` to its parent unless it overrides them, so the root `Game`
always renders the currently active leaf state.

```mermaid
stateDiagram-v2
    [*] --> Game
    state Game {
        [*] --> IntroScene : intro enabled and no scenario
        [*] --> GamePlay : otherwise
        IntroScene --> GamePlay : intro finished / skipped
        state GamePlay {
            [*] --> GamePlayRunning
            GamePlayRunning --> GamePlayPaused : pause key
            GamePlayPaused --> GamePlayRunning : resume
        }
    }
```

- `Game` (`src/gamestate/game.*`) is the root. It owns a `Viewer`, the
  `Player`, a `GamePlay`, and an `IntroScene`. Its `update` forwards to the
  active sub-state and updates the viewer; `draw` draws the viewer.
- `IntroScene` (`src/gamestate/intro/introscene.*`) is a `Scene` (not a
  `GameState`) that plays the opening intro. The current `Game` always
  constructs a `GamePlay` with the selected initial scenario; the older
  `Intro` state class, benchmark scene, and stereo scene members were removed
  from `Game`.
- `GamePlay` (`src/gamestate/gameplay/gameplay.*`) owns the running and paused
  substates, the gameplay scene, the player HUD wiring, and sound. Entering
  gameplay activates sound and, if the initial scenario needs one, shows the
  main menu.

`GamePlay` has two substates:

- `GamePlayRunning` (`src/gamestate/gameplay/running/gameplayrunning.*`) owns
  the `SimulationSession` (local authoritative simulation), the TCP client for
  remote preview, the input predictor, snapshot interpolator, and the active
  input handler (normal, free-cam, menu, or lobby-waiting). In a local scenario
  it advances `SimulationSession::update`; in remote preview it polls
  `TCPClient::update`, samples/interpolates replicated snapshots, and predicts
  the controlled ship for presentation without advancing a local world.
- `GamePlayPaused` (`src/gamestate/gameplay/paused/gameplaypaused.*`) simply
  shows the pause menu and resumes when the pause key is pressed again.

### Scene layer

`Scene` (`src/display/scene.h`) is the renderable unit: it receives a `Camera`,
a `ContextProvider`, and an optional `RenderMetaData`, and implements
`draw()`. `GamePlayScene` (`src/gamestate/gameplay/gameplayscene.*`) is the
concrete gameplay scene; it renders the world, HUD, and effects for the running
state. `IntroScene` and `ShipViewerScene` are the other concrete scenes.

### Player, HUD and input wiring

`Player` (`src/player.*`) holds the local player's `CameraDolly`/`CameraHead`,
the `HUD` (`src/ui/hud/hud.h`), a `RocketPilot`, and the current `Ship`. It
moves the camera to the ship each frame and exposes the HUD for the gameplay
scene to draw. `InputHandler` (`src/input/inputhandler.*`) is created and owned
by the current `GamePlayRunning` state; `Game` forwards SDL keyboard/mouse
events to `gameState()->inputHandler()`, which in turn feeds the `Player`'s
ship controls and HUD interactions.

## Browser entrypoint (`src/web/main.cpp`)

The web build is excluded from the native `voxellancer` target by
`CMakeLists.txt` (line 178: `src/web EXCLUDE_FROM_ALL`) and is compiled only
into the `voxellancer-web` Emscripten target.

`src/web/main.cpp` replaces SDL with Emscripten. `main()`:

1. Loads the same ini files and world/equipment properties.
2. Initialises a WebGL context through Emscripten (rather than
   `ContextProvider`).
3. If the query string selects the **EffectLab** harness, it creates the
   effect-lab scene and returns before any normal `Game`, session, or campaign
   system is created.
4. Otherwise it creates `Game` with a `GamePlay` running a local Contracts
   session (`LocalContractSession` over in-process streams — there is no server
   subprocess in the browser).
5. Registers `emscripten_set_main_loop` with a frame callback that calls the
   same `Game::update` / `Game::draw` pair.

`EMSCRIPTEN_KEEPALIVE` functions bridge JavaScript into the C++ runtime (for
example to resize the canvas, trigger the effect lab, or push input), letting
the hosting page drive the game loop and query state without re-entering
`main()`.

## Ship viewer (`src/shipviewer/main.cpp`)

`ShipViewer` is a separate small binary that opens a window, creates a
`ShipViewerScene` for a given ship/equipment loadout, and runs its own SDL loop.
It reuses `ContextProvider` and the scene/renderer stack but does not create a
`Game`, `GamePlay`, or simulation session. It is built as its own target and is
not part of the main `voxellancer` executable.

## Shutdown and change boundaries

After the SDL loop exits, `main` cancels pending connection futures, deletes
`Game`, stops owned Contracts and Conquest server processes, shuts down the
context provider, and calls `SDL_Quit`.

- Add runtime configuration or property-defined assets through the property
  loader and data files described in [content authoring](../workflows/content-authoring.md).
- Make simulation changes through the update path documented in
  [world simulation](world-simulation.md), rather than viewer rendering.
- See [client-server simulation](client-server-simulation.md) for authority,
  replication, lobby flow, and the local server subprocess contract.
- Keep campaign progression outside combat; see
  [campaigns and combat](campaigns-and-combat.md).
