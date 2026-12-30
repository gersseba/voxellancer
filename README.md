# Voxellancer

Voxellancer is a prototype space-combat game built around voxel ships. Fly a
ship, fight other ships, and play scripted missions in a small set of scenarios.
Ships are made from editable voxel clusters: combat can damage and remove
individual voxels, changing a ship as it fights.

The game and engine are written in C++ and use OpenGL for rendering. Lua scripts
define gameplay scenarios and missions, while INI properties and CSV voxel
clusters describe ships and equipment.

## Documentation

- [Engine architecture](doc/5_engine_architecture.md)
- [How to play](doc/1_howto.md)
- [Build instructions](doc/3_buildinstructions.md)
- [Lua API reference](doc/2_luaapi.md)
- [Weapons, shields, and damage reference](doc/6_weapons_and_shields_concept.md)
- [Dogfight AI and controlled shooting-skill comparisons](doc/7_dogfight_ai.md)
- [HUD inventory and reusable UI components](doc/8_ui_elements.md)
- [UI style guide and configuration policy](doc/9_ui_style_guide.md)
- [Agent development guide](AGENTS.md)

## Ships and factions

Ships are defined per folder (see below). Each ship's `[general] faction` names its
roster: `confederation` for the playable roster ships (`atlas`, `capital`,
`guardian`, `helio`, `lance`, `rampart`, `sentinel`, `shuttle`, `swift`, `warden`),
`alliance` for the industrial Alliance ships (`anvil`, `bolt`, `borer`, `bulwark`,
`crate`, `dreadnought`, `hammer`, `hauler`, `ironclad`, `talon`), `outlaws` for the scavenger Outlaws ships (`barge`, `cutlass`, `dray`,
`liberator`, `marauder`, `needle`, `reaver`, `rigger`, `scrapper`, `warlord`) and `legacy` for every other ship. `legacy` is not a real faction; it marks ships
outside the roster. They stay usable in scenarios and scripts, but the
conquest campaign only uses roster ships. `[general] archetype` names a ship's
purpose at a glance: Fighter, Interceptor, Gunship, Courier, Corvette, Freighter,
Miner, Frigate or Cruiser (list in `src/resource/shiparchetype.cpp`). The ship viewer
shows it as "Fighter: Bolt" and filters the list by faction (Left/Right or click the
filter button). Layout helpers for authoring ships live
in `tools/ship-designs.py` (Python 3, no dependencies).

### Ship folders

Every ship lives in its own folder, `data/worldobjects/ships/<name>/`, holding
`<name>.ini` (the definition, loaded by name), `<name>.vxl` (the compact voxel model) and,
for designed ships, a text design in `design.md`. Older generated ships have
`reference.png` plus `generation.json` (the generation inputs and the PixelLab
source) instead. A ship that reuses another ship's model points
`voxelcluster` at it relatively, for example `../basicship/basicship.vxl`.
Non-ship objects and projectiles keep using `data/worldobjects/` and
`data/voxelcluster/`.

### Compact `.vxl` format

All voxel models in `data/` are stored as `.vxl`: magic `VXL1`, `u16` width/height/depth, a typed
flag, a palette of `u32` cell codes (`TGRRGGBB` as in the typed CSV, `0` = empty)
and varint (palette index, run length) pairs over all cells in CSV order. Empty
space costs almost nothing: all ship models shrank from 7.1 MB of CSV to about
60 KB. CSV still loads, and `python3 tools/ship-designs.py pack|unpack <files>`
converts between the two (edit as CSV, then pack). Python `read_cluster` and
`write_cluster` choose the format by extension.

### Ship viewer

`voxellancer-shipviewer` (built alongside the game; run it from the repository
root) shows the skybox and every ship in `data/worldobjects/ships/`. Pick a ship
from the list (click, or Up/Down), drag with the left mouse button to turn it,
use the wheel to zoom and click the toggle or press Tab to switch between the
visual and the functional (role colored) layout. `R` resets the view.

### VS Code viewer

[tools/vscode-vxl](tools/vscode-vxl/README.md) is a VS Code extension that shows
`.vxl` files in 3D when you open them.

### Voxel cluster CSV formats

A cluster CSV starts with `width,height,depth`, followed by one block per layer
(top layer first) of `depth` rows of `width` color tokens. The game loads only the
typed format; legacy files must be converted first:

