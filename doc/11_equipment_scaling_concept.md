# Equipment scaling concept

Status: implemented. The curves live in `src/equipment/gear.*` (`Curves`, values
in `data/campaign/equipment.ini`), the 84 hulls with their tier ranges in
`data/campaign/roster.txt` and each ship's `conquest.ini`, and the ship models are generated from the roster and
`data/campaign/factions.ini` by `tools/generate-ships.py`. The hull "grade" refit
path is gone: every hull has a fixed tier cap per gear family instead.

## 1. Principle: free mounting, energy is the limit

Any weapon family can be mounted on any hardpoint of any ship. There are no
mount sizes. The only limits are:

* **Energy:** every shot drains the ship's weapon energy, so a ship can only fire
  as many (and as strong) guns as its reactor sustains.
* **Rocket cost:** rockets consume ammunition/credits, not energy.
* **Tier cap:** each hull has a cap per equipment family (section 5).

A ship's power comes from three levers: **mount count and hull voxels** (more
guns, more energy and shield capacity), **tier** (stronger items) and the
**reactor** that pays for both. Counts and hull base values carry the superlinear
class scaling; tier is a modest, expensive refinement (Mk VI is about 3.7x
damage of Mk I, while a battleship has about 7x the mounts of a light fighter
and about 13x its energy).

## 2. One tier ladder, defined as functions

Six tiers, **Mk I-VI**. Data files only hold the base (Mk I) value of each item;
every other tier is computed by a function of `n = tier - 1`:

| Quantity | Function | Mk I | II | III | IV | V | VI |
|---|---|---|---|---|---|---|---|
| Gun damage | `base * 1.30^n` | 1.00 | 1.30 | 1.69 | 2.20 | 2.86 | 3.71 |
| Gun energy per shot | `base * 1.22^n` | 1.00 | 1.22 | 1.49 | 1.82 | 2.22 | 2.70 |
| Damage per energy | ratio of the two | 1.00 | 1.07 | 1.14 | 1.21 | 1.29 | 1.38 |
| Rocket damage | `base * 1.25^n` | 1.00 | 1.25 | 1.56 | 1.95 | 2.44 | 3.05 |
| Rocket range | `base * 1.03^n` | 1.00 | 1.03 | 1.06 | 1.09 | 1.13 | 1.16 |
| Rocket homing | `base * 1.04^n` | 1.00 | 1.04 | 1.08 | 1.12 | 1.17 | 1.22 |
| Rocket cost | `base * 1.35^n` | 1.00 | 1.35 | 1.82 | 2.46 | 3.32 | 4.48 |
| Shield / reactor capacity and regen | `base * 1.25^n` | 1.00 | 1.25 | 1.56 | 1.95 | 2.44 | 3.05 |
| Item price | `base * 2^n` | 1 | 2 | 4 | 8 | 16 | 32 |

* Gun damage rises slightly faster than energy, so a higher tier is a little more
  efficient but mostly raises output *and* power demand: it needs a reactor that
  can feed it.
* Rocket cost rises faster than rocket damage, so top-tier rockets are powerful
  but poor value per shot.
* **Availability:** shops sell Mk I-IV (`MaxSoldMk`). Mk V comes from corvette and
  battleship wrecks, from destroying a wanted fleet (one gun as a trophy) and from
  well supplied military bases for customers with a standing of 50 or more
  (`ArsenalStanding`). Mk VI only drops from battleships.
