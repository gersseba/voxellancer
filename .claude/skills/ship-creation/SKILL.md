---
name: ship-creation
description: Create an original Voxellancer ship from a visual style and a ship description, by writing and iterating a text-based design, then building it as a voxel model with comparison renders and a playable ship INI. Use when asked to design or author a new ship.
---

# Ship creation

Produce an original ship matching the supplied visual style and description.
Deliver a text design, a matching 3D voxel layout, side-by-side visual and
functional renders, and a ship definition. The text design is the source of
truth for the model; do not generate reference images. Do not copy existing IP designs
or use an existing ship's geometry as the new design.

## 1. Establish the brief

- Obtain the visual style from the user's supplied definition or image; it
  is defined outside this skill. Ask for it if it cannot be found. Resolve the
  ship's role, approximate size, intended loadout and any constraints from the
  request or existing comparable ships; ask only when a missing decision
  materially affects the result.
- Pick a unique ship name and check that `data/worldobjects/ships/<name>/` does
  not already exist. Each ship lives in its own folder holding `<name>.vxl`,
  `<name>.ini` and the text design `design.md`. Older ships have `reference.png`
  and `generation.json` instead; leave those as they are. Do not overwrite or
  replace existing ships or change scenarios unless requested.
- Review the voxel CSV section of `doc/10_ship_authoring.md`, `data/voxels.ini`,
  `tools/ship-designs.py`, comparable `data/worldobjects/ships/*/*.ini` files, and
  `src/resource/worldobjectbuilder.cpp`. The current source and data are
  authoritative if conventions change.

## 2. Write and iterate the text design

Settle the design in text before building any voxels, while changes are cheap.
Write it to `data/worldobjects/ships/<name>/design.md` with these parts:

- **Concept:** role, character and the two or three features that make the ship
  recognizable at gameplay camera distance.
- **Dimensions:** width, height and depth in voxels, and the symmetry used.
- **Parts:** every major structure (hull, wings, bridge, engine blocks and so on)
  with its position, size, shape and how it joins its neighbors. Use voxel
  coordinates or ranges rather than adjectives alone.
- **Palette:** each visual color as `#RRGGBB` and where it goes.
- **Modules:** position, count and group of every functional role, with the
  firing direction of each weapon group.
- **Views:** ASCII top, side and front views in fenced code blocks. Use one
  character per voxel, or state the scale for large ships. Add layer slices
  where modules or shapes are hidden inside the hull.
- **Revisions:** one line per iteration saying what changed and why.

Draw the top view with the nose (negative Z) at the top, the side view with the
nose at the left, and the front view with Y up. Use this legend: `.` empty,
`H` hull, `A` armor, `S` shield generator, `C` cockpit, `W` weapon mount,
`E` engine slot, `F` fuel, `G` energy generator, `X` crucial.

Review each draft critically, revise the file and review again. Do at least one
revision, and continue until all of these hold:

- The silhouette is distinctive in the top view and fits the style and role.
- The side and front views show real depth, not a flat extruded outline.
- The views, parts list, dimensions and module list agree with each other.
- Proportions and size make sense next to comparable existing ships.
- The module placement satisfies the rules in section 3.

Show the user the concept and views before modeling. Continue without waiting
unless they asked to review the design first, and fold any feedback they give
into the design before changing the model.

## 3. Build and iterate the voxel ship

- Author an original 3D model in `data/worldobjects/ships/<name>/<name>.vxl`, following the
  current typed format documented in `doc/10_ship_authoring.md` (author as CSV or via `write_cluster`, stored as `.vxl`; `ship-designs.py pack` converts). `#TGRRGGBB` stores one
  type, group and independent visual RGB per cell; `#00000000` is empty.
  Avoid black hull cells that encode as empty. Maintain separate functional
  and visual colors; consult `data/voxels.ini` for the functional mapping.
- Build the design's silhouette, proportions, depth, major structures, color
  placement and distinctive features, rather than only its top outline. The model's nose points toward negative Z,
  Y is up, and CSV layers are written top first.
- Each voxel has exactly one role. Place shield and energy generators near the
  middle, usually with multiple shield generators in a cluster; place cockpit,
  crucial, fuel and engines sensibly. Keep generic weapon mounts at exposed
  edges with room around them, raised one voxel when needed, and clear paths
  toward the nose and their configured firing directions. Weapons are defined
  by the INI, never by the layout. Ensure the hull is connected.
- Compare every iteration with the design in two ways. Print ASCII top, side and
  front views of the saved model, using the design's orientation and legend, and
  check them against `design.md`. Then render the visual and functional colors
  adjacent at the same angle and scale, plus a top view, and actually look at
  the images to catch flat or disconnected shapes and weak color placement.
- Iterate until the model matches the design and reads well. When a render shows
  that the design itself is weak, revise `design.md` first and then the model, so
  the two never drift apart. If a feature cannot be matched, report the
  discrepancy rather than claiming success. Functional colors identify roles,
  not visual paint; use slices or an explicit role inventory to inspect modules
  hidden inside the hull.
- `tools/ship-designs.py` provides reusable `read_cluster`, `write_cluster`,
  `functional_colors`, `render`, `compose`, `write_png`, `connected` and
  `check_layout` functions. Import it from a small task-specific script and
  render the actual new CSV after saving it, not just an in-memory model. Its
  CLI only offers `convert`, `pack` and `unpack`; use the functions for checks and renders.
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
- Provide the comparison images directly in the response using accessible
  artifact paths, labeling visual and functional views, and link the final
  `design.md`. Identify the model and INI, summarize any mismatch or unverified
  behavior, and distinguish offline previews from in-game screenshots.
