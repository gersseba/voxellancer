# Ship authoring and voxel formats

## Ships and factions

Ships are defined per folder (see below). Each ship's `[general] faction` is its
roster faction key: `federation`, `alliance`, `union`, `kingdom`, `trade_federation`,
`bounty_hunters`, `rogues`, `syndicate` or `ashen`. `data/campaign/roster.txt` lists
the ships of the Conquest campaign. `[general] archetype` names a ship's
purpose at a glance: Fighter, Interceptor, Gunship, Courier, Corvette, Freighter,
Miner, Frigate or Cruiser (list in `src/resource/shiparchetype.cpp`). The ship viewer
shows it as "Fighter: Bolt" and filters the list by faction (Left/Right or click the
filter button). Layout helpers for authoring ships live
in `tools/ship-designs.py` (Python 3, no dependencies).

## Ship folders

Every ship lives in its own folder, `data/worldobjects/ships/<name>/`, holding
`<name>.ini` (the definition, loaded by name), `<name>.vxl` (the compact voxel model),
`<name>.png` (a render of the model), `conquest.ini` for ships of the campaign and,
for ships designed in text, `design.md`. `tools/generate-ships.py` generates and refits
roster ships from `tools/ship-targets.ini`, `tools/ship-blueprints.ini`,
`tools/ship-kit.py` and `tools/ship-recipes.py`; see [ship design patterns](12_ship_design_patterns.md). A ship that reuses another ship's model points
`voxelcluster` at it relatively, for example `../bolt/bolt.vxl`.
Non-ship objects and projectiles keep using `data/worldobjects/` and
`data/voxelcluster/`.

## Compact `.vxl` format

All voxel models in `data/` are stored as `.vxl`: magic `VXL1`, `u16` width/height/depth, a typed
flag, a palette of `u32` cell codes (`TGRRGGBB` as in the typed CSV, `0` = empty)
and varint (palette index, run length) pairs over all cells in CSV order. Empty
space costs almost nothing: all ship models shrank from 7.1 MB of CSV to about
60 KB. CSV still loads, and `python3 tools/ship-designs.py pack|unpack <files>`
converts between the two (edit as CSV, then pack). Python `read_cluster` and
`write_cluster` choose the format by extension.

## Ship viewer

`voxellancer-shipviewer` (run it from the repository
root) shows the skybox and every ship in `data/worldobjects/ships/`. Pick a ship
from the list (click, or Up/Down), drag with the left mouse button to turn it,
use the wheel to zoom and click the toggle or press Tab to switch between the
visual and the functional (role colored) layout. `R` resets the view.

The harness does not build it; after a harness build, add it with your build
directory (`build/macos` on macOS, `build/agent-vcpkg-stable` elsewhere):

```sh
cmake --build <build-dir> --config Release --target voxellancer-shipviewer
```

## Voxel cluster CSV formats

A cluster CSV starts with `width,height,depth`, followed by one block per layer
(top layer first) of `depth` rows of `width` color tokens. The game loads only the
typed format; legacy files must be converted first:

- **Typed** (header `width,height,depth,typed`): each token is `#TGRRGGBB`.
  `T` is the voxel type (`0` hull, `1` armor, `2` shield generator, `3` cockpit,
  `4` weapon mount, `5` engine slot, `6` fuel, `7` energy generator, `8` crew, `9` cargo;
  see `type` in `data/voxels.ini`), `G` is the hardpoint or engine-slot group
  (0-15) or the crew role (0 captain, 1 gunner, 2 engineer, 3 navigator, 4 tactician), and `RRGGBB` is the visual color used in game. Empty mounts and engine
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
