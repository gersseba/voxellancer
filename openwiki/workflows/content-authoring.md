---
type: workflow
title: Data-defined content authoring
description: How Voxellancer loads and tunes game data — INI properties, voxel models, equipment definitions, sound and HUD assets, scenario config, and the in-game developer tuning layer.
tags: [content, properties, ini, voxel, authoring, ships, tuning]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
sources:
  - id: openwiki-source-1faa32aeb300e27e3af6938c
    resource: repo://data/config.ini
  - id: openwiki-source-5ca93b9b55d0657998d45110
    resource: repo://data/ui/fonts/README.md
  - id: openwiki-source-a9907f075111df630e9e5b36
    resource: repo://data/worldobjects/ships/mox/mox.ini
  - id: openwiki-source-8d08d5eed5a716350d4a70bb
    resource: repo://src/equipment/rocketcatalog.cpp
  - id: openwiki-source-39eee715a8f5726abaa56b07
    resource: repo://src/equipment/rocketcatalog.h
  - id: openwiki-source-2c3dc679f3d943ec0f03e383
    resource: repo://src/equipment/rockettuning.cpp
  - id: openwiki-source-4677c7fb75b2b8fe3f7c8220
    resource: repo://src/equipment/shieldtype.h
  - id: openwiki-source-0c96897fcf9d901e5803a3a8
    resource: repo://src/equipment/weaponcatalog.cpp
  - id: openwiki-source-5191d29de4823d02079559a2
    resource: repo://src/equipment/weapontuning.cpp
  - id: openwiki-source-1a440e915107d39ccb794aed
    resource: repo://src/gamestate/game.cpp
  - id: openwiki-source-c3ab61cfc7ad35e7c98e498d
    resource: repo://src/gamestate/gameplay/gameplayscene.cpp
  - id: openwiki-source-d364d949938a433276255c32
    resource: repo://src/main.cpp
  - id: openwiki-source-f7e22eb298ebdf166e6a759b
    resource: repo://src/property/property.h
  - id: openwiki-source-042d34128dd3110958321569
    resource: repo://src/property/propertycollection.inl
  - id: openwiki-source-66265a175fd061cf3d08de7c
    resource: repo://src/property/propertyconverter.h
  - id: openwiki-source-c77ad3ab0ea096c2ad79f31f
    resource: repo://src/property/propertydirectory.cpp
  - id: openwiki-source-62e72948d6c6a59756eeb9ae
    resource: repo://src/property/propertymanager.cpp
  - id: openwiki-source-ca1d576c3927dd776a2057ef
    resource: repo://src/property/propertyregex.h
  - id: openwiki-source-ed5754f5e6bd466a90c9d3a3
    resource: repo://src/resource/clustercache.cpp
  - id: openwiki-source-4e54ad39628129720e79bf5b
    resource: repo://src/resource/clusterloader.cpp
  - id: openwiki-source-ecba07e7ff1617238fcf1460
    resource: repo://src/resource/colorcoder.cpp
  - id: openwiki-source-de18b019c6fae68c5e0bb263
    resource: repo://src/resource/enginebuilder.cpp
  - id: openwiki-source-42346af5c16e3281a0739574
    resource: repo://src/resource/shieldbuilder.cpp
  - id: openwiki-source-c7449cbccad8d35aad022923
    resource: repo://src/resource/weaponbuilder.cpp
  - id: openwiki-source-f59b1c47d9e37da164ed7197
    resource: repo://src/resource/worldobjectbuilder.cpp
  - id: openwiki-source-f3b131cfec992caceffcc7b6
    resource: repo://src/server/main.cpp
  - id: openwiki-source-8a5dd1d83b8095f59f52600d
    resource: repo://src/sound/soundproperties.cpp
  - id: openwiki-source-c040b24d7af3d008d057d4f6
    resource: repo://src/ui/developerconsole.cpp
  - id: openwiki-source-27ece6fc6ad2c847461ba9dd
    resource: repo://src/ui/developerconsole.h
  - id: openwiki-source-2d1b86a04ee6563cb65bbb1c
    resource: repo://src/ui/uifont.cpp
  - id: openwiki-source-56269a4ef6628765b5d62351
    resource: repo://src/world/basescenario.cpp
  - id: openwiki-source-d822b999e031aa3b7a0868ab
    resource: repo://src/world/world.cpp
  - id: openwiki-source-bd4b1081566fcaeb3305fe3d
    resource: repo://test/equipment/testshield.cpp
  - id: openwiki-source-bfc735ecd358e18b58f4789b
    resource: repo://test/property/testproperty.cpp
  - id: openwiki-source-f74a019dddc60c1ae18cdb65
    resource: repo://tools/ship-designs.py
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
---

