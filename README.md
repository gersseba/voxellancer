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
- [Agent development guide](AGENTS.md)

## Original ship proposals

Four additive ship designs are available for review; scenarios still use the
existing ships. Each proposal preserves its reference's exact voxel count,
exclusive module inventory, loadout, aim settings, scale and shield configuration.
Their geometry is authored from independent constructive solids, not transformed
from reference geometry. Shield and energy generators sit near the middle; weapon
mounts are separated along exposed edges with clear default firing directions.
The fighter hulls are at least four voxels deep.
CSV layouts encode generic mount groups, never weapon identities. The separate
worldobject INIs define compatible equipment and the default loadout; changing
weapons does not require changing the layout. Mounts stand one voxel above their
hull supports, with unobstructed paths toward the nose and along their default
aim directions. Reclaimed ordinary hull cells keep the voxel counts unchanged.

| Reference | Proposal | Voxels |
|---|---|---:|
| Normandy | Lumen, faceted survey cruiser | 4,329 |
| BC-304 | Bastion, fork-bow armored cruiser | 14,740 |
| F-301 | Kestrel, light dart fighter | 56 |
| F-302 | Mistral, delta-wing strike fighter | 145 |

Generate, validate and render the proposals using Python 3 (no dependencies):

```sh
python3 tools/ship-designs.py generate
python3 tools/ship-designs.py check
python3 tools/ship-designs.py render --output /tmp/voxellancer-ship-previews
```

`generate` rewrites only the four proposal CSV/INI pairs. `render` produces
top and three-quarter PNG comparisons, reference on top and proposal below,
each with its functional render left and visual render right.
These are offline orthographic layout previews, not game
screenshots: they omit engine lighting, effects and trails, and independently
frame each model rather than showing relative world size.
Proposals require
visual approval before replacing active ship references.

### Ship folders

Every ship lives in its own folder, `data/worldobjects/ships/<name>/`, holding
`<name>.ini` (the definition, loaded by name), `<name>.vxl` (the compact voxel model) and,
for generated ships, `reference.png` plus `generation.json` (the generation
inputs and the PixelLab source). A ship that reuses another ship's model points
`voxelcluster` at it relatively, for example `../basicship/basicship.vxl`.
Non-ship objects and projectiles keep using `data/worldobjects/` and
`data/voxelcluster/`.

### Compact `.vxl` format

Ship models are stored as `.vxl`: magic `VXL1`, `u16` width/height/depth, a typed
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

### Voxel cluster CSV formats

A cluster CSV starts with `width,height,depth`, followed by one block per layer
(top layer first) of `depth` rows of `width` color tokens. Two formats load:

- **Typed** (header `width,height,depth,typed`): each token is `#TGRRGGBB`.
  `T` is the voxel type (`0` hull, `1` armor, `2` shield generator, `3` cockpit,
  `4` weapon mount, `5` engine slot, `6` fuel, `7` energy generator, `8` crucial;
  see `type` in `data/voxels.ini`), `G` is the hardpoint or engine-slot group
  (0-15), and `RRGGBB` is the visual color used in game. Empty mounts and engine
  slots show their layout color; mounted weapons and engines use their own visuals.
  `#00000000` is empty.
- **Legacy** (three-value header): `#RRGGBBAA`, alpha ignored. Module voxels are
  encoded in the color itself (`prefix` in `data/voxels.ini` plus a group byte)
  and are drawn in their functional color.

The functional mapping gives every voxel type one distinct color (the `color`
values in `data/voxels.ini`; plain hull uses `[default] color`) so layouts can be
checked independently of the visual colors. Convert legacy files with
`python3 tools/ship-designs.py convert <file.csv>...`; conversion keeps the
current appearance by using each module's functional color as its visual color.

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
C306, the largest available ship. **1–6** select the contract guns in catalog
order; **7** selects the legacy gun, **8** the ion cannon, and **9** toggles the
legacy railgun and snow cannon. The selection appears briefly on screen.
**0** resets the fighter and target. This standalone local test does not use a
server or alter a contract run; rocket launchers are not included.

**F2** opens the developer armory with all ten guns and free per-mount fitting.
From Contracts it enters the local weapon range, leaving the contract run
intact; choose Contracts in the menu to return. **T** switches between armory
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
also apply when returning to Contracts and affect only your client.
**SAVE EFFECT** persists only the selected gun/shield/global effect group;
reset is live but does not overwrite the saved configuration.
The preview animates while the local simulation stays paused.
Both editors use the same schema-driven numeric controls, bounds checking,
slider/fine-adjust handling, and rendering. Gun edits apply to the next shot
without reattaching; projectiles already in flight keep their damage profile.
Effect edits apply on the next rendered animation frame.

