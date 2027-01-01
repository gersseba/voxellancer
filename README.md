# Voxellancer

Voxellancer is a space-combat game in which every ship is built from voxels,
and every voxel can be shot off. It runs on its own C++ engine, on Windows,
macOS, Linux, and in the browser. It is a prototype under active development.

**[▶ Play it in your browser](https://gersseba.github.io/voxellancer/)** (single-player, needs WebGL 2, nothing to install)

## The game

You start with a single fighter in a solar system that carries on without you.
In the **Conquest** campaign you travel between planets, stations, and moons,
trade goods, take jobs, hire crew, and grow your fleet. Meanwhile the factions
trade, raid, and go to war with each other. Play alone, or host a game and
share the system with other pilots.

When fleets meet, you take the controls. Damage is physical: a ship's guns,
engines, shield and energy generators are voxels in its hull. Shoot off an
engine and the ship loses thrust; cut through the hull and it breaks apart.

The main menu also has standalone **Scenarios**, including a battle, an
800-ship fight, and a weapon range. See [how to play](doc/1_howto.md) for the
controls and campaign rules.

## The engine

- **Voxel ships:** each ship is a grid of typed voxels (hull, armor, cockpit,
  weapon mount, engine, generator, and so on). Collisions and damage work on
  individual voxels, and disconnected parts split off as separate objects.
- **Rendering:** OpenGL with instanced voxels, plus voxel particles for
  explosions, trails, and impacts.
- **Simulation:** a fixed 30 Hz tick covers physics, collision, weapons, and AI,
  independent of the frame rate.
- **Data-driven content:** ships, weapons, and equipment are INI files, models
  are compact `.vxl` files, and missions can be scripted in Lua.

## Client and server

The server owns the simulation. Conquest works this way even in single-player,
where the desktop game starts a local server in the background. The browser
version runs everything inside the page.

```mermaid
flowchart LR
    C["Game client<br/>input, prediction, rendering, audio"]
    S["Headless server<br/>physics, AI, damage, campaign"]
    C -- "input commands" --> S
    S -- "snapshots (15 Hz) and events" --> C
```

- Clients send only input. The server decides movement, hits, and damage.
- In combat, the server sends each client changes to the entities near its
  ship, plus events such as shots and destroyed voxels.
- The client predicts its own ship, interpolates the others, and corrects
  itself when a new snapshot arrives.

Networking uses TCP without authentication or encryption, so host only on
networks you trust. Standalone scenarios from the menu run without a server.
The [architecture guide](doc/5_engine_architecture.md) has the details.

## Technologies

| Area | Used |
|---|---|
| Language and build | C++17, CMake, [vcpkg](https://github.com/microsoft/vcpkg) |
| Graphics | OpenGL, GLSL, [glow](https://github.com/voxelinc/glow), GLEW, GLFW, GLM |
| Audio and networking | SFML |
| Scripting | Lua |
| Parallelism | OpenMP |
| Browser version | Emscripten, WebAssembly, WebGL 2 |
| Tests | Bandit |

## Install and run

To just play, use the [browser version](https://gersseba.github.io/voxellancer/).
The desktop version is built from source.

**1. Install the prerequisites:** Git, CMake 3.21 or newer, and a C++17
compiler with OpenGL and OpenMP support.

- **Windows:** Visual Studio Build Tools with the *Desktop development with C++*
  workload
- **macOS:** Xcode Command Line Tools, then
  `brew install cmake llvm libomp pkg-config`
- **Linux:** your distribution's compiler, OpenGL, and OpenMP development packages

**2. Install vcpkg** in your home directory, where the build finds it
automatically.

Windows (PowerShell):

```powershell
git clone https://github.com/microsoft/vcpkg.git "$HOME\vcpkg"
& "$HOME\vcpkg\bootstrap-vcpkg.bat"
```

macOS and Linux:

```sh
git clone https://github.com/microsoft/vcpkg.git ~/vcpkg
~/vcpkg/bootstrap-vcpkg.sh
```

**3. Get the code, then build and start the game:**

```sh
git clone --recurse-submodules https://github.com/gersseba/voxellancer.git
cd voxellancer
cmake -DMODE=Run -DRUN=LocalServer -P tools/agent-check.cmake
```

The first build takes longer because vcpkg also builds the libraries. In
VS Code, **Terminal: Run Task > start game** does the same as the last command.

To build and run the tests:

```sh
cmake -P tools/agent-check.cmake
```

The [build instructions](doc/3_buildinstructions.md) cover multiplayer,
benchmarks, the browser build, and a server-only build.

## Tools

| Tool | What it does |
|---|---|
| [VXL Viewer](tools/vscode-vxl/README.md) | VS Code extension that shows `.vxl` models in 3D (install steps below) |
| Ship viewer | Desktop app for browsing all ships in the game's renderer; see [ship authoring](doc/16_ship_authoring.md#ship-viewer) |
| [`ship-designs.py`](tools/ship-designs.py) | Checks and renders ship models, and converts between CSV and `.vxl` |
| [`faction-emblems.py`](tools/faction-emblems.py) | Draws the [faction emblems](data/ui/emblems/README.md) in the faction colors |
| Weapon range and virtual base | Press **F3** in the game to try gear and tune weapons and effects live; see the [guide](doc/17_developer_tools.md) |
| [`run-web.py`](tools/run-web.py) | Builds and serves the browser version locally; `--effect-lab` shows a single combat effect |
| [`capture-effects.mjs`](tools/capture-effects.mjs) | Captures combat effects frame by frame as PNGs |
| [`agent-check.cmake`](tools/agent-check.cmake) | Builds, tests, and runs the game, servers, and benchmarks |

The Python tools need Python 3, and `capture-effects.mjs` needs Node.js 22 or newer.

### Install the VS Code extension

You need Node.js and the `code` command on your `PATH`. From the repository root:

```sh
cmake -E make_directory build
cd tools/vscode-vxl
npm run package
code --install-extension ../../build/vxl-viewer.vsix
```

Then open any `.vxl` file in VS Code, for example
`data/worldobjects/ships/bolt/bolt.vxl`. Drag to turn the model, scroll to
zoom, and press **F** to switch between visual and functional colors.

## Documentation

- [How to play](doc/1_howto.md)
- [Build instructions](doc/3_buildinstructions.md)
- [Engine and client/server architecture](doc/5_engine_architecture.md)
- [Ship authoring and voxel formats](doc/16_ship_authoring.md)
- [Weapon range, effect tools, and settings](doc/17_developer_tools.md)
- [Lua API](doc/2_luaapi.md)
- [Weapons, shields, and damage](doc/6_weapons_and_shields_concept.md)
- [Dogfight AI](doc/7_dogfight_ai.md)
- [UI elements](doc/8_ui_elements.md) and [UI style guide](doc/9_ui_style_guide.md)
- [Contributor and agent guide](AGENTS.md)