# Data-defined content authoring

Client and server load configuration, voxel roles and the world-object,
weapon, engine, shield and projectile properties before constructing content.
Runtime paths are relative to the repository root. `PropertyDirectory`
recursively visits `.ini` files and prefixes properties with each file's
basename, not its parent directory. Names must therefore be unique across
the scanned tree.

## Property system

Three classes form the property layer (`src/property/`):

- **`Property<T>`** — typed accessor used throughout the code. Constructing
  `Property<float>("mox.general.maxSpeed")` registers and reads that key;
  a second constructor argument supplies a default when the key is absent.
- **`PropertyManager`** — singleton that loads `.ini` files, owns one typed
  `PropertyCollection<T>` per value type, and updates previously-read values
  when a later file redefines the same key. It implements `glow::Changeable`,
  so listeners can be notified about changes.
- **`PropertyConverter`** — string→type converters for `float` (with a `DEG`
  suffix that converts degrees to radians), `int`/`uint32` (hex `0x…`
  accepted), `bool`, `char`, `std::string`, `glm::vec2/3/4`, `InputMapping`,
  and comma-separated `std::list<std::string>`.

`PropertyManager::load(file, prefix)` parses `key = value` lines under
`[section]` titles and stores them as `<prefix>.<section>.<key>`. A file that
cannot be opened logs `glow::fatal` and throws `std::runtime_error`. There is
no independent complete schema per content file: builders determine required
values and explicit defaults, and missing required keys throw when the builder
reads them.

`PropertyDirectory(path).read()` walks a directory recursively, matches every
`*.ini` file, and calls `PropertyManager::load` with the file's basename as
prefix. This is how `data/worldobjects`, `data/equipment/engines`,
`data/equipment/shields`, `data/equipment/weapons` and
`data/equipment/projectiles` are loaded. `data/config.ini` and
`data/voxels.ini` are loaded individually (the latter under the `voxels`
prefix), and the client also loads the user-specific `controls.ini` and
`settings.ini` from the user config directory.

## Ship folders and model paths

Ships live in `data/worldobjects/ships/<name>/` with `<name>.ini` and
`<name>.vxl`. Generated ships also keep `reference.png` and `generation.json`.
`WorldObjectBuilder::clusterPath` first resolves `general.voxelcluster` relative
to that ship folder, then falls back to `data/voxelcluster/`. A reused model can
be referenced as `../basicship/basicship.vxl`. Non-ship models still use the
legacy cluster directory. Missing model files throw during loading.

`general.faction` identifies the roster; absent values default to `legacy`.
The authored roster factions are confederation, alliance and outlaws.
`legacy` marks other usable ships, not another strategic major faction.
`general.archetype` is the player-facing role and is separate from the builder's
`ship_type=fighter|cruiser`. The ship viewer filters by faction and displays
archetype/name. Conquest's roster/economy table is a separate registration point;
adding an INI does not automatically add a hull to that campaign or a scenario.

### Current ship ini schema

`WorldObjectBuilder` reads these sections for a ship (see
`data/worldobjects/ships/mox/mox.ini` for a minimal example):

