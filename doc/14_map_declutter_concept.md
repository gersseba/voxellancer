# Campaign map: decluttering concept

Concept only; nothing here is implemented yet.

## What the map looks like today

Measured from `data/campaign/universe.txt`, `conquestsessionview.cpp`, `conquestworld.cpp` and `conquestmapspace.h`:

| Fact | Value | Consequence |
|---|---|---|
| Nodes | 8 planets, 5 moons, 45 bases, 12 biomes, 6 wrecks, 1 belt | ~77 things share one system |
| Planet orbits (map units) | 0.7, 1.3, 2.0, 2.8, 3.7, 4.7, 5.8, 7.0 | Inner planets are only 0.6-0.8 apart |
| Planet radius | 0.05-0.30 (default 0.13); sun 0.16 | Bodies are as big as the gaps between them |
| Stations per planet | 4-5, on rings 0.2-0.68 out | 5 stations within one planet's neighbourhood |
| Ring spacing within one planet | often 0.04-0.06 | At the station zoom of 2.4 (1 unit = 0.31 x zoom screen heights) that is 0.03-0.045 screen heights, about one marker width |
| Start zoom / station zoom / min zoom | 3.5 / 2.4 / 0.26 | The map opens on the sun, a planet and a pile of stations at once |
| Screenshot at start | sun, Haven, two stations and a yard overlap with fleet counters ("x9", "YOU") | Nothing has a clear owner on screen |

Root causes:

1. **Body size and distance are out of proportion.** Planets and the sun are drawn at a size that fills a third of the screen at the opening zoom, while stations are tiny icons packed inside the same few hundred pixels.
2. **Everything is shown at every distance.** Below the station zoom stations vanish, above it all 45 appear at once; there is nothing in between.
3. **Stations cluster by design.** Each planet owns 4-5 bases on nearly identical rings, so their markers, labels and fleet counters overlap.
4. **Overlays compete.** Orbit lines, biome clouds, fleet labels, destination marks and station names all draw in the same layer with the same weight.

## Goals

- At the opening view the player sees *their* surroundings clearly: own fleet, nearest station(s), the planet they orbit.
- Planets read as places in a large, empty system; the gaps between them are travel.
- Every station can be told apart and clicked without zooming to a pixel-exact level.
- Zooming is a smooth reveal: system, then planet neighbourhoods, then stations.

## Proposal

### 1. Spacing (data)

- Widen the system: scale planet orbits so inner gaps are at least 3x the larger planet radius, e.g. 1.2, 2.6, 4.2, 6.0, 8.0, 10.2, 12.6, 15.0 (about 2x today; this honours the earlier request for a much larger system).
- Keep planet radii but cap them at 0.2 (JOVEN 0.3 becomes 0.2 and stays the largest); shrink the sun's draw radius from 0.16 to 0.12.
- Re-space planet stations on a minimum ring step of 0.12 and a minimum 0.15 gap from the planet surface; stagger the phases so no two stations of one planet start within 60 degrees of each other.
- Biome extents and belts follow the new orbits; moons keep a fixed ring and no more than two stations each.
- Add a loader check (test) that fails when two bases of one parent are closer than a minimum, so future data cannot re-cluster.

### 2. Level of detail (rendering)

Three tiers by zoom, each with its own hysteresis:

| Tier | Zoom | Shown |
|---|---|---|
| System | below 0.8 | sun, planets as dots with name labels, orbit lines, biome clouds, faction territory tint; no stations or fleets below the "large" class |
| Neighbourhood | 0.8-2.4 | one **cluster marker** per planet (station count + owner colour), the player's fleet, large fleets |
| Station | above 2.4 | individual stations, moons, all detected fleets |

Cluster markers expand on hover or on click-to-zoom (the map eases to the planet). Station labels are shown only for the selected node, the hovered node and stations the player has visited.

### 3. Markers and labels

- Fixed-pixel markers per node kind with a clear shape per base type (hub, yard, military, mining, habitat, alien) and the faction colour as outline, instead of one generic icon.
- Greedy label placement: labels sorted by importance (own fleet, selected, planets, yards, rest); a label that overlaps a placed one is dropped or shifted to another side.
- Fleet counters merge when several fleets are within a marker's width ("x9" becomes one group badge) and expand on hover.
- Orbit lines fade by zoom: strong for the planet the player is near, faint elsewhere; biome clouds are tinted fills without outlines until hovered.
- Reduce the opening view: start zoom 3.5 to about 1.6 centred on the player's fleet, with the sun off screen at Haven's new distance.

### 4. Navigation aids

- A minimap or "system strip" in a corner listing the 8 planets; click to jump the camera.
- Keys: `[` and `]` cycle planets, `C` centres on the own fleet (already exists).
- Search-as-you-type on station names in the map menu to centre a base.

## Build order

1. Data respace plus the minimum-gap loader test (`universe.txt`, `test/campaign`).
2. Map-space scale constants: planet and sun draw sizes and `StartZoom`, then screenshots of the opening view.
3. LOD tiers and cluster markers in `conquestmapview.cpp` / `conquestmap.cpp`.
4. Label placement and fleet-group badges.
5. Orbit/biome emphasis rules and the planet jump strip.
6. Screenshot review at three zooms (script `test/ui-scripts/conquest-map.txt`), update `doc/1_howto.md` and `doc/8_ui_elements.md`.

## To dos

- [ ] Respace planet orbits and station rings; cap body radii; shrink the sun.
- [ ] Add the minimum-spacing test for bases of one parent and between planets.
- [ ] Check travel times (fleet speed, jobs, AI patrol ranges, economy distances) after widening; retune where trips become tedious.
- [ ] Introduce the three LOD tiers and cluster markers.
- [ ] Per-type base markers with faction outline.
- [ ] Label collision handling and fleet badge grouping.
- [ ] Orbit line and biome emphasis by zoom and proximity.
- [ ] Opening view: lower start zoom, centre on the own fleet.
- [ ] Planet jump strip and cycle keys.
- [ ] Map screenshot script and docs.

## Open questions

- Should widening the system stretch fleet speeds so crossing time stays the same, or is a longer trip to the outer planets the point?
- Do hidden or secret bases keep their reveal radius when the distances grow?
