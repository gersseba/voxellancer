---
type: workflow
title: Reference-driven ship creation
description: Describes the ship-creation skill from an externally supplied style and role through PixelLab reference approval, iterative modeling and VXL/INI delivery.
tags: [ships, authoring, pixellab, voxel, workflow, skills]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
---

# Reference-driven ship creation

The repository's
[`ship-creation` skill](../../.github/skills/ship-creation/SKILL.md) defines the
agent workflow. Inputs are a visual style defined elsewhere and a ship brief
such as "light fighter." Outputs are an original reference image, an iterated
3D model, side-by-side visual/functional comparisons and a usable INI.
This is an authoring procedure, not an automatic image-to-voxel converter.

## Brief and reference

Resolve the style source, role, scale and loadout constraints first. Existing
ships may inform comparable capabilities, not supply copied geometry. Choose a
unique name and keep the result additive unless replacement or scenario
integration was requested.

Discover the available PixelLab tool and cost. State the intended output and
cost, including a possible second generation, and obtain approval before
non-trivial generation. The skill permits one regeneration without another
approval only within that approved spend. Additional attempts or spend require
approval. No generation is needed merely to read or update this documentation.

Request one isolated original ship with a readable silhouette and a consistent
camera. Inspect the returned image against the brief before modeling it.
Save the chosen image and record tool, job ID, source URL, request parameters
and design inputs. Service failure must be reported rather than substituting
an image while claiming it came from PixelLab.

## Ship artifact contract

```text
data/worldobjects/ships/<name>/
  <name>.ini
  <name>.vxl
  reference.png
  generation.json
```

The generated roster assets illustrate this contract, for example
`ships/atlas/generation.json`. The runtime uses the INI and model, while the
reference and generation record preserve design provenance. Naming and paths
must agree; the INI references its model relatively. See
[content authoring](content-authoring.md) for loading and equipment defaults.

Author typed CSV or use `write_cluster`, then store the compact VXL. Type/group
and paint are independent. Each voxel has one role; mounts remain generic,
with weapon identities and default loadout only in the INI.

## Model, render, compare, repeat

Reconstruct proportions, silhouette, thickness, large structures and color
placement. A top silhouette alone does not establish a good 3D match. Keep
shield/energy generators central, shield generators usually clustered, engines
at plausible exhaust positions and mounts exposed with a clear nose/default
firing path. Raise obstructed mounts by a voxel and provide surrounding space.

Save and reload the actual model for every review. Render the visual and
functional mappings adjacent, using the same camera and scale, with the
reference alongside. Inspect another angle or top view; use slices or an
inventory to inspect hidden modules. Iterate geometry and paint until the
important visual features agree; state any remaining discrepancy explicitly.

`tools/ship-designs.py` uses only Python's standard library. Its CLI offers
`convert`, `pack`, and `unpack`, not arbitrary render/check commands. Import
the module with `importlib.util` in a task-specific script and reuse:

| Helper | Use |
|---|---|
| `read_cluster(path, True)` | Load dimensions, role-coded cells and visual colors from CSV/VXL |
| `write_cluster(path, dimensions, voxels, visuals)` | Save typed cells, selecting encoding by extension |
| `functional_colors(voxels)` | One configured color per role, ignoring paint |
| `render`, `compose`, `write_png` | Offline orthographic previews and adjacent panels |
| `connected`, `check_layout`, `weapon_directions` | Connectivity, layout checks and new-INI mount directions |

`render` consumes display-color dictionaries: pass visual colors for the visual
panel and `functional_colors(voxels)` for the functional panel, not the internal
legacy role codes as RGB. Use a common zoom to preserve identical panel scale.

`check_layout` checks exposed mounts, unobstructed nose/default rays, mount
spacing of at least three voxel units and central generator placement. Its
minimum-depth special case is only for Kestrel/Mistral, so new fighters need an
independent thickness review. `connected` uses six-neighbor connectivity;
it must be called separately. These checks do not prove reference resemblance,
INI validity or all hidden-module constraints.

## INI, validation and review

Create the INI with required general fields and every used hardpoint/engine
group, valid equipment references and appropriate aim directions. Equip a
shield and provide generator voxels. Verify the default equipment against the
builder rather than assuming textual mountable ordering. Choose faction,
archetype and handling deliberately; campaign roster registration is separate.

Reload and compare cell count, bounds, roles, groups and visuals; validate the
INI through the current builder and run focused checks and the repository
harness. The existing Python tests cover color separation and typed round
trips, but do not automatically validate every newly authored ship.

The graphical `voxellancer-shipviewer` scans named ship folders, filters
factions, rotates/zooms the model and toggles functional colors (Tab/F) or top
view (V); R resets. It is an interactive viewer, not a headless render command.
Ask before launching focus-taking game windows and follow the screenshot skill
when actual game frames are needed.

Deliver the reference and labeled comparison images directly through accessible
artifact links, plus INI/model paths. Offline previews are not game screenshots,
and saving a new ship does not itself put it in a scenario.
See [build/test](../development/build-and-test.md) and
[shield/damage invariants](../concepts/voxel-ships-and-damage.md).