| Section | Keys | Purpose |
|---------|------|---------|
| `[general]` | `type=ship`, `faction`, `archetype`, `maxSpeed`, `turnRate`, `ship_type` (`fighter`/`cruiser`), `shield_type` (`HULL`/`SPHERE`/`NONE`), `voxelcluster`, `contactName`, `hullThreat`, `mobilityThreat`, `weaponEnergyCapacity`, `weaponEnergyRegeneration`, `weaponEnergyDelay`, `scale`, `collisionFieldOfDamage` | Ship identity, handling, energy and model |
| `[hardpointGroupN]` | `mountable` (comma-separated weapon keys), `direction`, `fieldOfAim`, `equipped` | One section per weapon-mount group in the model; `direction` and `fieldOfAim` are required |
| `[hardpointCellX_Y_Z]` | `equipped` | Per-cell override of the group default; `none` leaves that mount empty |
| `[engineslotGroupN]` | `mountable`, `direction` | One section per engine-slot group |
| `[shieldslotN]` | `mountable`, `equipped` | Numbered contiguously from zero |

`[shipparts]` and `[rocketbay]` sections are no longer part of the runtime
schema; the builder reads hardpoint groups, engine-slot groups and shield slots
from the sections above and derives their positions from the typed voxels of
the model.

The mox definition, for example, is a `legacy`-faction `Freighter` archetype
with `ship_type=fighter`, `shield_type=SPHERE`, a relative `mox.vxl` model, one
shield slot (`thinshield`), two hardpoint groups (both mounting `pulselaser`
with different `fieldOfAim`), and one engine-slot group (`mginemk1`).

## Typed CSV and compact VXL

`ClusterLoader` accepts CSV, VXL and ZOX inputs. For editable CSV:

- The header is `width,height,depth,typed`.
- Each occupied cell is `#TGRRGGBB`: one type nibble, one group nibble and
  independent visual RGB. `#00000000` is empty.
- Layers run from top Y downward; each has depth Z rows of width X cells,
  followed by a blank separator. The nose is negative Z.
- Types in `data/voxels.ini` are hull, armor, shield generator, cockpit, generic
  weapon mount, engine slot, fuel, energy generator and crucial.

Legacy three-value CSV headers still load `#RRGGBBAA` cells, ignoring alpha.
Their role prefixes are encoded in RGB and black is empty. Typed models avoid
conflating paint with role; black plain-hull code zero still means empty.

VXL stores the same cells compactly: `VXL1` magic, little-endian 16-bit
dimensions, typed flag, varint palette count, 32-bit cell-code palette, then
varint palette-index/run-length pairs in CSV traversal order. The loader
rejects truncated headers/palettes, invalid varints and invalid runs.

```sh
python3 tools/ship-designs.py pack <model.csv>
python3 tools/ship-designs.py unpack <model.vxl>
python3 tools/ship-designs.py convert <legacy.csv>
```

`read_cluster`/`write_cluster` select encoding by extension. Preserve type,
group and visual color when round-tripping, not just voxel count.
`ClusterCache` caches source voxels per filename. `fillObject` creates coded
role-specific clones; `fillCluster` creates plain visual clones for display.
Do not treat a cached model edit as a guaranteed live reload.

## Functional versus visual colors

Every occupied voxel has exactly one role. `ColorCoder` constructs one
corresponding voxel class (or plain/armored hull) and applies its independent
visual RGB. Functional colors come from `data/voxels.ini`: every type has a
distinct color, with default hull light gray. All generic mounts share the
mount color regardless of equipped weapon.

Visual previews use layout paint; functional previews use role colors over
the identical geometry and camera. Equipped weapons/engines may draw their own
visuals in game. Interior modules require slices or inventory checks rather
than assuming an exterior render proves placement. See
[reference-driven ship creation](ship-creation.md).

## Equipment defaults and handling

Every used hardpoint group needs `[hardpointGroupN]` direction, fieldOfAim and
mountable weapon keys; engine groups need direction and mountable engine keys.
The layout encodes generic mount groups, never weapon identities.

