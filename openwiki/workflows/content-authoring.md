---
type: workflow
title: Data-defined content authoring
description: Explains recursive INI loading, per-ship VXL models, exclusive voxel roles and dual colors, equipment defaults and runtime ownership.
tags: [content, properties, ini, voxel, authoring, ships]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
---

# Data-defined content authoring

Client and server load configuration, voxel roles and the world-object,
weapon, engine, shield and projectile properties before constructing content.
Runtime paths are relative to the repository root. `PropertyDirectory`
recursively visits `.ini` files and prefixes properties with each file's
basename, not its parent directory. Names must therefore be unique across
the scanned tree.

## INI property model

Sections and keys become `<basename>.<section>.<key>`. `PropertyManager`
holds typed collections for numbers, booleans, strings, vectors, input mappings
and string lists. There is no independent complete schema per content file:
builders determine required values and explicit defaults. Unreadable property
files log and throw; `general.scale` defaults to 1.0.

`WorldObjectBuilder` dispatches `general.type` to bullet, rocket, ship or other
construction. Ships and rockets require an explicit `World`; scenario helpers
supply their owning world rather than a global presentation world.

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
For example, `ships/mox/mox.ini` is a legacy-faction Freighter archetype with
fighter simulation type, a relative VXL model, shield slot, two weapon groups
and an engine group.

## Validation and extension

Use the builders and focused tests, not sample assets alone, as the schema
authority. `test/loader/testclusterloader.cpp` covers CSV/VXL/ZOX and typed
roles; Python ship tests cover tooling and layout checks. Property tests
exercise typed access/defaults/reloads. `test/equipment/testshield.cpp` verifies
world-selected geometry and NONE behavior in a server world.

New ship assets must be connected and their groups must agree with the INI;
inspect mount clearance and generator placement independently. See
[voxel mechanics](../concepts/voxel-ships-and-damage.md) for generator loss and
splitting, and [Lua scripting](../integrations/lua-scripting.md) for loading
content from scripts.