### Isolated effect analysis

The **start effect lab** VS Code task builds/opens an isolated browser scene
using the real combat-effect model and renderer, without ships, gameplay,
audio, or a Contracts server. **Space** pauses, **Right** steps, **R** restarts.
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
developer override and does not change remote or Contracts server rules.

## Station contracts (first progression slice)

Normal graphical startup opens the main menu and automatically starts a local
contracts server. In VS Code, **start game** opens this menu;
`-local-singleplayer -scenario contracts` remains supported.

- **Contracts** enters or returns to the prepared contracts session.
- **Scenarios** opens the scripted demo, legacy fleet, battle, frozen scene,
  pirates, friendly fire, shield showcase, 800-ship combat, AI comparison,
  and weapon range. Selecting one starts it afresh.
- **Resume** returns to the current Contracts or scenario session.
- **Settings** changes VSync, antialiasing, the flight HUD, invulnerability,
  and music/sound effects. Changes apply immediately; **Save settings** persists
  them in the user configuration directory.
  Invulnerability defaults to **On** for now and protects your own pilot's
  shields and hull on the server, including co-op. Other pilots and enemies
  are not affected by your toggle. Turn it off for normal combat damage.
- **Exit** closes the game.

Contracts is disabled until the server has assigned a pilot and sent the
initial world and contract state. Scenarios and Settings remain available while
connecting or disconnected. Use arrows or Tab and Enter, or the mouse, to
navigate. Press **Esc** during gameplay to open the menu, and again to resume.
Local scenarios pause in the menu; the online simulation continues in the menu
and during scenarios, but remote flight and firing input are neutralized.
Connection loss returns an active Contracts session to the menu, without
interrupting a local scenario. Restart the game after a connection failure to
reconnect. The contract run remains live when switching modes and is not reset.

Menu, HUD, loading, and intro text use the generated **Voxellancer Flight**
font, rendered as textured triangles instead of voxel letters. Font originals
and atlas details are in [data/ui/fonts](data/ui/fonts/README.md).
Direct scenario launch options, benchmarks, and the developer server preview
still bypass the main menu. The 800-ship scenario is not a benchmark report.

At the starting base, click **HANGAR** or press **Enter / H** to open the
branching sector map. Select a connected node with the mouse or arrow keys,
then click **TRAVEL** or press **Enter**. In co-op, everyone confirms the same
shared destination; changing it clears the party's readiness. Only the server
can advance the route. The cursor is already available.

The map has ten three-lane depths after the starting base, then a finale at
depth 11 (32 nodes). Base/signal alternatives appear at depths 2, 4, 7 and 9.
The folded map shows depths 0-5 above 6-11. Fixed depth-based threat budgets
increase opposition without inspecting the player's equipment.

| Node | Behavior |
|---|---|
| Attack 1: Raider Patrol | Light patrol in open space; 100-credit reward option. |
| Attack 2: Debris Crossfire | Mixed-loadout ambush in a wreck field; 150-credit base option. |
| Attack 3: Fortified Blockade | Varied shielded defenders; 200-credit base option. |
| Base | Shop, equipment fitting, and a full shield refill. |
| ? Encounter | Investigate a derelict cache, a distress call, or a decoy ambush. Save the friendly wingman during Distress Call for +75 CR on the credit choice. |

Each sortie opens with the encounter name and its objective across the HUD for
five seconds. Arenas use one of five procedurally generated cover layouts,
each produced by its own placement algorithm from destructible asteroids and
wreckage (hull plates, girders, torn hull sections, derelict hulks):

| Layout | Arrangement |
|---|---|
| `none` | Open space. |
| `asteroidfield` | 10–14 mixed-size rocks scattered through the whole arena. |
| `asteroidline` | A bowed, slanted belt of rocks across the approach with one or two fly-through gaps. |
| `debriscluster` | A tight knot of 7–10 wreckage pieces near mid-lane. |
| `debrischunk` | One huge derelict hulk ringed by a few shed fragments. |

Each level lists the layouts that fit its theme, and one is picked at random
per sortie; the pieces themselves are regenerated every time. Hostiles start beyond weapon range and hold position, tracking you,
until a pilot closes to 1.5× the base Pulse Repeater range (900 units) or a
shot hits one of them; then the whole squad attacks. A distress wingman waits
the same way.

