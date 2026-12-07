---
name: ship-creation
description: Create an original Voxellancer ship from a visual style and a ship description, using a PixelLab reference, an iterated voxel CSV, comparison renders, and a playable ship INI. Use when asked to design or author a new ship from a visual reference.
---

# Ship creation

Produce an original ship matching the supplied visual style and description.
Deliver a PixelLab reference, a matching 3D voxel layout, side-by-side visual
and functional renders, and a ship definition. Do not copy existing IP designs
or use an existing ship's geometry as the new design.

## 1. Establish the brief

- Obtain the visual style from the user's supplied definition or reference; it
  is defined outside this skill. Ask for it if it cannot be found. Resolve the
  ship's role, approximate size, intended loadout and any constraints from the
  request or existing comparable ships; ask only when a missing decision
  materially affects the result.
- Pick a unique ship name and check that `data/worldobjects/ships/<name>/` does
  not already exist. Each ship lives in its own folder holding `<name>.vxl`,
  `<name>.ini`, and, for generated ships, `reference.png` and `generation.json`. Do not overwrite or replace existing ships or change scenarios unless
  requested.
- Review `README.md`'s voxel CSV section, `data/voxels.ini`,
  `tools/ship-designs.py`, comparable `data/worldobjects/ships/*/*.ini` files, and
  `src/resource/worldobjectbuilder.cpp`. The current source and data are
  authoritative if conventions change.

## 2. Create and review the reference

- Discover the available PixelLab image-generation tools and current costs.
  Before a non-trivial generation, tell the user the intended output and known
  cost, including the potential cost of one regeneration, and obtain approval.
  Never send source code, credentials or unrelated project data to PixelLab.
- Generate one original 2D reference from the style and ship brief. Request a
  single isolated ship, a clear consistent camera angle, a visible silhouette
  and enough detail to model its major shapes. Use a supplied style reference
  only if appropriate and authorized.
- Inspect the resulting image. If it does not satisfy the brief, regenerate at
  most once without another approval, provided that regeneration was within the
  approved cost. Ask before any further regeneration or additional spend.
  If PixelLab is unavailable or generation fails, report the blocker; do not
  pass off another image as a PixelLab result.
- Save the chosen image as `reference.png` in the ship's folder, and record the
  generation in `generation.json` next to it: the PixelLab tool, job id, download
  URL and request parameters, plus the design values used to build the ship.

## 3. Build and iterate the voxel ship

- Author an original 3D model in `data/worldobjects/ships/<name>/<name>.vxl`, following the
  current typed format documented in `README.md` (author as CSV or via `write_cluster`, stored as `.vxl`; `ship-designs.py pack` converts). `#TGRRGGBB` stores one
  type, group and independent visual RGB per cell; `#00000000` is empty.
  Avoid black hull cells that encode as empty. Maintain separate functional
  and visual colors; consult `data/voxels.ini` for the functional mapping.
- Reconstruct the reference's silhouette, proportions, depth, major structures,
  color placement and distinctive features, rather than only its top outline.
  Use the reference camera angle for comparison and inspect another angle to
  catch flat or disconnected shapes. The model's nose points toward negative Z,
  Y is up, and CSV layers are written top first.
- Each voxel has exactly one role. Place shield and energy generators near the
  middle, usually with multiple shield generators in a cluster; place cockpit,
  crucial, fuel and engines sensibly. Keep generic weapon mounts at exposed
  edges with room around them, raised one voxel when needed, and clear paths
  toward the nose and their configured firing directions. Weapons are defined
  by the INI, never by the layout. Ensure the hull is connected.
- Render the model and inspect it against the reference. Show the visual and
  functional renders adjacent at the same angle and scale, with the reference
  alongside; also inspect a top or other useful view. Iterate the geometry and
  visual colors, rerendering and actually reviewing each iteration, until the
  important visual features match. If a feature cannot be matched, report the
  discrepancy rather than claiming success. Functional colors identify roles,
  not visual paint; use slices or an explicit role inventory to inspect modules
  hidden inside the hull.
- `tools/ship-designs.py` provides reusable `read_cluster`, `write_cluster`,
  `functional_colors`, `render`, `compose`, `write_png`, `connected` and
  `check_layout` functions. Import it from a small task-specific script and
  render the actual new CSV after saving it, not just an in-memory model. Its
  CLI `generate`, `check` and `render` commands are restricted to the four
  existing proposals; they do **not** validate or render arbitrary new ships.
  Offline renders are not in-game screenshots. If actual game frames are needed,
  use the `ui-screenshot-testing` skill and obey its window-approval rules.

## 4. Create the ship INI

- Write `data/worldobjects/ships/<name>/<name>.ini`, referencing `<name>.vxl` in
  `[general] voxelcluster`. Follow current comparable definitions and builder
  requirements for `type`, `ship_type`, `shield_type`, scale and other settings.
  Equip a shield and include shield-generator voxels; choose appropriate energy
  settings where needed.
- Define every used `[hardpointGroupN]` and `[engineslotGroupN]` with valid
  mountables and directions, and a field of aim for each hardpoint. Specify the
  default weapon and shield separately from the CSV using the builder's INI
  conventions; verify that equipped items are compatible and exist under
  `data/equipment/`. Do not assume INI ordering determines default equipment.
  Check existing engine defaults in the builder. Keep the ship additive:
  placing the INI and CSV does not itself put it in a scenario.

## 5. Validate and deliver

- Reload the saved CSV and verify dimensions, occupied cells, one role per cell,
  connectedness, shield generators, and used hardpoint/engine groups against
  the INI. Run `check_layout` with directions from the new INI
  (`weapon_directions(<name>)`), plus `connected`; inspect generator placement,
  mount clearance and interior modules independently. The helper has
  proposal-specific checks and is not a substitute for validating the complete
  new ship or its INI.
- Verify the INI and referenced equipment can be loaded by the current game
  builder, using a focused existing test or adding focused coverage when
  practical. Run the repository validation harness from the root:
  `cmake -P tools/agent-check.cmake`. Report exact blockers or failures; do not
  present unrun checks as passing.
- Provide the saved reference and comparison images directly in the response
  using accessible artifact paths, labeling reference, visual and functional
  views. Identify the CSV and INI, summarize any mismatch or unverified
  behavior, and distinguish offline previews from in-game screenshots.
