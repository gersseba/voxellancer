# Equipment icon concept

Concept only; no art is produced yet. One icon per gun, rocket, reactor, shield and thruster
variant for the armoury, trade lists and loadout screens.

## Rules

- 32x32 pixel art, readable at 16x16, one silhouette, max 4 colours plus a 1 px dark outline, transparent background.
- The motif shows what the item *does* in flight or on impact (a bolt, a burst, a spread); it never shows the launcher.
- Tier (Mk) and mods are not drawn into the art: the list adds a Mk badge in the corner, so one icon serves all tiers.
- Slot colour for the frame and badge, independent of the motif colour (not by colour alone, the motif shape differs too):
  guns red, rockets orange, reactors yellow, shields cyan, thrusters green.

## Guns

| Item | Characteristic | Icon motif | Palette |
|---|---|---|---|
| Pulse Repeater I | cheap, steady single bolts | one short, fat red bolt with a bright core, angled up-right | red, white core |
| Pulse Repeater | faster, better pulse | two short red bolts in a row, trailing sparks | red, orange, white |
| Barrage Chaingun | very fast, many small rounds | a dotted stream of 5 small yellow tracers, tapering | yellow, grey |
| Scatter Cannon | close-range spread | fan of 5 short pellets spreading from one point | orange, grey |
| Heavy Autocannon | slow, heavy shells | one big round shell with a smoke tail | grey, amber |
| Railgun | long range, slow reload, piercing | long thin bright line with a small arrowhead tip and ripple rings | light blue, white |
| Arc Disruptor | shield-breaker, electric | jagged lightning zig-zag between two nodes | violet, white |
| Plasma Mortar | slow, area explosion | a green plasma orb above a starburst explosion | green, lime, white |

## Rockets

| Item | Characteristic | Icon motif | Palette |
|---|---|---|---|
| Dart | cheap, unguided, light | slim rocket pointing up-right, small flame | grey, orange |
| Barrage Rocket | tiny, 1 space, spammed | three mini rockets in parallel | grey, yellow |
| Stinger | fast, short turn cone | rocket with fins and a short straight dashed path | grey, red |
| Seeker | homing | rocket on a curved dotted path toward a small crosshair | grey, cyan |
| Hydra | multi-warhead, big blast | one rocket splitting into three small heads | grey, orange, red |
| Torpedo | huge warhead, slow | fat torpedo with a large explosion ring behind the nose | dark grey, red, yellow |

## Reactors, shields, thrusters

Hard to show a stat, so one shared design per slot, tinted per variant, with a small variant mark.

| Slot | Shared design | Variants (colour + mark) |
|---|---|---|
| Reactor | hexagonal core with a lightning bolt | STANDARD yellow, no mark; RESERVE blue with a big cell bar (capacity); OVERCLOCKED red with flame ticks (regeneration) |
| Shield | rounded shield outline with a glowing rim | THIN SHIELD I cyan thin rim; THIN SHIELD II cyan double rim; BULWARK blue thick plated rim (big, slow recharge); FLUX violet with a small spark (fast regen) |
| Thruster | rear view of a nozzle with an exhaust flame | BALANCED green medium flame; DRIVE orange long flame (speed); AGILE teal two small side jets (turning) |

## Mods

Mods get a shared small "chip" icon in the slot colour of the item they fit, with a plain symbol (+, clock, skull for the risky ones); they are not part of the first pass.

## Delivery

1. Generate the 32x32 set with the pixel-art tools in one consistent style, review a contact sheet first.
2. Store as PNGs in `data/textures/icons/<slot>/<key>.png`, load once into an atlas.
3. Draw them in the armoury stock list, trade rows, mount detail and hangar slots; fall back to the slot icon when an item has none.
4. Add a UI script screenshot of the armoury for review.

## To do

- [ ] Agree the concept (this table).
- [ ] Generate and review the 23 icons (8 guns, 6 rockets, 3 + 4 + 3 variants).
- [ ] Atlas loader and an `Icon` widget in the station UI.
- [ ] Place icons in the armoury, trade and hangar lists; add a screenshot script.
- [ ] Later: mod chips.

## Delivered

The 24 icons are generated and packed into `data/ui/icons/equipment.dds` (see the README there). The station UI
draws them in the trade lists and in the armoury gun, rocket and part lists.