Weapon defaults use group `.equipped`, optionally overridden per cell by
`[hardpointCellX_Y_Z] equipped=...`; `none` leaves that mount empty.
Shield defaults use `[shieldslotN] equipped=...`. Both defaults must be
mountable. Without explicit values the builder uses the first entry returned
by `mountables()`, not necessarily the first textual INI entry. Engines use
that first-entry behavior without the same explicit equipped override.
Shield slots must be numbered contiguously from zero.

`general.maxSpeed`/`turnRate` can define hull handling through `ShipHandling`,
separately from engine identities. Weapon-energy capacity/regeneration/delay
are configured on components. Shield generators and shield equipment are
different: generators provide distributed capacity, slots select the shield.
`ShieldBuilder` initializes max/current HP, regeneration and optional recharge
delay from equipment data.

Ships must declare `shield_type=HULL|SPHERE|NONE`. Unknown ship/shield type
values throw; missing cockpit or crucial voxels warn. Non-NONE ships adopt the
world's selected shield shape during construction; NONE opts out of geometry.

## Equipment definitions

`data/equipment/weapons/*.ini`, `data/equipment/projectiles/*.ini`,
`data/equipment/engines/*.ini` and `data/equipment/shields/*.ini` are loaded
recursively and referenced by basename from ship `mountable` lists and from
`general.bullet` of a weapon.

- **Weapon** (`pulselaser.ini`): `[general] type=gun`, `cooldownTime`,
  `energyCost`, `bullet` (projectile key); `[visuals]`; `[sound]`; `[shop]`
  (`name`, `role`, `price`). `WeaponBuilder` reads these and sets the bullet
  speed from the projectile's `general.speed`.
- **Projectile** (`pulselaser_bullet.ini`, `moxtar.ini`): `[general]
  type=bullet|rocket`, `voxelcluster`, `lifetime`, `speed`, `spinning`,
  `scale`, `emissiveness`, `collisionFieldOfDamage`; `[impact]` with `enabled`,
  `range`, `shield`, `armor`, `normal`, `scatter`, `pellets`, `radius`,
  `propagationAngle`, `propagationFraction`, `isBlast`, `mass`; rocket
  `[special]` keys control split behaviour; `[engineslotGroup0]` mounts the
  thruster engine. `WeaponProfile::load` validates ranges and throws
  `std::invalid_argument` on invalid values.
- **Engine** (`enginemk1.ini`, `rocketthrusteragile.ini`): `[general]
  type=engine`, `directionalAcceleration`, `angularAcceleration`; `[trail]`
  (`lifetime`, `emissiveness`); `[visuals]` (`color`, `emissiveness`);
  `[sound]`. `EngineBuilder` reads `EnginePower`, `Visuals` and
  `SoundProperties` from those prefixes.
- **Shield** (`thinshield.ini`): `[general] hp`, `regeneration`,
  `rechargeDelay`; `[shop] name`, `role`, `price`. `ShieldBuilder` initializes
  max/current HP, regeneration and the optional recharge delay from these.

### Sound configuration

There is no `[sound]` section in `data/config.ini`. Sounds are configured per
equipment in `[sound]`, `[hitsound]` or `[explosionsound]` sections read through
`SoundProperties::fromProperties(prefix)`. The supported keys are `name`
(file path), `volume` (default 1.0), `attenuation` (default 1.0) and `looping`
(default `false`). The global `[audio]` section in `data/config.ini` only
carries the `musicEnabled` and `effectsEnabled` master toggles.

### Shader and UI assets

HUD and UI shaders live in `data/shader/hud/` and `data/shader/ui/`. In the
running client, **F8** calls `glowutils::File::reloadAll()`, which hot-reloads
shader source files that were loaded through the file-tracking helpers; no
restart is needed to iterate on a shader.

The HUD no longer uses `data/hud/*.csv` font bitmaps. UI text is rendered from
a generated font atlas at `data/ui/fonts/voxellancer-flight.dds` (with the
source `.png` and `.ttf` next to it), loaded by `UiFont::initialize()`. The
legacy `FontSize::SIZE3x5`/`SIZE5x7` enum values survive only as layout
metrics. The empty `data/hud/font/` directories are leftovers.

