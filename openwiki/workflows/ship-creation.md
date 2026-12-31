---
type: workflow
title: Creating and Validating Ships
description: End-to-end workflow for authoring a new voxel ship — .vxl model, .ini definition, generation.json and reference.png provenance — plus validation with tools/ship-designs.py, the ship-design test suite, and in-game preview with the shipviewer.
tags: [ships, voxels, content-creation, tooling, ship-designs, shipviewer]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
sources:
  - id: openwiki-source-1766372c91f318ab1a739b7c
    resource: repo://.github/skills/ship-creation/SKILL.md
  - id: openwiki-source-f12c903ef017aaebc54e110f
    resource: repo://data/worldobjects/ships/atlas/generation.json
  - id: openwiki-source-8c010a28b68ba61be26a1a54
    resource: repo://src/shipviewer/main.cpp
  - id: openwiki-source-f74a019dddc60c1ae18cdb65
    resource: repo://tools/ship-designs.py
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
---

# Creating and Validating Ships

This page describes the full lifecycle of adding a new ship to Voxellancer:
authoring the voxel model and ini definition, recording generation provenance,
validating the design with the ship tooling, and previewing it in the graphical
shipviewer. It complements the broader [Content Authoring](content-authoring.md)
workflow and the [Voxel Ships and Damage](../concepts/voxel-ships-and-damage.md)
concept page.

## Ship Directory Layout

Each ship lives in its own folder under `data/worldobjects/ships/<name>/` and
follows the four-file convention:

| File | Purpose |
|------|---------|
| `<name>.ini` | Ship definition: `[general]` name, hardpoint/engine/shield slots, rocket bays, and `[shipparts]` voxel-part sections. |
| `<name>.vxl` | Voxel model in the Voxellancer text VXL format (header `zrox` + `position x y z color 0xRRGGBB` lines). |
| `generation.json` | Optional provenance sidecar recorded by the generation pipeline (engine, style, seed, iterations, approval info). |
| `reference.png` | Optional reference render used for visual comparison during authoring. |

Most ships ship only the `.ini` + `.vxl` pair; `generation.json` and
`reference.png` are added by the authoring pipeline described in the
[ship-creation skill](../../.github/skills/ship-creation/SKILL.md). The runtime
needs only the ini and the voxel file.

### Ini Schema

The ini uses the INI143 dialect (PropertyLoader). A minimal example is
`data/worldobjects/ships/mox/mox.ini`:

```ini
[general]
name = Mox

[hardpoint.0]
slotIndex = primary
position = 1.5, 0, 2
direction = 0, 0, -1
mountable = pulselaser

[engineslot.0]
position = -1, 0, 2
direction = 0, 0, 1
mountable = normal

[shieldslot.0]
position = 0, 2, 0
direction = 0, 1, 0
mountable = standardshield

[shipparts.part1]
voxelcluster = mox.vxl
```

Sections recognized by `ShipArchetype` (`src/resource/shiparchetype.cpp`):

- `[general]` — `name` (display name). `Ship` overrides `WorldObject::name()`
  with this value.
- `[hardpoint.N]` — a weapon hardpoint: `slotIndex` (`primary`/`secondary`),
  `position`, `direction`, `mountable` (comma-separated equipment whitelist).
- `[engineslot.N]` — an engine slot: `position`, `direction`, `mountable`.
- `[shieldslot.N]` — a shield slot: `position`, `direction`, `mountable`.
- `[rocketbay.N]` — a generic rocket bay section; each key becomes a
  `GenericRocketBay` property.
- `[shipparts.<part>]` — voxel parts added to the ship. `voxelcluster` points
  at a file resolvable by `ClusterCache` (a `.vxl` or `.csv` name, looked up in
  `data/worldobjects/ships/<name>/` first, then `data/voxelcluster/`).

Newer designs add optional metadata sections consumed by other systems rather
than `ShipArchetype`: `[general] hull = <key>` binds the ship to a hull
definition, `visualScale` scales the rendered model, and the Python tooling
accepts an `[engine]` section with `slots`, `primary`/`secondary` hardpoint
counts, and `thrust`. See `data/worldobjects/ships/dreadnought/dreadnought.ini`
and `data/worldobjects/ships/anvil/generation.json` for a generated example.

