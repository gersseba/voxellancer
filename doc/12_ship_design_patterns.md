# Ship design patterns

Status: **implemented.** Every roster ship is built from a blueprint with a recipe of the part kit. The sections up to
"Constraints" are the original proposal; [Faction shape languages](#faction-shape-languages) describes what was built.

## Problem

All 84 roster hulls are one tapered, extruded box with fins or pods added (see `data/worldobjects/ships/bolt/bolt.png`,
`dreadnought/dreadnought.png`). Only the proportions and a few faction features differ, so a fighter, a freighter and a
battleship read as the same ship at different lengths. Class identity, role and faction are all hard to tell apart.

## What the reference does (Freelancer, Liberty ships)

| Ship | Class | What defines the silhouette |
|---|---|---|
| Patriot | light fighter | Short, blunt barrel body. Large dark canopy filling the front. A fan of 3-4 splayed fins/nacelles at the rear. Length is only ~1.5x the width. |
| Defender | fighter | A compact, panelled fuselage block. Big swept-back delta wings reaching past the tail. A long thin nose spike. Canopy on top, set back from the nose. |
| Enforcer | heavy fighter | The Defender plus a tall dorsal fin, so the front view is a "Y" or a triangle: wings plus fin. |
| Nashorn | gunship / freight | A boxy, panel-covered body. The nose is stepped, with a cut-away underside and twin light or gun housings. The cockpit sits offset on top. Widest at the front, tapering to the engine block. |

### Rules derived from it

1. **Silhouette from a few big parts, not from one hull.** Each ship is a core, a nose, a canopy, a pair or fan of
   wings or fins, and an engine cluster. Every part is recognisable on its own.
2. **Short and chunky for small ships.** Fighters are 1.4-2.0 long to wide, not 2.4-2.6. The wings, not the body,
   carry the span.
3. **Wings and fins decide the type.** A swept delta wing means an interceptor. A tail fan means a light, agile craft.
   A wing plus dorsal fin means a heavy fighter. A body with no wings means a hauler or gunship.
4. **One dominant glass canopy** (dark, large, with frame lines), placed deliberately: front-low for a pilot,
   top-offset for a bigger ship.
5. **Surface detail at two scales**: big panels (inset or raised plates) and small greebles (vents, lights, guns). This
   is what stops a large flat box looking like a box.
6. **Engines are visible and plural**: nacelles or a nozzle fan at the tail, never a flat rear wall.
7. **Asymmetry in the vertical axis only**: top and bottom differ (belly cut-away, dorsal fin). Left and right stay
   mirrored, because thruster and hardpoint logic assumes symmetry.

## Part kit

All parts are parametrised in voxels from the hull's `targetVoxels`, its length `L`, width `W` and height `H`.

| Part | Variants | Parameters |
|---|---|---|
| **Core** | wedge, barrel, slab, spine | L:W ratio, cross-section exponent, taper |
| **Nose** | blunt, spike (lance), stepped (cut-away belly), split (twin prongs) | length share, tip width |
| **Canopy** | front-low, top-offset, bubble, none (drone and ashen) | size, glass colour, frame |
| **Wings** | delta, swept, forward-swept, stub, none | span, root length, sweep, dihedral, thickness |
| **Fin** | dorsal, ventral, twin | height, position |
| **Engine cluster** | nozzle fan (3-5 splayed), twin nacelle, single nozzle, row of nozzles | count, spread, length |
| **Pods** | cannon pods, cargo pods, mining arms, hangar bays | count, side, size |
| **Surface** | panel grid, ribs, plating steps, greebles | density, colour split |

The part choice and the parameters come from three layers, applied in order:

1. **Class recipe**: which parts and what proportions (below).
2. **Faction accent**: a faction preference over variants (below).
3. **Seed**: the hull key chooses among the allowed variants and jitters the parameters, so two ships of one class and
   faction differ, while the output stays deterministic.

## Small ships (derived from the reference)

| Class | Core | Nose | Canopy | Wings/fins | Engines | Mounts sit on |
|---|---|---|---|---|---|---|
| **Fighter** | barrel or short wedge, L:W 1.4-1.8 | blunt, or short spike | front-low, large | tail fan (Patriot) **or** delta wings (Defender) | fan of 3-4 | wing roots, nose sides |
| **Heavy fighter** | slab with a raised dorsal spine, L:W 1.7-2.0 | spike | top-offset | delta wings **plus** dorsal fin (Enforcer) | 2 nacelles plus a centre nozzle | wing leading edges, under the nose |
| **Bomber** | wide slab, belly bay, L:W 1.5-1.8 | blunt, stepped | top-offset, small | stub wings with pods | 2-3 large nozzles | belly bay (rockets), nose twin |
| **Courier** | smooth barrel, L:W 1.8-2.2 | blunt | bubble | tail fan or none | single large nozzle | none or small nose pair |

Targets for a recognisable small ship: the wing span is at least 1.5 times the body width on wing types, the canopy is
at least 20% of the visible side profile, and the rear shows 3 or more separate engine elements.

## Larger ships (extended from the small-ship rules)

The reference's large ship (Nashorn) shows the principle: a **big, panelled block with a stepped nose, so scale comes
from repeated modules** and not from stretching the body. The same part kit applies with larger parts, and the
modules repeat:

| Class | Core | Nose | Canopy | Wings/fins | Engines | Identity |
|---|---|---|---|---|---|---|
| **Freighter** | spine plus 2 or 4 cargo pods on the sides (box modules) | stepped, small bridge block | top-offset, small | none (small stabiliser fins) | row of nozzles | the pods carry the cargo voxels on the outside, as agreed |
| **Miner** | slab with a front cutter | split (twin prongs) or drill | top-offset | 2 mining arms (pods) | 2 nacelles | asymmetric-looking tools, symmetric layout |
| **Gunship** | Nashorn-style box, stepped nose with a cut-away belly | stepped, twin gun housings | top-offset | short stub wings, dorsal turret mounts | twin nacelles | the guns are visible on the hull |
| **Corvette** | slender wedge with a ridge, L:W 2.5-3.0 | spike | top-offset, bridge fin | swept stub wings, ventral fin | 3 nozzles | a scaled-up heavy fighter |
| **Battleship** | stacked tiers: a long keel, a mid deck, a raised bridge tower, side sponsons | stepped prow, armoured | bridge tower windows | broad fin blades or none | wide row of 5+ nozzles | a clear fore, mid and aft block |

Larger-ship rules:
- **Tiering**: the silhouette has at least 3 distinguishable height or width levels (prow, mid deck, tower or engine
  block).
- **Modules repeat**: gun turrets, cargo pods or sponsons come in repeated units whose count scales with the mounts and
  cargo. The size of one module stays close to constant, so a bigger ship has more of them, not bigger ones.
- **Surface detail scales up**: panel size grows with the ship, but the greeble size stays the same, which makes the
  ship look big.
- **Special voxels** (generator, shield, cargo) stay clustered inside the core or the pods, never in wings or fins. Fuel
  and engine slots sit at the tail.

## Faction accents

Superseded by the next section.

## Faction shape languages

Each faction has its own shapes, so its ships can be told apart by silhouette alone. No recipe is shared between factions
(`test/loader/test_ship_designs.py` checks it), except that the Rogues' Scrapper is a stolen Alliance hull. Within a faction the shape also tells the role.

| Faction | Shape | How the role shows | Recipes |
|---|---|---|---|
| Federation | smooth oval through an ivory hoop | fighters: wings and a hoop tail; gunships and up: guns on the hoops; freighter: hoops hold round tanks | `fd_` |
| Alliance | blunt slabs, thick gun wings, big pods | fighters: bent wings; bombers: 2x2 gun pods; cargo: flank pods | `lf_`, `hf_`, ... |
| Union | needles with tall tail fins | warships: glowing sensor domes; cargo: round tanks beside the needle | `un_` |
| Kingdom | broad hulls under overlapping armor plates | fighters: drooping shoulder plates; bombers: siege guns under the shoulders; gunships and up: long gun shields beside the hull; miner: cutting jaws | `kg_` |
| Trade Federation | cab, spine, containers | cargo: 1 to 16 containers; warships: containers that open into gun ports; miner: a gantry crane | `tf_` |
| Bounty Hunters | narrow and tall, blades and keels | see below | `bh_` |
| Rogues | salvage in loot colors, half of it lopsided | oversized cannons everywhere; courier: lashed crates; flagship: two hulls welded together | `rg_` |
| Syndicate | faceted arrowheads, cut-out tail | fighters: bare wings; large: stacked blades and fangs; courier: a slim dagger hiding its hold | `sy_` |
| Ashen | grown: domes and tentacles | see below | `as_` |

The lopsided Rogues (Needle, Cutthroat, Pillager, Cutlass, Warlord) are built one side at a time (`Builder.sides`, `Builder.lopsided`) and hand out guns singly. This is safe in
flight: engine power is summed without a lever arm, so an off-centre engine does not turn the ship.

## Constraints the generator keeps

- Voxel counts stay as now: the special voxel counts come from `tools/ship-targets.ini` (`shield`, `cargo`, `energy`),
  and the total hull voxel target is kept within roughly +/-5%.
- Hardpoints keep a clear line of fire ahead and above. Wings carry hardpoints only on the leading edge or at the
  tips, never behind a body part.
- One connected body. Left-right mirror symmetry, except for the lopsided Rogues. The engine slots at the tail keep their count and direction.
- The model must fit the existing bounds checks and the design checks of `test/loader/test_ship_designs.py`.
- Every run still writes the screenshot next to the model.

## Status and blueprints

Designs are code (`tools/ship-kit.py` for the parts and the Alliance, Bounty Hunter and Ashen recipes,
`tools/ship-recipes.py` for the other factions) and are assigned as data in `tools/ship-blueprints.ini`:

- a section per faction gives the look (`length`, `aspect`, `boxy`, `span`, 1.0 = as designed) and a recipe per
  `Class.variant` key (missing variant: `Class.1`);
- `tools/generate-ships.py` builds a ship from its blueprint and falls back to the generic extruded hull
  (printing a note) when the faction has no entry or the recipe fails a check or cannot carry the mounts;
- `python3 tmp/ship-prototypes.py --faction <key>` previews a faction's roster (renders, functional renders
  with one color per special voxel, sheet, result table) in `tmp/factions/<key>/` without touching `data/`.
  The approved prototype renders are kept in `tmp/ships/`.

