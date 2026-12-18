---
name: ship-creation
description: Create a new Voxellancer ship, or change the layout of an existing one, with the required special voxels (energy, shield, cargo, fuel) calculated and placed, a screenshot saved next to the model, and the ship configuration written. Optionally registers the ship for Conquest. Use when asked to design, author, reshape or refit a ship.
---

# Ship creation

A ship is a folder `data/worldobjects/ships/<key>/` holding:

| File | Content |
|---|---|
| `<key>.vxl` | the model: hull, cockpit, hardpoints, engines, special voxels |
| `<key>.ini` | general data only: `[general]` (name, faction, archetype, speed, turn, energy), `[hardpointGroupN]` (direction, fieldOfAim), `[engineslotGroup0]` |
| `<key>.png` | screenshot of the model, always present |
| `conquest.ini` | Conquest only: `[conquest]` (price, tier ranges incl. `thrusterTier=low-high`, ...) and `[loadout]` (default guns, shield, energy, `thruster=BALANCED|DRIVE|AGILE`) |

Development-only data (`mounts`, `targetVoxels`, and `shield`/`cargo` for ships
without a `conquest.ini`) lives in `tools/ship-targets.ini`, never in the ship
folder. There is no `[design]` section, `equipped` or `mountable`: any gear can be
mounted, limited by cost and energy only. Do not edit legacy ships (eagle, mox,
basicship, ...) unless asked; tests depend on some of them.

## Inputs

Ask only if a decision materially changes the result:

- **Mode:** new ship, or change of an existing one.
- **Used in Conquest?** (extra input) If yes, also write `conquest.ini` and append the
  key to `data/campaign/roster.txt` (the order is part of saves and the protocol, so
  append only). If no, create neither.
- For a new ship: key (must not exist), faction, class, speed, turn rate, energy,
  mounts, voxel budget, shield, cargo. For Conquest also the price and loadout; copy
  the shape of a comparable ship's `conquest.ini`.

## Special voxels

Stats come from voxels, so the required count follows from the configuration:

- energy voxels = `ceil(energy / 20)` (`energy` in `tools/ship-targets.ini`) (Mk I base 20 per voxel)
- shield voxels = `ceil(shield / 20)`
- cargo voxels = `cargo` (1 each)
- fuel voxels = `1 + mounts // 4`, plus one crucial voxel at the core

They are placed inside the hull in clusters (energy aft, shield forward, cargo
in the middle); if the interior is full, cargo goes on the outside and a note is
printed. If the hull cannot hold them, raise `targetVoxels` or lower the stats and
report it. Constants are `VOXEL_ENERGY` and `VOXEL_SHIELD` in `tools/generate-ships.py`.

## Create a new ship

```sh
python3 tools/generate-ships.py --create <key> --faction <f> --class <Fighter|...> \
  --speed N --turn N --energy N --mounts N --voxels N --shield N --cargo N
```

This writes the INI and the `tools/ship-targets.ini` entry, then generates the model, places and
counts the special voxels, checks layout and connectedness, and saves `<key>.png`.

### Design blueprints

Shapes are not free-form: `tools/ship-kit.py` holds the part-kit recipes (`lf_crescent`, `lf_gull`,
`lf_x`, `hf_pod`, `hf_double`, `bomber`, `bomber_2`, `courier`..`courier_3`, `freighter`, `freighter_2`,
`miner`, `gunship`, `gunship_2`, `corvette_pod`, `battleship_pod`, and the bounty hunter `bh_*` recipes), and `tools/ship-blueprints.ini`
assigns one per faction, class and variant (`Fighter.2 = lf_gull`) plus the faction's look
(`length`, `aspect`, `boxy`, `span`). The design rules are in `doc/12_ship_design_patterns.md`.

1. Before `--create`, make sure the faction's section has an entry for the ship's class and
   `variant` (the `variant=` of its `conquest.ini`; a missing variant uses `Class.1`). Pick the
   recipe that fits the role and mount count, or add a recipe to the kit.
2. A weapon mount is one voxel: guns sit at the tip of 1-voxel barrels under the wing front
   edges, or on the diagonal voxels of a 2x2 pod; never put mounts on voxels that only look like a
   gun. Thrusters sit on the rear face of the hull, not on pods.
3. If a recipe cannot carry the mounts or fails a check, the generator prints a `note:` and falls
   back to the generic extruded hull. Prefer another recipe or look value over the fallback.
4. Preview without writing to `data/`: `python3 prototypes/ship-prototypes.py --faction <f> [--only key]`
   writes renders (normal and `_functional`, one color per special voxel), a sheet and a result table
   to `prototypes/factions/<f>/`.
5. Generate with `--only <key> --write-config`; look at the saved `<key>.png`.

For a hand-authored model, build the `.vxl` with `tools/ship-designs.py` `write_cluster`, then
run `--refit <key>` so the special voxels are computed and placed and the screenshot is created.

## Change an existing ship

1. Read the INI, `conquest.ini`, the entry in `tools/ship-targets.ini` and the model
   (`designs.read_cluster(path, True)`, then render it) to understand the configuration
   and the current layout.
2. Change the layout only: edit cells with `read_cluster`/`write_cluster` (keep
   hardpoint and engine voxels in line with the INI groups). Leave every config file
   unchanged unless the user asks for a config change; if asked, edit the config and
   keep the targets in `ship-targets.ini` consistent.
3. `python3 tools/generate-ships.py --refit <key>` recomputes and re-places the special
   voxels for the current configuration, leaves hull, cockpit, engines and weapons as
   edited, re-checks everything and refreshes `<key>.png`. The INI is only rewritten
   with `--write-config`.

## Validate and deliver

- The generator asserts layout (`check_layout`), connectedness, hardpoint count and
  the exact special voxel counts on every run. Run `python3 test/loader/test_ship_designs.py`.
- For a Conquest ship, run `cmake -P tools/agent-check.cmake`; the roster tests check
  `roster.txt` against the folders with a `conquest.ini` and the voxel counts. Report
  failures and blockers exactly; never present unrun checks as passing.
- Show the saved `<key>.png` (offline render, not an in-game frame; for real frames use
  the `ui-screenshot-testing` skill). List the files changed and any note, such as
  cargo kept outside the hull.