- **Typed** (header `width,height,depth,typed`): each token is `#TGRRGGBB`.
  `T` is the voxel type (`0` hull, `1` armor, `2` shield generator, `3` cockpit,
  `4` weapon mount, `5` engine slot, `6` fuel, `7` energy generator, `8` crucial;
  see `type` in `data/voxels.ini`), `G` is the hardpoint or engine-slot group
  (0-15), and `RRGGBB` is the visual color used in game. Empty mounts and engine
  slots show their layout color; mounted weapons and engines use their own visuals.
  `#00000000` is empty.
- **Legacy** (three-value header): `#RRGGBBAA`, alpha ignored. Module voxels are
  encoded in the color itself (`prefix` in `data/voxels.ini` plus a group byte).
  Only `tools/ship-designs.py` still reads it.

The functional mapping gives every voxel type one distinct color (the `color`
values in `data/voxels.ini`; plain hull uses `[default] color`) so layouts can be
checked independently of the visual colors. Convert legacy files with
`python3 tools/ship-designs.py convert <file.csv>...`; conversion keeps the
current appearance by using each module's functional color as its visual color.
To go straight from a legacy CSV to a typed `.vxl`, use
`python3 tools/ship-designs.py migrate <file.csv>...`. It keeps the CSV, verifies the
result and only replaces an existing `.vxl` with `--force`. Point the object's
`voxelcluster` at the new file afterwards.

## Quick start for contributors

The project uses CMake and vcpkg for its runtime dependencies, and has a
Bandit-based `all_tests` target. Set up vcpkg as described in the
[build instructions](doc/3_buildinstructions.md), then run the build-and-test
harness from the repository root:

```sh
cmake -P tools/agent-check.cmake
```

The harness is a CMake script and works on Windows, macOS, and Linux. It finds
vcpkg in standard locations (setting `VCPKG_ROOT` is optional), configures a
build directory (`build/macos` on macOS, `build/agent-vcpkg-stable` elsewhere),
resolves the manifest dependencies, builds `all_tests`, and runs the tests.
See [AGENTS.md](AGENTS.md) for the development workflow and
[doc/5_engine_architecture.md](doc/5_engine_architecture.md) for where to look
when changing a subsystem.

The protocol has a focused test executable that does not link graphics, audio,
or networking libraries:

```powershell
cmake --build build/agent-vcpkg-vs18-stable --target protocol_tests --config Release
.\build\agent-vcpkg-vs18-stable\Release\protocol_tests.exe
```