Gun rule: a mount is a single voxel, so it must sit where a gun visibly is: at the tip of a 1-voxel barrel under a
wing's front edge (inner barrels longer than outer so each tip stays the widest voxel of its row), or on the
diagonal voxels of a 2x2 pod. Engines sit on the rear face of the hull, never on weapon pods. A recipe's gun slots
have a capacity; more mounts than all slots hold trigger the fallback.

## Bounty Hunters

The vertical design with more variety. The recipes for the archetypes the faction fields (fighters 1-3, heavy fighters 1-3,
bomber 1, gunships 1-2) are generated from `tools/ship-blueprints.ini`; the other recipes stay prototype-only. Prototyped in `tmp/bounty-hunters.py` (renders in `tmp/bounty_hunters/`).
Derived from the reference images: a narrow, tall spine, a swept dorsal blade, a ventral blade or keel, a dark tail barrel
around the engines, forward gun lances or a flat delta wing carrying the guns, and a gondola slung under the hull.

- Small ships: needle (blade, keel, two lances), delta (arrow wing, gondola on a strut), ring (delta tips tied to the gondola by a frame).
- Heavy fighters: hawk (twin blades, keel, broad delta), talon (lances ahead of a deep delta, gondola).
- Bombers: turtle (broad shell, side drums, 2x2 gun pods), turtle 2 adds the outer pods and a gondola.
- Couriers, freighters, miner: ferries with one to two cargo gondolas, haulers with ring frames around the hold, a borer with grapple arms.
- Gunships: lancer, with a delta wing above and below the spine, plus a gondola for the second variant.
- Corvette and battleship: a long spine under a tall sail, wing tiers, a keel and a hanging gondola.