Ships have dedicated shield-generator voxels. Each surviving generator provides
an equal share of shield capacity and charge; losing all of them disables the
shield. Generators do not share voxels with weapons or other modules.

Enemy counts scale with depth and surviving pilots, with up to four enemies
per pilot. Newly deployed loadouts always sustain at least five seconds of
full-rate firing with intact reactors. Clear every hostile to open
**Salvage**: each surviving pilot chooses exactly one personal reward using
**1 / 2 / 3**, the mouse, or **Left / Right + Enter**:

Victory banks **50 + 10 x depth credits**, then presents three shuffled,
personal choices from recovered equipment, run upgrades and salvage credits.
Every equipped gun on a surviving attached mount has a **12%** independent
recovery chance; every intact shield or energy generator has a **15%** chance.
Destroyed modules never roll. Guns enter inventory; recovered shield generators
grant up to two shield stacks or their catalog shield. Energy generators grant
up to two reactor stacks, making recovered modules more valuable than generic
one-stack upgrade salvage. Guaranteed upgrade/credit salvage fills sparse drops without inventing
guns. One credit choice remains available, even when inventory/upgrades are full.

Upgrades add **15% base gun damage**, **20% base shield capacity**, or
**25% base weapon-energy capacity and regeneration** per stack (six stacks
per category). Shield upgrades preserve charge fraction. Bonuses survive refits.
Reward credit amounts start at the encounter's base payment plus 25 per later
depth, with randomized 0/50/100-credit salvage bonuses.

The party returns to the **map** once all surviving pilots have chosen, not
automatically to a base. Rewards cannot be rerolled or claimed twice, and dead
pilots receive no salvage. Hull damage and inventory
persist along your chosen path; only reaching another base refreshes its shop
offer and fully refills shields (normal passive regeneration still applies).
Visited nodes cannot be replayed or revisited, and disabled encounters never
block all playable paths. Completing the final attack and its reward choices
opens the victory debrief. Losing every ship opens the defeat debrief.
**New Run / Enter** starts again without reconnecting or restarting the game.
Every connected co-op pilot must confirm. It resets ships, money, inventory,
equipment, run bonuses, statistics, and the map; saved settings are retained.

The station overview has hover-highlighted **Armory (A/E)**, **Market (M)**,
**Bar (B)** and **Hangar (H)** sections. The bar's gambling is not implemented.
Each section has its own illustrated background; artwork details are in
[data/ui/station](data/ui/station/README.md).
In the market, each visit offers **one personal random gun**, costing 100–200
credits. Click **BUY** or press **Enter** to store it; buying does not equip it.
The offer stays sold until reaching a different base. Select a stored weapon
and click **SELL** or press **S** to sell one for half its catalog price,
rounded down. Fitted weapons cannot be sold. The inventory lists only owned
weapons and holds up to 64 stored weapons, in addition to fitted weapons.

