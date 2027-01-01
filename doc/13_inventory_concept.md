# Inventory, trade and armoury concept

One station UI serves campaign bases and the F3 virtual base (unlimited funds,
everything on the shelf; only Weapons and Equipment are listed there).

## Cargo space

Cargo is counted in fiftieths (`ConquestSession::CargoScale = 50`); a hold has
whole spaces.

| Item | Space |
|---|---|
| Commodity unit | 1 |
| Captured pilot | 1 (`CaptiveSpace`) |
| Gun, launcher | 1/10 |
| Rocket, reactor / shield / thruster part, mod | 1/50 |

Shield, reactor and thruster parts are one voxel each; stacks of the same kind and
tier merge.

## Rockets

A launcher holds 50 spaces (`rockets::LauncherCapacity`). Rocket sizes are 1
(barrage) to 5 (torpedo); the bay is full when the sizes of the loaded rockets
add up to 50. Rockets are loaded from the hold in the armoury and unloaded back.

## Trade screen

Vendor wares left, own hold right. Filters (Commodities, Weapons, Rockets /
Equipment, Pilots) apply to both sides. Clicking moves one unit into a pending
trade (right click ten); the bottom bar shows buying, selling, balance and the
hold after the trade. Confirm sells first and then buys, so freed space can be
reused. Pilots can only be sold (ransomed).

## Armoury

The ship is drawn as faint voxels; shield (blue), energy (yellow) and thruster
(orange) voxels are drawn brighter, mounts are numbered.

- **Mount:** lists guns and mods from the hold that fit; click to fit, Remove fit
  returns the gun.
- **Shield / energy / thrusters:** lists the parts in the hold. Each has a slider
  from 0 to the voxel count and an Assign button. Upgrading replaces the weakest
  voxels, downgrading the strongest; replaced parts return to the hold, so tiers
  can be mixed. The hull's tier cap still applies.
- **Rockets:** fit a launcher, then load rockets with a slider within the free bay.

The part mixes are stored per ship and saved and replicated with it (the save
format changed).

## Screenshots

`tools/conquest-ui-test.sh test/ui-scripts/conquest-inventory.txt` writes the
trade and armoury frames to `/tmp/vlshots`.

## Fleet crew

- The player is a captain (`CrewMember` seed 0): no wage, no cargo space, cannot be dismissed. The ship that holds the player is the player-controlled ship and is rotated to the front of the fleet.
- Crew not on a ship wait in the fleet cargo and take one space each. A hire needs an open place for the role on any ship or a free cargo space; otherwise it fails before paying.
- Every crew voxel is a station of its own, assigned like a gun mount. Who was at a destroyed station is dead or injured; the injured recover in the hold for five minutes of real time and return to the station kept for them once it is repaired, see [who sits where](18_combat_ai_concept.md#who-sits-where).
- Armoury: a crew voxel (green when manned, orange when empty) or the CREW button opens that station: all stations of the ship with their people, UNASSIGN for the one chosen, and everybody in the hold (including YOU) who can serve there with ASSIGN. Assigning to a manned station swaps the two. Injured people show the time they still need. Unassigning needs cargo space (except for the player).
- Shipyard: ships for sale on the left, the fleet with its crew status on the right. Bought ships come without crew; a sold ship's crew goes to the hold (the sale is refused if the hold would overflow).
- `undockProblem()` blocks undocking until the player is aboard a ship; the UI greys out UNDOCK and the message line says so. Every ship with a captain leaves, whatever other stations are empty; ships without one stay in the hangar. The virtual base (F3) is exempt.
- Commands `AssignCrew` (ship, person in the hold, station) and `UnassignCrew` carry the actions over the wire.