## Ashen

The Ashen are grown, not built. Their ships are swimmers: a **bell** (mantle) at the front and **trailing tentacles**
behind, so the nose is a dome and the tail is a fringe of limbs instead of an engine block. There are no straight
panels, no canopy, no wings, and no mirror-symmetric "airframe" look; the silhouette reads as jellyfish (small, mid)
or octopus (large). The engines sit in the tentacle roots, so thrusters stay at the tail as the generator requires.

Shared rules:
- **Bell:** a hollow-looking dome made of a rounded hull shell (radius from the voxel target), flattened on the underside.
  Radially symmetric around the z axis, so it satisfies the left-right mirror rule for free.
- **Tentacles:** 1-voxel-wide curved chains that start at the bell rim and run back along z, with a slow sinusoidal sway
  in x/y that grows toward the tip. Count and length scale with class; every chain stays connected to the rim.
- **Guns:** flush with the dome (the prototype section below), never prongs ahead of the hull. Guns sit on the bell's
  widest edge, three voxels apart, so the "clear ray ahead" rule holds.
- **Special voxels:** energy and shield form a glowing core inside the bell's upper half (exposed through the rim, as the
  reference ships do), cargo sits in gill-like pouches along the bell's lower flanks.
- **Palette:** ash grey shell, ember orange vents and tentacle tips, a pale core glow; no two ships share the same
  tip-colour pattern.