Open the **Armory** to see the hollow-ship preview. Only numbered
weapon mounts are selectable. Click a mount, choose a stored weapon, compare
its combat statistics and energy cost, then click **FIT WEAPON** or press **Enter**. The previous
weapon returns to inventory. Use **Left/Right** to select mounts, **Up/Down**
to select stored weapons, and **Q/R** to rotate the preview. **Esc**
returns to station services. Purchases and fitting wait for server confirmation.
**N** opens **Shields / Energy**. Choose Balanced Mk2 (300 HP, 30 HP/s,
2 s recovery, 100 CR), Bulwark (450 HP, 20 HP/s, 5 s, 150 CR), or Flux
(150 HP, 50 HP/s, 1 s, 150 CR), then **Enter** to buy and equip. The Starter
shield has 200 HP, 20 HP/s and 2 s recovery.
The same panel sells reactor, payload and shield upgrades: **4/5/6** or their
buttons, costing **75 + 25 x existing stacks** credits. It shows current build
Threat Points (TP). The six-TP starter can grow to roughly **18-24 TP** through
mission rewards, weapon fitting and station investments; this is a progression
target, not a hard equipment cap. See the [TP formulas](doc/6_weapons_and_shields_concept.md#contract-threat-points-and-progression).
While active, recovery begins after the configured shield-hit delay. A broken
shield needs at least five seconds without ship damage before recovery.
Replacing a
shield has no refund; switching builds costs the full price. Run capacity
upgrades apply to every build. Purchases and fitting clear your ready state.
Press **Enter** from station services to return to the route map.
**Esc** returns from that map to the base while you are docked.

The six weapons include pulse repeaters, an autocannon, railgun, plasma mortar,
and scatter cannon. Cards show reference velocity, range, and damage against
shields, armor, and normal blocks; plasma/scatter values are shared shot/volley
totals, not damage per affected block. See the [damage reference](doc/6_weapons_and_shields_concept.md)
and [icon provenance](data/ui/weapons/README.md).

The starter ship has five weapon mounts, with two Pulse I guns fitted initially.
Pulse I is the balance baseline: 10 shield and 10 hull damage per shot, 10
energy, one shot every 0.5 s. Both guns can fire nonstop, and an identical
starter shield (200 HP) breaks after about five seconds of that fire.
The starter shares **100 weapon energy** across its guns, regenerating
at **40/s**, including while firing. Reactor upgrades increase both values.
Dedicated orange energy-generator voxels provide equal shares of capacity and
regeneration; destroying every generator stops firing rather than enabling
unlimited energy. Close-range module markers use **G** for shields, **E** for
energy and **o** for guns. Pulse I/II, autocannon, railgun, mortar,
and scatter cost respectively **10/12/8/30/25/16** per trigger; scatter pays
once for its entire volley. Heavier loadouts drain the reserve faster than it
recharges, and insufficient energy prevents firing. Shield recharge uses no weapon
energy. Flight HUD bars show both reserves and recharge timers; base visits
refill both without repairing the hull. Shield purchases and reactors are
personal, server-authoritative, and reset on New Run.
Mission enemies have orange-red brackets and an **ENEMY** label with distance
in world units (**U**). Off-screen contacts appear at the screen edge; enemies
behind you are explicitly labelled **ENEMY BEHIND**. Co-op pilots are not
marked as enemies. These indicators follow the Flight HUD setting.
**Tab** or **HIDE - TAB** hides the panel and returns the cursor to flight control;
**Tab** opens it again. **O** also restores a closed/minimized panel.
Hiding the station panel does not launch a mission: the on-screen reminder
still offers **Enter** for route/travel controls, or shows party readiness.

For two-player co-op on the same computer, run these in three terminals from
the repository root after building both executables:

```sh
./build/macos/voxellancer-server --listen-port 27801 --scenario contracts --target-players 2
./build/macos/voxellancer -multiplayer-client
./build/macos/voxellancer -multiplayer-client
```

Contracts support one to four pilots with personal credits/upgrades and shared
objectives. The station is currently a safe service menu, not a physical docking
location. Bases refill shields and energy and offer paid repairs, including
rebuilding destroyed blocks and mounts. Only missing voxels persist between
missions; surviving voxels recover HP for free after combat. Missing hull voxels
cost 1 CR each to rebuild; armed mounts cost half the weapon's buy price.
The Armory ship preview shows missing voxels as red ghost outlines.
Stored guns can be sold in the Market for half their buy price.
**There are no revives**:
a destroyed pilot stays connected and spectates a surviving teammate for the
rest of the run, including base visits and later attacks. Only surviving
pilots choose rewards and confirm travel. A disconnect does not abort the
survivors' attack. Solo death or a party wipe ends the run; everyone can return
on the next fresh run. The debrief records attacks, party kills, bases, time,
and personal earned credits, salvaged weapons, and upgrades.
Progress resets on New Run. Local solo runs checkpoint at bases; there are no
physical loot pickups or persistent companions.
Shop settings live in `data/config.ini` under `[contracts]`, including the
engagement rule (`baseWeapon`, `engageRangeFactor`). Attacks are authored under
`[contractlevel1]` through `[contractlevel4]` and encounters under
`[contractsignal1]` through `[contractsignal3]`; each sets its announced
`objective`, enemy `formation` (1–3), and the allowed cover `layouts`
(comma-separated). `[contractenemy1..6]` define hulls, gun combinations, shield
capacity/recovery and reactor duty. Piece generators live in `src/procedural/covergenerator.cpp`
and layout algorithms in `src/procedural/coverlayout.cpp`.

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
ships. Without a target it starts the scenario immediately, except contracts,
which default to a one-pilot lobby and accept at most four pilots. Normal server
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

This option, or normal startup without a server option, starts the matching
`voxellancer-server` beside the game, selects contracts, chooses an available
loopback port, and connects asynchronously while the main menu is visible.
The server process is stopped when the game exits. Large-combat benchmarks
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
(2200 in contracts, whose hostiles start beyond weapon range);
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