## World/scenario configuration

Both the graphical client (`src/main.cpp`) and the headless server
(`src/server/main.cpp`) load the shared world-object and equipment definitions.
The client loads `data/config.ini`, `data/voxels.ini`, controls and settings,
then `data/worldobjects` and the four equipment directories before creating the
`Game`. The server's `loadSimulationData()` does the same INI loading and runs
before the `World` is created; the world is then obtained through
`World::instance(World::Mode::Server)`.

`WorldObjectBuilder` accepts an explicit `World&` and binds constructed objects
to it. Building a ship or rocket without an explicit world throws
`std::logic_error`; `BaseScenario::worldObjectBuilder()` always passes the
scenario's own world, and `BaseScenario::load()` populates the world, spawns
queued objects and starts the script engine.

The headless server selects its scenario with
`--scenario battle|benchmark|conquest|conquest-balance|ai-comparison|ai-duel`
(plus `--duel`, `--target-players`, `--ships-per-team`, `--squad-size`,
`--benchmark-ticks`, `--listen`, `--lobby`). `battle` runs a
`ConquestCombatScenario` skirmish, `benchmark`/`ai-*` run dedicated scenarios,
and `conquest` starts the campaign host. The scenario then populates its world
through the same builder path.

The gameplay-wide shield shape is a world setting:
`data/config.ini [gameplay] shieldShape=SPHERE` is read by both client and
server, applied with `World::setShieldShape`, and validated by
`shieldShapeFromString` (unknown values throw `std::invalid_argument`). Every
non-`NONE` ship built afterwards adopts the world shape.

## Developer tuning layer

`WeaponTuning` and `RocketTuning` (`src/equipment/weapontuning.*`,
`rockettuning.*`) are a live tuning layer on top of the loaded properties.
Each exposes a set of labelled `ConfigurationField`s with min/max bounds and
the property key they override:

- `WeaponTuning` covers projectile speed, cooldown, energy cost, range,
  shield/normal damage, scatter, pellets, propagation radius/angle/fraction
  (and splash-specific centre damage for blast weapons). `refresh(world)`
  pushes the tuned values into every mounted gun in the world.
- `RocketTuning` covers centre damage, range, speed, turn rate, seeker cone,
  cooldown, price and blast radius for one rocket type; `refresh()` writes them
  into the rocket catalog (`rockets::tune`), and `rockets::resetTuning()`
  drops all overrides. Rocket base values come from the compiled
  `rocketcatalog` table, not from an INI.

The in-game **DeveloperConsole** (`src/ui/developerconsole.*`, opened with F2
in a local scenario) is the UI for this layer: it shows sliders for the gun
and rocket fields, combat-effect settings and mount fitting, and offers
**reset** and **save** actions. `reset()` restores the initial values captured
from the properties at construction; `persist()` writes the current values to
`settings.ini` in the user config directory under `weapon_<key>` /
`rocket_<key>` groups, and `restore()` reads them back on the next start.

## Validation and extension

Use the builders and focused tests, not sample assets alone, as the schema
authority. `test/loader/testclusterloader.cpp` covers CSV/VXL/ZOX and typed
roles; Python ship tests cover tooling and layout checks. Property tests
exercise typed access/defaults/reloads. `test/equipment/testshield.cpp` runs a
`ConquestCombatScenario` practice scenario in server worlds, asserts that every
spawned ship adopts the world-selected `HULL`/`SPHERE` shield geometry and has
populated shield values, and verifies that `World::setShieldShape` throws
`std::invalid_argument` for unknown shapes.

New ship assets must be connected and their groups must agree with the INI;
inspect mount clearance and generator placement independently. See
[voxel mechanics](../concepts/voxel-ships-and-damage.md) for generator loss and
splitting, and [Lua scripting](../integrations/lua-scripting.md) for loading
content from scripts.