Per archetype (only the ones the faction fields):

| Hull | Archetype | Look | Role |
|------|-----------|------|------|
| drone | Fighter 1 | a small bell with 4 short tentacles, guns on the flanks | fodder swarm |
| swarmer | Fighter 2 | a flatter, wider bell, 6 tentacles of mixed length | fast flanker |
| spiker | HeavyFighter 1 | a tall bell with dorsal spines, long side tentacles | assault |
| spore | Bomber 1 | a bloated bell with hanging spore sacs below (the guns), short fringe | siege / corruption |
| brood | Gunship 1 | a double bell (a small one fused on top) with two tentacle clusters | escort / spawner |
| hive | Corvette 1 | an octopus: a broad mantle, 8 arms trailing back, guns on the flanks | colony guard |
| leviathan | Battleship 1 | an octopus with a ridged mantle crown, 8 thick arms with secondary branches, guns along the flanks | boss |

Prototype: `python3 tmp/ashen.py` renders the seven hulls (iso, top and functional views, sheet, result table) into
`tmp/ashen/`; every hull passes the layout checks and hits its voxel target. Differences from the concept above:
- No prongs ahead of the hull: the guns are flush with the dome (surface voxels on its widest edge, three voxels apart,
  front to back) and the nose gun is the nose voxel itself. The spiker's crown became dorsal spines.
- Each hull has its own mix of alien details: pits carved into the dome, thin side fins, a dorsal fin, short side arms
  that sweep out and back, hanging sacs (spore), a fused second bell (brood).
- The arms that end at the tail on the y=0 plane (the trunk and the side arms) carry the thrusters.
- The faction hull colour is now the paler `7A706A` (was `3A3330`, which vanishes on the dark background).
- The seven recipes (`as_*`) live in `tools/ship-kit.py`, are assigned in `tools/ship-blueprints.ini` and the real ships are
  generated from them. The arms read as 1-voxel chains from the game camera on the fighters; they look best on the larger hulls.