## Authoring Workflow

The ship-creation skill (`.github/skills/ship-creation/SKILL.md`) prescribes the
authoring pipeline:

1. Start from an externally supplied **style / brief**.
2. Produce an approved PixelLab reference image; at most one within-budget
   regeneration is allowed without renewed approval.
3. Iterate on the saved voxel model, comparing it visually and functionally
   against the reference, before writing the INI.
4. Keep `INI`, `VXL`, `reference.png`, and `generation.json` together in a
   unique named ship folder so PixelLab parameters and design provenance are
   preserved.

## Validation Tooling

### `tools/ship-designs.py`

`tools/ship-designs.py` is the python CLI for inspecting, validating, and
pre-rendering ship designs. Run it from the repo root:

```bash
# Validate every ship folder (discovery scan of data/worldobjects/ships/)
python3 tools/ship-designs.py --validate

# Validate one design
python3 tools/ship-designs.py --validate anvil

# Print a one-line summary per ship (voxels, mass, engine/hardpoint/shield slots)
python3 tools/ship-designs.py --summary

# Regenerate reference.png renders (side/top/front isometric projections)
python3 tools/ship-designs.py --regen --ref-resolution 128

# See what a regen would rewrite without touching files
python3 tools/ship-designs.py --regen --dry-run
```

Modes: `--validate` (default when a ship name is given), `--summary`, `--regen`,
`--list`; `--dry-run` applies to regen. `--designs-root` overrides the designs
directory; `--out <dir>` writes renders elsewhere.

Validation checks per design (see `validate_design` and the
`tools/ship-designs.py` README in [Content Authoring](content-authoring.md)):

- **Parse** — `generation.json` must parse and expose `generator.engine` /
  `generator.model`.
- **Legacy block** — the VXL loader rejects legacy block encodings.
- **Header** — the `.vxl` must start with the `zrox` magic header.
- **Axis-aligned** — voxel positions must lie on integer grid coordinates.
- **Connected** — all voxels must form a single 6-connected component.
- **Nonzero-extent** — the model must span more than one voxel in some axis.
- **Mounts** — hardpoint/engine/shield mount cells must lie on the hull surface
  with matching `mountable` whitelists.
- **Engine consistency** — hardpoint counts must match the generation metadata.

`--regen` renders `reference.png` projections with the in-tool software
rasterizer (`render_reference_png`) and is the deterministic way to refresh
reference images after a model edit.

### Python-driven test

`test/loader/test_ship_designs.py` wraps the CLI: it discovers every design via
`--list`, runs `--validate` for each in a subprocess, and asserts the output
reports zero errors. It is the fastest way to catch a broken ship folder in CI
or before committing.

### C++ loader test

`test/loader/testclusterloader.cpp` (binary `testclusterloader`) is a BDD-style
bandit test that exercises `ClusterLoader` directly against typed CSV data
(`test/loader/typedtest.csv`, `typedtest.vxl`): it verifies that a loaded
cluster has the expected voxel count and that each voxel receives the color and
hitpoints implied by its typed role (`engine` → yellow/25 hp, `hardpoint` →
orange/150 hp, `cockpit` → red/100 hp, `fuel`/`shield` → cyan/50 hp, default →
grey/25 hp).

## Runtime Loading

### ClusterCache / ClusterLoader

`ClusterCache` (`src/resource/clustercache.h/.cpp`) is a singleton cache that
resolves a voxel-cluster file name to a parsed `std::shared_ptr<VoxelCluster>`.
It tries the name verbatim, then `data/worldobjects/ships/<name>/`, then
`data/voxelcluster/`, and caches the result. `ClusterLoader` parses both the
legacy CSV format (`data/voxelcluster/*.csv`: rows of `x,y,z,color,hp`) and the
VXL text format; for CSV input it consults a `ColorCoder` (`src/resource/
colorcoder.h/.cpp`) that maps legacy role colors (engine `0xF8C21C`, hardpoint
`0xF05A28`, cockpit `0xE01A2B`, shield `0x00B1B0`, fuel `0x68A357`, iron
`0x55565B`) to typed voxels via the `type:<role>` or `voxel:<type>` prefixes.