* **Mods need a tier** (`gear::modMinMk`): none at Mk I-II, common and uncommon ones
  from Mk III, rare ones (Redline, Gambler's Core) from Mk V. Tiers bring no other
  bonus than their curves. Gear that is replaced by a lower tier gives its mod back.
* **Mod slots are bought:** every gun and the rocket launcher have room for exactly one
  mod, but the slot costs half the price of the part at its Mk (`modSlotPrice`), so
  modding gets dearer with the tier while the mods keep their flat prices. The slot
  stays with the part when it is removed or sold. Shields and reactors need no slot.
* **Same item, many tiers:** "Pulse Laser Mk III" is the Pulse Laser family at
  tier 3. `pulselasermk2` (Pulse Repeater) and `thinshieldmk2` (Balanced Shield) remain
  separate families of their own, each with its own six tiers.

### How a tier looks

A tier shows on the equipment, never on the hull, whose shape and colours tell the
faction. Colour keeps telling the kind of weapon; the tier is its size and light
(`gear::tierSize`, +8% per Mk, and `gear::tierGlow`, +16% per Mk): gun mounts and nozzles
glow brighter, shots, trails, muzzle flashes and impacts are larger, shield hits flash
stronger, and thrusters from Mk II on show a plume that grows with the Mk. From Mk V
(`gear::AccentMk`) on they also beat: a ring around the shots, the rim of the shield and
the plume. This is presentation only; the collision size of a shot does not change.

## 3. Equipment families

### Weapons
* A family is defined by its Mk I base damage, energy per shot, cooldown and
  character; tiers come from the functions above.
* Families keep their identity at every tier and cost accordingly: Pulse Laser
  (balanced), Barrage (sustained, cheap), Scatter (burst), Disruptor (shield
  stripper), Mortar (splash), Autocannon (kinetic), Railgun (long range, very high
  base energy). Heavy families are simply expensive in energy, so small ships
  can mount them but cannot sustain them.
* Rockets and bombs use the rocket curves; launcher rules otherwise stay.

### Mods that change behaviour
Values are in `gear.h`; each effect is a ratio of what the gun or rocket does, so it
follows the Mk.

| Gun mod | Effect | Price paid |
|---|---|---|
| Field Shunt | without the energy for a shot, the shield pays 1.5 points per energy | can break the own shield |
| Long Burn | damage 0.6x at the muzzle to 1.5x at maximum range | weak up close |
| Flash Burn | the reverse: 1.5x to 0.6x | weak at range |
| Painter | marks every voxel it hits for 6 s; any gun with this mod (allies too) deals 1.5x to marked voxels | 0.8x to unmarked ones |
| Corrosive | hit voxels take another 60% of the damage over 4 s, past a recovered shield | half shield damage |

| Launcher mod | Effect | Price paid |
|---|---|---|
| Burrow Fuse | the blast starts up to 4 voxels inside the hull | shields stop it and lose nothing |
| Ion Warhead | a hull hit drains `2 * sqrt(warhead damage)` weapon energy | no hull damage |
| Drive Scrambler | a hull hit cuts the engines for 0.3-3 s, shorter on big hulls | no hull damage, 6 s immunity |
| Gun / Reactor / Shield / Drive Seeker | homing rockets steer for the nearest such voxel | 25% less damage |

Marks and corrosion live in `VoxelAfflictions`. Corrosion is no new hit: it does not
hold up a broken shield. Warheads that hit a shield take a fifth of it as usual.

### Shields
Capacity and regeneration `base * 1.25^n` from the hull's base shield. Recharge
delay is a family trait (Flux fast/low, Bulwark slow/high), not a tier trait.
A ship's shield **base** scales with its hull (class), tier is the multiplier.

### Reactors (energy capacity and recharge)
Capacity and regeneration `base * 1.25^n` from the hull's base energy. Reactors of
more than `bulkFrom` voxels recharge slower per voxel, by
`(bulkFrom / voxels)^bulkLoss` (`data/equipment/energy.ini`), so large ships drain. Weapon
draw grows `1.22^n` per weapon tier, so matching reactor tier to weapon tier
keeps a ship sustained; a mismatch means burst-then-starve. This is the main lever for role
differences (see 5).

### Thrusters
Design-time only, baked into the ship definition (not a shop item). Per tier:
speed +5%, turn rate +6%, boost energy x1.0. Caps small: Mk VI is +25% speed and
+30% turn, far below what hull class already changes. Heavy hulls can never
out-turn a light fighter by buying tiers.

## 4. Hull base values (what tiers multiply)

Hull class sets the base; hull *variants* differ in voxels, mounts, base values
and tier caps. Draft base values at Mk I (target ratios, tuned later):

| Class | Mounts | Energy | Shield | Price |
|---|---|---|---|---|
| Light fighter | 3–4 | 300–400 | 200–300 | 1x |
| Heavy fighter | 5–6 | 600–900 | 400–700 | 3x |
| Bomber | 3–4 + rocket launcher | 600–900 | 400–700 | 3x |
| Cargo ship | 1–2 | 300–500 | 200–400 | 1.5x |
| Freighter | 3–4 | 900–1500 | 800–1500 | 5x |
| Gunship | 6–8 | 1500–2200 | 1200–2000 | 12x |
| Corvette | 10 | 2500 | 2200 | 30x |
| Battleship | 20 | 5000 | 4000 | 100x |

Speed and turn fall with class (superlinear, a battleship is ~40% of fighter
speed and ~15% turn).

### Buying a ship, and how many to lead

A new ship costs its hull plus the gear it comes with (`newShipPrice`), so selling its
parts never pays. Credits alone do not buy a large fleet: every ship takes command
(`shipPower`: light fighter 1, heavy fighter and bomber 2.3, gunship 4, corvette 8,
battleship 25, 25% more per variant step), and renown sets how much command the player has
(`CommandRanks` in `conquesteconomy.h`):

| Renown | 0 | 15 | 50 | 130 | 300 | 650 |
|---|---|---|---|---|---|---|
| Command | 6 | 10 | 16 | 28 | 45 | 70 |

Renown comes from the rating of destroyed ships (as if newly built), jobs (hauling 2,
fighting and escorts 5) and taken bases (15). It is never lost.

### Where the strong ships are

The world does not scale with the player; the place decides. Roaming patrols stay small.
Military bases, pirate yards and hives are guarded by home fleets of budget 30, and planets of
factions that build battleships by ones of budget 45 (`CapitalFleetBudget`). They hold a
battleship, never leave their base and are rebuilt for at most `HomeFleetCost`.

## 5. Tier caps define role

Every hull lists, per family, a **stock tier** (what it ships with) and a **cap**
(the best it may mount). Caps are limited by a per-class **tier budget**: the sum
of weapon + shield + reactor + thruster caps is about equal inside a class, and
grows with class (fighters ~10 of a max 24, battleships ~18). Role = how that
budget is split:

| Role | Weapon | Shield | Reactor | Thruster |
|---|---|---|---|---|
| Interceptor / dogfighter | 3 | 2 | 2 | 4 |
| Assault / bomber | 4 | 3 | 3 | 2 |
| Tank / escort | 3 | 5 | 4 | 1 |
| Sniper / artillery | 5 | 2 | 4 | 1 |
| Trader / cargo | 2 | 3 | 3 | 3 |

Factions bias the split, so a faction's hulls differ from other factions' hulls of
the same class at similar overall power:

* **Federation:** balanced, no weak spot.
* **Alliance:** weapons and reactors high, shields low (rugged brawlers).
* **Union:** reactor and shields high, weapons low (sensors/energy).
* **Kingdom:** shields and hull high, thrusters low (heavy armour).
* **Trade Federation:** shields and thrusters, weapons minimal; strongest cargo.
* **Bounty Hunters:** weapons and thrusters high, shields low (vertical hulls).
* **Rogues:** weapon-heavy, low shields, mixed tiers (patchwork).
* **Syndicate:** reactors and shields, mid weapons (stealth/EW later).
* **Ashen:** different rules: higher base energy, tier caps up to VI, no
  purchasable gear (cannot be bought, only dropped).

## 6. Resulting power check

Weapon output index = mounts x damage multiplier (`1.30^n`); energy demand index
= mounts x energy multiplier (`1.22^n`):

| Ship | Mounts, tier | Output | Energy demand | Base reactor |
|---|---|---|---|---|
| Light fighter | 3 at Mk III | 5.1 | 4.5 | 300 |
| Heavy fighter | 6 at Mk IV | 13.2 | 10.9 | 700 |
| Gunship | 8 at Mk IV | 17.6 | 14.6 | 1800 |
| Battleship | 20 at Mk V | 57 | 44 | 5000 |

Because mounts are free, a light fighter can carry a Railgun, but its base
energy cannot sustain it: it fires a few shots and starves. Fighter-to-battleship
output is ~11x, but the battleship also has ~13x the energy, ~15x the shield and
far more hull, for ~100x the price: it is bought for staying power and fleet
role, not for a single-gun duel.

## 7. Implementation to-dos

1. `gear.h`: `MaxMk = 6`; add the section 2 functions (gun damage 1.30, gun
   energy 1.22, rocket damage 1.25 / range 1.03 / homing 1.04 / cost 1.35,
   shield and reactor 1.25, price 2); update `testgear.cpp`.
2. `pulselasermk2` / `thinshieldmk2` stay separate families (decided during implementation).
3. `data/campaign/equipment.ini`: families with Mk I base stats only; the
   tier functions compute the rest. No mount sizes: `mountClass` and the
   class-based weapon restriction are removed.
4. `data/campaign/roster.txt` plus each ship folder's `conquest.ini` (`[conquest]`, `[loadout]`): per-hull class, mounts, stock/cap tier
   per family, base energy/shield/speed/turn/cargo/price.
5. Remove hull grade and refit command (session, wire, replica, UI, balance,
   tests); replace with per-hull tier caps in `tierProblem`.
6. Save version and protocol bump; reset saves (agreed).
7. Roster, then ship designs (after approval of this concept).

## Voxel-derived capacity

Shield, energy and cargo come from special voxels of the model, not from configuration. Shields, reactors and
thrusters share one source layout, `data/equipment/{shield,energy,thruster}.ini`:

- `[tiers] growth`: the factor per Mk, applied to capacity and regeneration alike (shield 1.18, energy 1.18,
  thruster 1.06).
- `[base]` (shield and energy): what one Mk I voxel supplies, shield 20 at 2/s, energy 20 at 8/s.
- `[variant]` sections, in armoury order: factors on the base (shield also `key`, `name`, `role`, `price`, `delay`).

A ship's value is `voxels x base x variant x growth^(Mk-1)` (x mod); cargo is `[voxel] cargo` of `equipment.ini` per
voxel. Destroyed voxels reduce capacity at once (`WorldObjectComponents::shieldGeneratorFraction`/
`energyGeneratorFraction`). Regeneration is absolute (per second per voxel), not a fraction of the capacity, so the
refill time stays the same across tiers while a higher tier regenerates more in absolute terms, and variants trade
capacity against regeneration. The generator inputs (`shield`, `cargo` and `energy` in `tools/ship-targets.ini`) only
size the voxel counts. Generator voxels are no longer replicated as equipment states; clients read them from the voxel
list. The files in `data/equipment/shields` remain for hulls outside the roster (`mountable=`).

### Thrusters
Design-time only, baked into the ship definition (not a shop item). Per tier:
speed +5%, turn rate +6%, boost energy x1.0. Caps small: Mk VI is +25% speed and
+30% turn, far below what hull class already changes. Heavy hulls can never
out-turn a light fighter by buying tiers.

## 4. Hull base values (what tiers multiply)

Hull class sets the base; hull *variants* differ in voxels, mounts, base values
and tier caps. Draft base values at Mk I (target ratios, tuned later):

| Class | Mounts | Energy | Shield | Price |
|---|---|---|---|---|
| Light fighter | 3–4 | 300–400 | 200–300 | 1x |
| Heavy fighter | 5–6 | 600–900 | 400–700 | 3x |
| Bomber | 3–4 + rocket launcher | 600–900 | 400–700 | 3x |
| Cargo ship | 1–2 | 300–500 | 200–400 | 1.5x |
| Freighter | 3–4 | 900–1500 | 800–1500 | 5x |
| Gunship | 6–8 | 1500–2200 | 1200–2000 | 12x |
| Corvette | 10 | 2500 | 2200 | 30x |
| Battleship | 20 | 5000 | 4000 | 100x |

Speed and turn fall with class (superlinear, a battleship is ~40% of fighter
speed and ~15% turn).

## 5. Tier caps define role

Every hull lists, per family, a **stock tier** (what it ships with) and a **cap**
(the best it may mount). Caps are limited by a per-class **tier budget**: the sum
of weapon + shield + reactor + thruster caps is about equal inside a class, and
grows with class (fighters ~10 of a max 24, battleships ~18). Role = how that
budget is split:

| Role | Weapon | Shield | Reactor | Thruster |
|---|---|---|---|---|
| Interceptor / dogfighter | 3 | 2 | 2 | 4 |
| Assault / bomber | 4 | 3 | 3 | 2 |
| Tank / escort | 3 | 5 | 4 | 1 |
| Sniper / artillery | 5 | 2 | 4 | 1 |
| Trader / cargo | 2 | 3 | 3 | 3 |

Factions bias the split, so a faction's hulls differ from other factions' hulls of
the same class at similar overall power:

* **Federation:** balanced, no weak spot.
* **Alliance:** weapons and reactors high, shields low (rugged brawlers).
* **Union:** reactor and shields high, weapons low (sensors/energy).
* **Kingdom:** shields and hull high, thrusters low (heavy armour).
* **Trade Federation:** shields and thrusters, weapons minimal; strongest cargo.
* **Bounty Hunters:** weapons and thrusters high, shields low (vertical hulls).
* **Rogues:** weapon-heavy, low shields, mixed tiers (patchwork).
* **Syndicate:** reactors and shields, mid weapons (stealth/EW later).
* **Ashen:** different rules: higher base energy, tier caps up to VI, no
  purchasable gear (cannot be bought, only dropped).

## 6. Resulting power check

Weapon output index = mounts x damage multiplier (`1.30^n`); energy demand index
= mounts x energy multiplier (`1.22^n`):

| Ship | Mounts, tier | Output | Energy demand | Base reactor |
|---|---|---|---|---|
| Light fighter | 3 at Mk III | 5.1 | 4.5 | 300 |
| Heavy fighter | 6 at Mk IV | 13.2 | 10.9 | 700 |
| Gunship | 8 at Mk IV | 17.6 | 14.6 | 1800 |
| Battleship | 20 at Mk V | 57 | 44 | 5000 |

Because mounts are free, a light fighter can carry a Railgun, but its base
energy cannot sustain it: it fires a few shots and starves. Fighter-to-battleship
output is ~11x, but the battleship also has ~13x the energy, ~15x the shield and
far more hull, for ~100x the price: it is bought for staying power and fleet
role, not for a single-gun duel.

## 7. Implementation to-dos

1. `gear.h`: `MaxMk = 6`; add the section 2 functions (gun damage 1.30, gun
   energy 1.22, rocket damage 1.25 / range 1.03 / homing 1.04 / cost 1.35,
   shield and reactor 1.25, price 3); update `testgear.cpp`.
2. `pulselasermk2` / `thinshieldmk2` stay separate families (decided during implementation).
3. `data/campaign/equipment.ini`: families with Mk I base stats only; the
   tier functions compute the rest. No mount sizes: `mountClass` and the
   class-based weapon restriction are removed.
4. `data/campaign/roster.txt` plus each ship folder's `conquest.ini` (`[conquest]`, `[loadout]`): per-hull class, mounts, stock/cap tier
   per family, base energy/shield/speed/turn/cargo/price.
5. Remove hull grade and refit command (session, wire, replica, UI, balance,
   tests); replace with per-hull tier caps in `tierProblem`.
6. Save version and protocol bump; reset saves (agreed).
7. Roster, then ship designs (after approval of this concept).

## Voxel-derived capacity

Shield, energy and cargo come from special voxels of the model, not from configuration. `data/campaign/equipment.ini`
`[voxel]` gives what one Mk I voxel supplies (shield 20 at 2/s, energy 20 at 8/s, cargo 1); tiers grow capacity and
regeneration by 18% per Mk (`capacity = 1.18`). A hull's shield, energy and cargo are its voxel counts times those
values, and a shield or reactor of Mk n multiplies them by `1.18^(n-1)`. Destroyed voxels reduce capacity at once
(`WorldObjectComponents::shieldGeneratorFraction`/`energyGeneratorFraction`). The generator inputs (`shield`, `cargo`
and `energy` in `tools/ship-targets.ini`) only size the voxel counts. Generator voxels are
no longer replicated as equipment states; clients read them from the voxel list.

### Thrusters

Speed, acceleration and turning are hull properties (`maxSpeed`, optional `acceleration` and `turnRate` in the ship
INI) shared equally by the engine slots, so every destroyed slot takes its share away with no floor. Guideline: one engine voxel per 100 hull voxels, rounded (300 voxels: 3, 9000: 90), mirrored on the rear-facing
tail, so no single hit takes the drive out (`engine_target` in `tools/generate-ships.py`; odd counts can end one off
because of mirroring). Without an
`acceleration` a hull reaches its top speed as fast as the global dampening allows; with one, the hull's own drag is
`acceleration / maxSpeed`, so top speed and spool-up are independent. Thruster equipment is a small multiplier on
top: `1.06^(Mk-1)` (`gear::thrusterPower`, `thruster.ini`) times the variant. Variants (`conquest.ini` `[loadout] thruster=`):
BALANCED (speed, acceleration, turning 1.0), DRIVE (speed 1.2, acceleration 1.1, turning 0.85) and AGILE
(0.85 / 1.25 / 1.2).
`thrusterTier` is a range like the other tiers (`1-3`: stock to cap). Fighters ship AGILE, cargo ships DRIVE.

### Variants

Shields: THINSHIELD (balanced), BULWARKSHIELD (high capacity, slow recovery), FLUXSHIELD (low capacity, fast recovery).
Reactors: STANDARD, RESERVE (more energy) and OVERCLOCKED (faster regeneration). Thrusters: see above. All are
bought per Mk; the Mk multiplier applies to every voxel.

### Price per voxel

A shield, reactor or thruster kit is made for the voxels of the ship it is bought for and costs
`price(base, Mk) x voxels x 0.1` (`[voxel] price` in `equipment.ini`). The armoury lists the price for the ship selected; the item panel
shows "VOXELS: n x unit CR". A kit only fits a ship needing no more voxels than it was made for. A replaced part
returns to the armoury sized for the ship it came from; loot and salvage are sized for the hull they came from.