In VS Code, choose **Terminal: Run Task > start game** to build and launch the
game and its local server. The scenarios are available from the main menu.
Tests, multiplayer, and benchmarks remain available through the command-line
harness; see the [build instructions](doc/3_buildinstructions.md#build-test-and-run-harness).
To play solo in a browser without a hosted game server, see the
[browser build instructions](doc/3_buildinstructions.md#browser-build).

### Compare dogfight AIs

The original AI remains the default. Choose **Scenarios > AI Dogfight Comparison**
from the main menu, or launch a built client from the repository root:

```sh
./build/macos/voxellancer -scenario ai-comparison -nointro
```

Sixteen controlled duels compare flight behavior with identical shooting
skills, then independently vary lead, tracking, and accuracy through
0, 0.5, and 1. Every contrast has mirrored starts.
**1–9 / 0** selects pairs 1–10; **comma / period** cycles all 16 pairs;
**F** toggles free camera.
The scoreboard shows the experiment, both skill settings, shots, hits,
wins, and remaining hull; unresolved fights time out at
120 simulated seconds, not automatic wins. For a fast, graphics-free evaluation:

```sh
./build/macos/voxellancer-server --scenario ai-comparison
```

Both modes print per-pair results and a final summary. See the
[comparison guide](doc/7_dogfight_ai.md) for conditions and limitations.
Normal NPCs share the three `[aiShooting]` defaults in
[data/config.ini](data/config.ini), independently of their flight archetype.

### Weapon test range

Choose **Scenarios > Weapon Test Range**, or:

```sh
cmake -DMODE=Run -DRUN=WeaponRange -P tools/agent-check.cmake
```

Fly a single-gun fighter with unlimited energy against a shielded, stationary
C306, the largest available ship. **1–6** select the catalog guns in order;
**7** selects the legacy gun, **8** the ion cannon, and **9** toggles the
legacy railgun and snow cannon. The selection appears briefly on screen.
**0** resets the fighter and target. This standalone local test does not use a
server or alter campaign progress; launcher tuning is available in the console.

**F2** opens the developer armory with all authored weapons and free per-mount
fitting. From another mode it enters the local weapon range. **T** switches between armory
and live gun tuning. Drag sliders, or use Up/Down to select a stat and
Left/Right for fine adjustments. F2 closes the console; Esc returns from tuning
to the armory, then closes it. The local simulation pauses while it is open.
Changes affect local guns and new projectiles immediately. **SAVE GUN** keeps
the selected gun's configuration across launches; other drafts remain unsaved.
Reset restores authored INI defaults and must also be saved to keep the reset.
Legacy guns expose velocity, cadence, energy, and lifetime; profiled catalog
guns also expose range, shield/hull damage, scatter, pellets, and common
propagation radius/angle/fraction controls. A narrow cone drills into the hull;
a wide cone spreads damage. There is no separate penetration setting.
The range retains unlimited energy. Remote servers are never tuned by this console.

**F2, then E** opens live combat-effects controls with an animated preview.
Use **Q/R** to cycle all ten guns, hull/spherical shields, and global settings.
Drag sliders or use the arrow keys to adjust muzzle flashes, projectile shapes,
trails, impacts, recoil, shield idle/hit/break/recharge effects, camera kick, colors, and rendering
budgets. **RESET EFFECT** restores the selected group. These visual settings
apply to local rendering and affect only your client.
**SAVE EFFECT** persists only the selected gun/shield/global effect group;
reset is live but does not overwrite the saved configuration.
The preview animates while the local simulation stays paused.
Both editors use the same schema-driven numeric controls, bounds checking,
slider/fine-adjust handling, and rendering. Gun edits apply to the next shot
without reattaching; projectiles already in flight keep their damage profile.
Effect edits apply on the next rendered animation frame.

### Isolated effect analysis

The **start effect lab** VS Code task builds/opens an isolated browser scene
using the real combat-effect model and renderer, without ships, gameplay or
audio. **Space** pauses, **Right** steps, **R** restarts.
For automated frame-by-frame capture after building the browser target:

```sh
node tools/capture-effects.mjs --group plasmamortar --effect impact --fps 60 --frames 60 --out build/effect-captures/blast-impact
```

This captures every fixed-step frame, including frame zero and the fade-out,
as PNGs, plus a contact sheet, an offline scrub/playback page, and JSON with
timestamps, exact configuration, visible-pixel bounds/brightness metrics, and
image hashes. The tool uses Node.js 22+ and local Chrome/Chromium; no packages
or hosted services are needed. See [effect lab options](doc/3_buildinstructions.md#effect-lab-and-frame-capture)
for isolated shield effects, configuration overrides, and reproducible comparisons.

### Settings and audio

**Esc > Settings** includes independent **Music** and **Sound effects** toggles.
Sound effects covers weapons, engines, explosions, and combat cues; spoken
mission dialogue remains audible. No background music track is currently
configured. Changes apply immediately, including to playing/looping sounds.
**Save settings** persists general/audio preferences, not unsaved weapon or
effect drafts. There is no automatic save for these configuration menus.

Preferences and explicitly saved gun/effect groups share `settings.ini` in the
user configuration directory (`~/.voxellancer` on macOS/Linux,
`%APPDATA%/voxellancer` on Windows). The browser keeps it in local IndexedDB
storage for that site; clearing site data removes it. Save feedback reports
pending, completed, or failed browser writes. Weapon tuning remains a local
developer override and does not change remote server rules.

## Conquest

Normal graphical startup opens the main menu. In VS Code, **start game** opens
this menu. Choose **Conquest** for a local singleplayer campaign or its host/join
flow for multiplayer.

- **Conquest** opens a continuously simulated solar system with a persistent
  fleet, economy, jobs, faction fleets, docking services and combat engagements.
- **Scenarios** opens the scripted demo, legacy fleet, battle, frozen scene,
  pirates, friendly fire, shield showcase, 800-ship combat, AI comparison,
  and weapon range. Selecting one starts it afresh.
- **Resume** returns to the current Conquest or scenario session.
- **Settings** changes VSync, antialiasing, the flight HUD, invulnerability,
  and music/sound effects. Changes apply immediately; **Save settings** persists
  them in the user configuration directory.
  Invulnerability defaults to **On** for now and protects your own pilot's
  shields and hull on the server, including co-op. Other pilots and enemies
  are not affected by your toggle. Turn it off for normal combat damage.
- **Exit** closes the game.

Use arrows or Tab and Enter, or the mouse, to navigate. Press **Esc** during
gameplay to open the menu, and again to resume. Local scenarios pause in the
menu; a remote campaign continues while its flight and firing input is
neutralized.

Menu, HUD, loading, and intro text use the generated **Voxellancer Flight**
font, rendered as textured triangles instead of voxel letters. Font originals
and atlas details are in [data/ui/fonts](data/ui/fonts/README.md).
Direct scenario launch options, benchmarks, and the developer server preview
still bypass the main menu. The 800-ship scenario is not a benchmark report.

The strategic map is one zoomable view of the solar system. Travel to planets,
stations and moons; dock to trade goods, take jobs, hire crew, buy ships,
repair/refit equipment and manage the fleet. AI factions continue their own
patrol, trade, raid and war activities. Player and AI fleets can intercept one
another, demand cargo or ransom, and enter live ship combat.

Multiplayer uses a host lobby. The host owns the authoritative campaign world;
guests connect through **Join game**. Each pilot keeps a separate fleet, wallet
and jobs, while the world advances only when pilots are connected. The combat
systems, shields, weapons, damage and voxel destruction are shared with the
standalone scenarios.

Ships, goods and equipment use the roster and catalogs under `data/`. Campaign
behavior lives in `src/campaign/conquest/`; weapon balance is documented in
[the weapons and shields reference](doc/6_weapons_and_shields_concept.md).

## Headless simulation server

The server executable runs without creating a window or initializing audio.
Start a normal battle server with:

```powershell
cmake --build build/agent-vcpkg-vs18-stable --target voxellancer-server --config Release
.\build\agent-vcpkg-vs18-stable\Release\voxellancer-server.exe --scenario battle --listen-port 27801
```

For a server-only configuration without graphical/audio dependencies, configure
vcpkg with its optional client feature disabled:

```powershell
cmake -S . -B build/server-headless `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON `
  -DVOXELLANCER_BUILD_CLIENT=OFF
```

This builds the server, `server_tests`, and `protocol_tests` without client
packages. With the client disabled, `all_tests` is not configured. The standard
configuration continues to build the game, server, network client, and full
test suite.

`--target-players` accepts values from 1 to 16. With this option the server
waits in a lobby before creating the selected scenario and assigning player
ships. Without a target it starts the scenario immediately. Normal server
operation prints per-client byte and visibility counters once per second.
The version 37 protocol defines generation-protected entity IDs, tick-stamped
input commands, versioned snapshot deltas with entity kind and shield/hull
fractions, uniform scale, and maximum mass, full voxel content, initial
equipment slot/key state for newly visible entities, stable ship-definition
keys, authoritative voxel damage/removal and shield-absorption events, and
mission state notifications, and lobby player counts/world-start state.
Shield-hit events include ship-local impact coordinates and projectile color
for accurate client effects. Projectile-impact events carry the authoritative
projectile definition, contact position, normal, and scale, including lethal
hull contacts. Propagation waves reuse voxel damage/removal replication rather
than emitting additional projectile contacts.
Entity-content definition keys and equipment keys are limited to 63 bytes.
Snapshot records are 66 bytes, using a compressed quaternion, 8-bit shield and
hull fractions, a 32-bit scale and maximum-mass value, and three signed
8-bit engine-state axes. Equipment records
are limited to 256 slots per entity, and
clients cap aggregate equipment state at 16,384 slots; subsequent equipment
changes use equipment-only updates. Reliable weapon-fired events identify the
firing entity, simulation tick, and hardpoint; the graphical preview uses them
for at most 32 transient muzzle flashes per frame. Shield-hit events identify
the impacted voxel and absorbed damage; the preview renders at most 32
transient shield sparks per frame. Mission start, success, and failure
notifications are delivered to the remote preview HUD.
Replicated engine state is interpolated and shown as a bounded thrust indicator
for the controlled remote ship.
A two-player lobby can also be started manually:

```powershell
.\build\agent-vcpkg-vs18-stable\Release\voxellancer-server.exe --scenario battle --listen-port 27801 --target-players 2
.\build\agent-vcpkg-vs18-stable\Release\voxellancer.exe -multiplayer-client
.\build\agent-vcpkg-vs18-stable\Release\voxellancer.exe -multiplayer-client -benchmark-client-id client-2
```

While a lobby is waiting, clients show a centered waiting indicator and do not
send gameplay input. Once full, the server creates the world and assigns one
ship to each connection.

The large-combat benchmark runs a seeded 800-ship battle for exactly 1,800
server simulation intervals. Teams spawn in spaced XZ-plane disks; disk radius
scales with team size to preserve spacing. This planar layout replaces the
previous volumetric clusters, so older benchmark timings are not directly
comparable. The integrated task starts the authoritative server as a child of
the graphical executable. The multiplayer task starts the server first, opens
two visible clients side-by-side, and begins the benchmark after both join.
Each run writes a server report and distinct `client-1`/`client-2` reports to
`benchmark-results/`, all sharing a run ID. Client frame recording begins on
the first started-world snapshot, so the client's observed tick span may be
slightly shorter than the server's full run.

Server reports identify simulation tick, network poll, snapshot construction,
interest filtering, delta building, encoding, and packet-queue costs; they also
include per-client bytes and visible-entity counts. Client reports identify
rendered frame phases, network polling, snapshot sampling, input prediction,
replica updates, and GPU timings when supported. Reports include p50/p95/p99
and maximum timings plus aligned time series. Nested timings overlap and must
not be summed; server tick times and client frame times describe different
work.

For local singleplayer through the authoritative server, launch only the
graphical executable:

```powershell
.\build\agent-vcpkg-vs18-stable\Release\voxellancer.exe -local-singleplayer
```

With this option, the client starts the matching `voxellancer-server` beside
the game, selects the battle scenario, chooses an available loopback port and
connects to its authoritative simulation. The server process is stopped when
the game exits. Normal startup opens the main menu without a server; Conquest
starts its dedicated campaign server when selected. Large-combat benchmarks
retain their dedicated startup and scenario.

The client executable is a headless transport/integration probe; the graphical
game can show opt-in interpolated, render-only voxel proxies, capped
event-driven muzzle flashes and damage sparks, and a position overlay without
applying remote state to its local simulation. Proxy transforms interpolate
server-replicated position, orientation, and scale, then extrapolate velocity
for at most three ticks until a new snapshot reconciles the preview. The
controlled actor also predicts movement from buffered input and replicated
engine/mass state, then resets to authoritative snapshots and replays
unresolved commands. Its HUD lists up to six authoritative equipment slots and
the number of remaining slots. In this mode, movement, rotation, and
primary-fire input are sent to the assigned server actor, and local simulation
ticks are paused while connected. Start a local server, then run
`voxellancer.exe -server-preview`.
Gameplay script engines, mission systems, and Lua world/faction/event bindings
are scoped to their owning `World`; standalone-world script spawning, timer
callbacks, scenario population, and scriptable cleanup are covered by the full
test suite. Scenario clear/reset now rebuilds the simulation state in its
owning world without deleting the global client world. Voxel debris, explosion,
and engine-trail effects also use their creator's presentation world.
Each connection receives entities within 650 world units of its assigned ship
(2200 for the larger benchmark arena);
entering and leaving that radius creates snapshot additions and removals. This
initial proximity rule is a prototype, not camera visibility or team-aware
relevance. Voxel-removal events are sent reliably over TCP only for entities
already in that connection's snapshot baseline; this includes both destroyed
voxels and cells transferred to split-off entities. The client applies the
removals to its replicated voxel content and exposes them for presentation
effects. Nonlethal damage is sent as a fixed-size voxel HP update and applied
to the client's current replicated content; repeated updates for one voxel are
coalesced to the latest HP before delivery. Newly visible entities and full
resynchronization receive current voxel cells, color, density, current HP,
maximum HP, and their initial equipment slots and equipment keys. Clients
receive equipment-only updates when a slot changes, and request a full baseline
if a snapshot delta cannot be applied. The server is for local work, not public
deployment: it has no authentication or encryption.