`data/voxelcluster/*.csv` is therefore the legacy/alternate path: small shared
clusters (bullets, banner, moxtar, snowball, …) still live there, while ships
now use per-folder `.vxl` files.

### ShipArchetype / WorldObjectBuilder

`WorldObjectBuilder` (`src/resource/worldobjectbuilder.cpp`) is the generic
factory: it reads the ini, inspects the `[general] type=` key, and dispatches
to `buildShip()`, `buildBullet()`, or `buildRocket()`. `buildShip()` loads the
voxel cluster(s) through `ClusterCache`, then instantiates the component
sections listed above (hardpoints become `Hardpoint` objects with
`slotIndexFromString`, engine slots become `EngineSlot` with `EngineVoxel`
lookup, shield slots become `ShieldSlot`, `[rocketbay.*]` becomes a
`GenericRocketBay`, and `[shipparts.*]` sections are attached as extra parts).
`ShipArchetype` (`src/resource/shiparchetype.h/.cpp`) is the half of this that
knows the ship-specific sections and binds equipment into the fresh `Ship`.

### Shipviewer

`voxellancer-shipviewer` (`src/shipviewer/main.cpp`, scene in
`src/shipviewer/shipviewerscene.cpp`) is a standalone GLFW binary (defined in
the root `CMakeLists.txt`) for visually inspecting ships without launching the
game. It scans `data/worldobjects/ships/` for folders whose name matches the
`<name>.vxl` inside, and cycles through them:

- **F1** — next model, **F2** — previous model, **F11** — cycle forward,
  **F12** — cycle backward.
- **N / Shift+N** — next / previous faction (filters the model list by the
  faction encoded in the ship's faction palette).
- **F** — toggle functional-color coding (role colors vs. authored colors).
- **T** — toggle top-down orthographic view.
- **Esc** — quit.

The scene (`ShipViewerScene`) builds the current ship with
`WorldObjectBuilder`, wraps it in a rotating group, and draws it with the same
voxel renderer the game uses, so what you see is what the engine will produce.

## End-to-End Flow

<!-- openwiki: mermaid parse failed and this diagram was converted to a text fence so it does not break rendering. Fix the diagram source and restore the mermaid fence. Parser error: Heuristic: a semicolon inside a label breaks rendering; rephrase the label. -->
```text
flowchart LR
    subgraph author["Authoring"]
        brief["Style / brief"]
        ref["reference.png<br/>(PixelLab, approved)"]
        vxl["&lt;name&gt;.vxl"]
        ini["&lt;name&gt;.ini"]
        gen["generation.json"]
        brief --> ref --> vxl --> ini
        vxl --> gen
    end

    subgraph validate["Validation"]
        cli["tools/ship-designs.py<br/>--validate / --summary / --regen"]
        pytest["test_ship_designs.py"]
        cli --> pytest
    end

    subgraph runtime["Runtime"]
        cache["ClusterCache<br/>(.vxl / .csv + ColorCoder)"]
        builder["WorldObjectBuilder"]
        arch["ShipArchetype"]
        ship["Ship instance<br/>(hardpoints, engines,<br/>shields, rocket bays, parts)"]
        cache --> builder --> arch --> ship
    end

    viewer["voxellancer-shipviewer"]

    ini --> cli
    vxl --> cli
    gen --> cli
    vxl --> cache
    ini --> builder
    viewer --> builder
    ship --> ingame["In-game Ship"]
```

## Related Pages

- [Content Authoring](content-authoring.md) — broader asset pipeline (fonts,
  textures, Lua docs, markdown).
- [Voxel Ships and Damage](../concepts/voxel-ships-and-damage.md) — how voxel
  models map to in-game damage and destruction.
- [Build and Test](../development/build-and-test.md) — how to compile the
  shipviewer target and run the loader tests.
