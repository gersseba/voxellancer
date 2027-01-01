# Holographic faction emblems: concept

Concept only; nothing here is implemented yet. The flat 64x64 emblems it builds on are in
[`data/ui/emblems`](../data/ui/emblems/README.md) and already on the campaign map.

![Mock-up: three finished holograms and one that is still building up](19_faction_emblem_hologram.png)

*Software mock-up from the real emblem pixels, not a game screenshot. The Kingdom's emblem on the right is
partly built up.*

## Idea

A projector throws the owner's emblem into space as a slowly turning relief of glowing voxels. It tells the
player whose base this is before any text can be read, and it changes when the base changes hands.

## Where it appears

| Place | Size | Purpose | Priority |
|---|---|---|---|
| Fleet contact screen on the map | replaces the flat emblem in the panel | first test of the look, no world objects needed | 1 |
| Station header or bar, faction page | about a fifth of the screen height | the recruiter's faction on show | 2 |
| Above a base in a fight | about one base length wide | a landmark to fly by, and an ownership sign | 3 |
| Campaign map | none | the flat emblem stays: a relief seen from straight above is only its flat picture, and the map is crowded | - |

## From pixels to voxels

The emblem PNG is the only source, so the hologram can never differ from the flat emblem.

- **One pixel, one voxel.** The near-black edge between the parts is left out, because a hologram is light and cannot
  show black. The parts then float free of each other. That leaves 976 (Alliance) to 1,902 (Rogues) voxels.
- **Relief from color.** Hull color sits at depth 0, secondary at 2 and accent at 4; a lightened color takes the depth
  of the faction color closest to it. The Federation's star then stands in front of its hoop without a hand-made
  height map.
- **Dark colors are lifted.** Anything darker than about half brightness is scaled up in its own hue. Otherwise
  the black hulls of the Syndicate and the Bounty Hunters would vanish.
- **Two sizes.** 64x64 close up; 32x32 for fights and far away, with roughly a quarter of the voxels.
- **Never edge on.** On screens the emblem swings 35 degrees to either side instead of turning all the way. In a
  fight it turns about its vertical axis to keep facing the player, so it is never seen from the side or mirrored.

## Look

| Effect | Rule |
|---|---|
| Glow | voxels are emissive (about 0.6), so the existing bloom pass lights them |
| Tint | 12% towards cyan, enough to read as light and little enough to keep the faction color |
| Scan lines | every fourth row at 60% brightness, drifting up one row every 0.3 s |
| Transparency | the existing screen-door `fade` at about 0.85; the deferred buffers cannot blend, and the dither suits a hologram |
| Projector | a small dark plate with a faint cone of light; the cone is drawn last and only where blending is possible |

## States

| State | Looks like |
|---|---|
| Switched on | rows build up from the plate in 0.8 s behind a white, ragged edge |
| Idle | slow swing, drifting scan lines |
| Base under attack | rows jump sideways by 1-2 voxels for 0.1 s, at most once a second |
| Base captured | the old emblem falls as sparks in its own colors, 0.5 s of dark, then the new one builds up |
| Projector destroyed or no power | the emblem drops out and does not return |

With reduced motion the emblem stands still and states change by a fade. No state flickers faster than three times
a second.

## Technique

1. `EmblemModel` (no GL, testable) reads an emblem's pixels and returns cells with position and color.
2. First step on screens: give the cells to `ShipPreview`, which already draws loose cells with the world's voxel
   renderer, orientation and lighting. It needs an emissive option, since its cells have none today.
3. Scan lines and build-up go into the voxel cluster shader behind one `hologram` uniform (0 = off), so
   the emblem is uploaded once and animation costs no new voxels.
4. In fights the emblem is client-side decoration, not a world object: no collision, no hit points, nothing for the
   server to simulate or send. The client already knows the owner.

Budget: at most one 64x64 emblem on a screen, or three 32x32 emblems in a fight. Measure on the slowest supported
machine and in the browser build before raising either number.

## Open questions

- Should the emblem in a fight be purely decoration, or may players shoot the projector to switch it off?
- Should a player's own base show a cyan placeholder, or is this the reason to let players choose an emblem?

## To do

- [ ] Agree the look from the mock-up.
- [ ] `EmblemModel` with tests: voxel count, depth per color, no outline voxels.
- [ ] Emissive cells in `ShipPreview`; show the emblem on the fleet contact screen.
- [ ] `hologram` uniform: scan lines and build-up; screenshots of all nine.
- [ ] 32x32 version above bases in fights, with the capture and attack states; measure frame time.
