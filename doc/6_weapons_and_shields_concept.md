# Weapons, shields, and voxel damage

**Status: implemented first pass, reference-tested; balance still needs playtesting.**
The six catalog weapons use these live INI values in solo and co-op contracts.
Station purchases, inventory, and per-mount fitting are implemented; progress
persists between missions and in local solo base checkpoints, but resets on New Run.
Post-attack salvage can also award a catalog gun or a personal run upgrade.
Payload amplifiers add 15% of base damage per stack to all newly fired gun
projectiles; shield capacitors add 20% of authored shield capacity per stack,
preserving charge fraction. Refits and shield purchases retain these bonuses.
The tables below are unmodified reference values; UI weapon statistics include
the current pilot's payload bonuses.

## Scope

The F2 developer console has separate **T** weapon-balance and **E**
combat-effects pages. The latter adjusts client-local muzzle flashes,
projectile shapes/trails, hull sparks, and shield idle/hit/break/recharge
effects with an animated preview. Art sliders never modify the budgets or
travel/collision rules below. See the [controls](1_howto.md#controls).

Idle shields are faint, with a short eased sweep every 10 seconds by default.
**SWEEP SECONDS** controls travel time independently of **SWEEP PERIOD SEC**
(the interval between starts). Recovery uses one subdued, eased pulse rather
than stacking glows between simulation updates. Under the effects box budget,
shield cells are sampled across the whole lit surface and shared between visible
ships, avoiding a half-drawn shell on large ships.

- Each weapon owns exactly one fixed projectile profile. Players equip and buy
  weapons, not separate ammunition/projectile variants.
- Physical and energy shots share collision and damage resolution. Thermal and
  disruption payloads become one **energy payload**, without equipment-disable
  effects in this version.
- No charge mechanics, heat generation, or shield-coupling parameters.
- Player-facing weapon statistics: velocity, travel distance, damage against
  shields, armor, and normal blocks. Damage is per trigger event; scatter
  weapons explicitly identify the pellet count.
- Cadence and impact pattern remain necessary internal balance parameters.
  Contract progression uses a regenerating firing-energy
  reserve, not ammunition, reloading, heat, or shield coupling.

## Reference targets and units

- Distances use world units (U), not an assumed conversion to meters.
- Normal block: **50 HP**, matching [the current default](../data/voxels.ini).
- Armor-coded block: temporarily **50 HP**, density 1, with the same projectile
  damage as normal hull, for gun balancing. The `0x000A` prefix and appearance
  remain compatible with existing ships. Special module voxels retain their HP.
- Reference shield: **200 HP**, matching
  [the Starter shield](../data/equipment/shields/thinshield.ini).
- Baseline gun: **Pulse Repeater I**, 10 shield and 25 hull damage per shot
  (half of a 50 HP block), 10 energy, 0.5 s interval: 20 shield damage and
  20 energy per second. The other guns' hull damage is scaled by the same
  factor (x2.5) so their ratios hold; shield damage is unchanged.
- Damage values are target HP removed, not joules. A Pulse I shot removes 10
  shield HP or 25 block HP.
- Reference tests use stationary targets, direct perpendicular impacts,
  no shield regeneration, and invulnerability off. Block tests use no shield.

The [profiled projectile resolver](../src/world/handler/mover.cpp) applies the
budgets below through continuous shield and hull accounting. Legacy unprofiled
weapons and body collisions retain their existing damage paths.

## Contract threat points and progression

The starter reference is **6 TP**: two Pulse I guns (2), 200 shield HP (2),
100 energy with 40/s regeneration (1), and authored hull/mobility allowances
(0.5 each). One shield TP is 100 HP: five seconds of one basic gun's fire.
This is a build rating assuming charged reserves, not a moment-to-moment health
indicator. Generator losses reduce effective reactor/shield ratings.

Weapon raw TP is `(shield DPS + normal-hull DPS) / 40`, including the run's
damage multiplier. Energy efficiency is not itself threat: DPS divided by
energy/s would overvalue low-output efficient weapons. Instead, discrete
30 Hz firing windows calculate the fraction of scheduled damage affordable
with the actual shared capacity, regeneration, recharge delay and energy cost.
Offense TP is raw output times `0.65 x five-second duty + 0.35 x twenty-second
duty`. Reactor reserves also contribute `capacity / 200 + regeneration / 80`
TP, reflecting burst headroom and recovery. Scatter is rated at its full-pellet
ceiling; range, accuracy and impact patterns still need combat playtesting.

Shield recovery is measured after non-breaking damage followed by a five-second
quiet interval. Recoverable HP is `min(capacity, regeneration x max(0, 5-delay))`.
The starter recovers 60 HP in that interval. Recovery TP is
`clamp((recoverable HP - 60) / 200, 0, 0.5)`: Starter and Bulwark receive zero,
Balanced Mk2 0.15, and Flux 0.45 TP. Broken shields instead need five seconds
without ship damage and receive no recovery premium for that window.

Expected strength at depth d is `6 + 1.5 x (d-1)` TP. Ordinary opposition gets
1.4 times that budget, crossfire/blockade/hostile signals 1.75 times, and the
finale 1.8 times. Counts scale from one to four ships per surviving pilot.
Six authored profiles mix light interceptors, Mox gunships, basic defenders and
cruisers, including one-gun/high-shield and multiple-gun/low-shield builds.
Weapon damage, shields and reactor recovery scale to the fixed budget; player
equipment never causes rubber-banding. Intact enemy reactors are sized and
verified for at least five seconds of complete volleys from a full reserve.

Ten intermediate depths with optional bases at 2, 4, 7 and 9 allow sustained
investment before the finale. Every victory banks `50 + 10 x depth` credits.
Three shuffled personal cards mix actual module salvage with payload, shield,
reactor and credit salvage; a cash choice is retained to fund stations.
Each surviving equipped gun mount rolls 12%, each shield/energy generator 15%.
Destroyed or detached modules do not roll; rare guns are never fabricated to
fill empty choices. Shield-generator drops yield their catalog shield or up to
two capacitor stacks; reactor drops yield up to two energy stacks. These rare
module cards are distinct from guaranteed one-stack salvage, so generator
survival actually changes the available rewards.

Payload/shield/reactor stacks add 15% damage, 20% capacity, or 25% energy capacity
and regeneration against base values, respectively, up to six stacks each.
Stations sell the same upgrades for `75 + 25 x current stacks` credits, plus
the existing gun/shield market. Plan around roughly **1-2 TP of net improvement
per combat mission**, banking credits for larger station jumps. **18-24 TP**
(3-4 times the starter) is attainable through real rewards and station/refit
actions before the finale; it is not a hard cap or a claim of playtested combat
difficulty. Two Pulse II guns, six payload/shield/reactor stacks and a Bulwark
rate about 20.5 TP. Extra guns require reactor investment to count at full output.

Missing voxels are a persistent running cost; partial HP damage is not.
Surviving voxels recover HP for free after each fight, while missing voxels carry
into later sorties and base checkpoints. Bases rebuild them for a fixed 1 CR per missing hull
voxel (`contracts.hullVoxelRepairPrice`); an armed mount instead costs half its
last fitted weapon's buy value, rounded down, including reconstruction of the
destroyed weapon. Empty mounts, engines and generators use the hull voxel price.
Stored weapons sell for half their catalog buy value. Repairs and sales do not
count as mission earnings, and repairs cannot revive a destroyed pilot.

## Initial weapon roster

All damage columns are full-payload budgets against the specified target, not
damage applied independently to every affected voxel. Plasma and scatter
budgets must be shared among their contacts.

| Weapon | Velocity (U/s) | Travel distance (U) | Shield damage | Armor damage | Normal-block damage | Internal firing interval | Energy / trigger |
|---|---:|---:|---:|---:|---:|---:|---:|
| Pulse Repeater I | 500 | 600 | 10 | 10 | 10 | 0.50 s | 10 |
| Pulse Repeater II | 600 | 780 | 15 | 15 | 15 | 0.40 s | 12 |
| Heavy Autocannon | 400 | 800 | 5 | 30 | 30 | 0.50 s | 8 |
| Railgun | 625 | 1,400 | 45 | 75 | 75 | 1.50 s | 30 |
| Plasma Mortar | 375 | 450 | 40 | 40 total | 40 total | 1.00 s | 25 |
| Scatter Cannon | 375 | 350 | 24 total | 32 total | 32 total | 0.80 s | 16 |

Authored gun projectiles, including legacy guns, stay between 375 and 625 U/s
(0.75-1.25 times the Pulse Repeater I baseline of 500 U/s). These are launch
speeds; profiled projectiles also inherit the firing ship's velocity. Homing
rockets are outside this band.

### Use cases relative to Pulse Repeater I

Ratios compare one gun at full rate with every shot landing, against Pulse I's
20 shield DPS, 20 hull DPS and 20 energy/s.

| Weapon | Role | Shield DPS | Hull DPS (normal / armor) | Energy / s | Use case |
|---|---|---:|---:|---:|---|
| Pulse Repeater I | Baseline all-rounder | 20 (1×) | 20 / 20 (1×) | 20 (1×) | Reliable at 600 U. A pair exactly matches the reactor, so it never runs dry. |
| Pulse Repeater II | High-output repeater | 37.5 (1.9×) | 37.5 / 37.5 (1.9×) | 30 (1.5×) | Straight upgrade with longer range and 25% more damage per energy. A pair overdraws the reactor by 20/s, emptying it in about five seconds before throttling. |
| Heavy Autocannon | Hull and armor breaker | 10 (0.5×) | 60 / 60 (3×) | 16 (0.8×) | Weak against shields but cheap and brutal against bare or armored hulls; pair it with a pulse gun that strips shields. Narrow propagation within 2 voxel lengths, if damage remains. |
| Railgun | Long-range penetrator | 30 (1.5×) | 50 / 50 (2.5×) | 20 (1×) | Same energy rate as Pulse I but 2.3× the range and large single hits. Rewards accuracy; narrow propagation within 6 voxel lengths, if damage remains. |
| Plasma Mortar | Shield breaker / splash | 40 (2×) | 40 / 40 (2×) | 25 (1.25×) | Fastest shield removal, at short range with a slow shell. Splash spreads hull damage over exposed surface modules. |
| Scatter Cannon | Close-range burst | 30 (1.5×) | 40 / 40 (2×) | 20 (1×) | Point-blank shotgun: needs to be within 350 U for most pellets to land. Same energy as Pulse I. |

Pulse II is the only straight tier upgrade. The other guns are sidegrades:
each beats Pulse I at one job and pays with range, energy, cadence or a weak
damage type.

### Contract reactors and shield builds

Contract pilots share 100 weapon energy across all mounts, regenerating 40/s
at all times, including while firing. Unaffordable triggers spawn nothing and
spend nothing. Scatter pays once for all eight pellets. Mount priority rotates
between requests so one mount cannot permanently monopolize a nearly empty
reserve.

The starter ship has five compatible mounts and begins with two symmetric Pulse I
guns. Together they spend exactly 40 energy/s, so they can fire indefinitely;
any stronger or additional gun spends faster than the reactor recovers. Against
an identical stationary ship, with all shots hitting and no upgrades or
invulnerability, the 200 HP starter shield breaks after ten volleys, about five
seconds of fire. Its 2 s recovery delay keeps it from regenerating while it is
under sustained fire. Projectile travel adds impact delay.

| Shield | Capacity (HP) | Regeneration (HP/s) | Delay after hit | Price (CR) |
|---|---:|---:|---:|---:|
| Starter | 200 | 20 | 2 s | Starting equipment |
| Balanced Mk2 | 300 | 30 | 2 s | 100 |
| Bulwark | 450 | 20 | 5 s | 150 |
| Flux | 150 | 50 | 1 s | 150 |

Shield recharge is independent of weapon energy. While active, positive
absorbed damage restarts the listed delay. After a shield breaks, it waits at
least five seconds without positive damage to the ship before recharging (or
the listed delay, if longer); hull hits also restart this wait. Zero-damage
hits do not. This also applies to legacy registered-hit shields.
Run shield-capacity bonuses apply to each build's
authored capacity, not its regeneration. At bases, **N** opens build selection;
purchases equip immediately after server confirmation and discard the previous
shield without refund. Switching builds is allowed at full price; rebuying the
equipped build is rejected without charging. Bases refill shields and weapon
energy, not hulls. New Run restores Starter and a full reactor.

Flight HUD bars show current/max reserves, shield recharge waits, broken shields, and
low-energy feedback. Weapon cards expose energy per trigger. Only contract
pilots currently opt into reactors; existing NPCs and legacy scenarios retain
unlimited firing unless reactor properties are authored.

### Fixed projectile profiles

| Weapon | Profile | Flight lifetime at launch speed | Hull behavior |
|---|---|---:|---|
| Pulse Repeater I | Energy bolt | 1.20 s | Deposit budget into the first surface voxel; no penetration |
| Pulse Repeater II | Energy bolt | 1.30 s | Same pattern, with higher damage and speed |
| Heavy Autocannon | Physical slug | 2.00 s | Deposit damage at the first voxel, then propagate unused budget in a zero-degree cone within 2 voxel lengths |
| Railgun | Physical penetrator | 2.24 s | Same model within 6 voxel lengths; fires immediately, no charging |
| Plasma Mortar | Energy blast | 1.20 s | Spread one budget within 2 voxel lengths, including newly exposed voxels; at most 12 recipients |
| Scatter Cannon | Eight physical pellets per trigger event | 0.93 s | Each pellet: 3 shield / 4 hull damage; no penetration; 8-degree full spread cone |

### Aim scatter

Each projectile may define `impact.scatter`, the half-angle in degrees of a
small cone around the aim point. Every shot (and every scatter pellet) is
deflected uniformly across that cone's cross-section using a deterministic
per-gun sequence, so authoritative server runs stay reproducible. Scatter is
applied after crosshair convergence and target lead, so the HUD lead indicator
still marks the cone's center. The cone is meant to stop pinpoint fire on the
crucial voxel at medium and long range without being visible as spray.

| Weapon | Scatter half-angle | Radius at 100 U | Radius at 300 U | Radius at 600 U |
|---|---:|---:|---:|---:|
| Pulse Repeater I / II | 0.15° | 0.26 U | 0.79 U | 1.57 U |
| Heavy Autocannon | 0.25° | 0.44 U | 1.31 U | 2.62 U |
| Railgun | 0.05° | 0.09 U | 0.26 U | 0.52 U |
| Plasma Mortar | 0.20° | 0.35 U | 1.05 U | 2.09 U |
| Scatter Cannon | 0° | fixed 8-pellet ring | — | — |

A voxel is 1 U. Measured with perfect AI aim at 300 U, Pulse I lands about 80%
of shots on a head-on raider (7 × 3 voxel silhouette) and 100% on the contract
ship.

One-to-one ownership means one projectile *definition* per weapon, not one
projectile instance per trigger event. Scatter repeats its own fixed pellet
profile eight times; it does not offer a separate ammunition choice.

Travel distance is a hard path-length limit measured relative to the launching
ship's inertial velocity at firing, so firing while moving does not silently
change the listed range. Expire at either that limit or the listed lifetime,
whichever comes first. Listed range describes uninterrupted flight. Physical
shield absorption can reduce speed and therefore shorten effective range.
Hull contact consumes the projectile and resolves propagation at impact time.

### Impact propagation

All six catalog guns use one target-local damage propagation model. The tuning
page exposes radius, angle, and fraction for each gun, with no separate
penetration control. Legacy unprofiled guns retain their old collision behavior
and expose only their existing velocity/cadence/energy/lifetime controls.

Profiled projectiles configure `[impact]`:

- `isBlast` (default `false`): start distribution immediately at a virtual
  zero-HP impact point just outside the hull. Otherwise damage the struck
  voxel first; propagation starts only if it is destroyed.
- `radius` (default 0, maximum 10): maximum distance from the impact point to
  a recipient's center, measured in target voxel lengths. Zero stops at the
  struck voxel; a blast requires a positive radius.
- `propagationAngle` (default 360): full cone angle in degrees around the
  projectile's direction, from 0 (straight ahead) to 360 (all directions).
  Voxels intersected by the forward axis remain eligible even when their centers
  lie outside a narrow cone, so off-center hits still drill forward.
- `propagationFraction` (default 1): fraction of unused payload carried onward
  whenever a voxel is destroyed, from 0 to 1. For a blast this also applies to
  the virtual starting point; any undistributed fraction is lost.

Each wave divides its available fraction among currently visible, not-yet-hit
voxels using normalized linear weights `1 - distance / radius`. Visibility is
checked from just outside the impact surface toward the nearest point of each
voxel; intact voxels block it. Destructions in a wave can reveal recipients in
the next wave, which receives only the unused shares of destroyed voxels.
Recipients are ordered by distance and cell coordinates, with at most 12
recipients in total, including the initially struck voxel for non-blast shots.
Remainder at the radius or recipient limit is lost; visual
particles do not cause damage. Plasma uses a radius of 2 and a full-angle blast.

Autocannon and rail use the same waves with a zero-degree cone and radii 2 and 6.
Their drilling no longer represents a projectile flying through successive
layers: it resolves immediately within the struck object's hull, cannot cross
to another object, and never creates additional damage budget. For example, a
75-damage rail shot against fresh 50-HP blocks destroys one and deals 25 damage
to the next, despite its radius of 6. Pulse and scatter default to radius zero.
Existing unprofiled projectiles, including legacy rockets, retain the legacy
collision damage behavior.

## Budget and physics rules

### Shields

There is no coupling/resistance multiplier. Use the weapon's shield damage
directly. For a full shot and remaining shield HP `H`:

```text
absorbed HP = min(H, listed shield damage)
remaining fraction = 1 - absorbed HP / listed shield damage
remaining armor damage = listed armor damage * remaining fraction
remaining normal damage = listed normal damage * remaining fraction
```

All listed shield damage values are positive. Apply this accounting once;
shield interception must not charge the hit again during hull collision.
Only one material-specific hull value is used at each contact.

Example: a Pulse I hits a shield with 4 HP remaining. It removes those
4 HP and carries 60% of its payload onward: **6 normal or 6 armor damage**,
not both. A shield with at least 10 HP stops it entirely.

Scatter resolves this rule per pellet against the then-current shield HP,
not once per pellet using the whole volley's 24 damage.

### Hulls

- A full projectile starts with a remaining budget fraction of 1. After shield
  absorption it starts hull resolution with the remaining fraction above.
- A voxel's damage capacity is that fraction times the listed damage for its
  material. Removing `h` voxel HP spends `h / listed material damage` of the
  original budget. Never reset the fraction after destroying a voxel.
- Radius-zero shots deposit their budget at the first voxel. Unused
  destructive capacity becomes local heating/deformation, not extra damage
  to hidden blocks. Narrow propagation continues only after destruction and
  within its configured radius.
- Plasma apportions its fraction in visibility-checked waves; scatter apportions
  its volley through its eight pellets. Never apply the full budget to each
  recipient.
- Actual voxel intersections govern which cells are hit. This first pass spends
  budget per voxel, not proportionally to the chord length inside it; there is
  no additional obliquity/ricochet model.

Physical projectiles retain mass, momentum, recoil, and swept collisions.
The listed physical damage is calibrated at reference impact speed; changing
relative impact energy scales the initial damage budget consistently. Evaluate
that scaling once at the first contact, not again after shield absorption or
each propagation recipient. Hull contact consumes the projectile; its residual
budget is distributed by the same propagation model as energy shots.
Projectile masses are 0.1 for autocannon, 0.03 for rail, and 0.01 per scatter
pellet in engine mass units. Damage HP alone does not determine knockback.
Off-center impacts approximate angular impulse using ship mass and bounds;
this is not a full rigid-body inertia tensor. Physical shots resweep their
remaining tick at reduced velocity after partial shield absorption, not between
hull propagation waves.

Energy projectiles carry one authored energy payload, rather than obtaining
their damage from artificial mass. They cause negligible mechanical recoil
and impulse. Do not infer payload strength from the number of visual particles.
Transferred momentum must not be applied again to every detached fragment.

## Expected reference results

Isolated-block counts below assume repeated hits on the same healthy voxel;
they are not whole-ship kill counts. Shield counts ignore regeneration and
assume every shot/pellet lands. Rounded-up hit counts include partial final hits.

| Weapon | Trigger events to exhaust 200 shield HP | Hits to destroy one 50-HP normal block | Hits to destroy one 50-HP armor-coded block |
|---|---:|---:|---:|
| Pulse Repeater I | 20 | 5 | 5 |
| Pulse Repeater II | 14 | 4 | 4 |
| Heavy Autocannon | 40 | 2 | 2 |
| Railgun | 5 | 1 | 1 |
| Plasma Mortar | 5 | 2 if it is the only recipient | 2 if it is the only recipient |
| Scatter Cannon | 9 full volleys | 13 pellets | 13 pellets |

Expected damage patterns are more informative than isolated-block counts:

- **Pulse I/II:** 10 or 15 damage to the first surface voxel; no damage carries
  into the block behind it, even when the shot destroys a weakened voxel.
- **Autocannon:** 30 damage to the first voxel. Against a voxel with 30 HP or
  less it carries the remainder into the next one, up to two voxels.
- **Railgun:** removes one healthy normal voxel and deals 25 to the next.
  Against a 60-HP armor voxel followed by normal material, armor consumes
  `60 / 75` of the budget, leaving 15 normal damage for the voxel behind it.
- **Plasma:** if four normal surface voxels receive equal weights, each takes
  **10 damage**. A lone exposed voxel takes all 40. It does not damage blocks
  hidden behind the surface.
- **Scatter:** each pellet deals **4 hull damage**, spread across the target's
  surface. The all-hit volley total is 32 damage before overkill losses.

Full-payload sustained DPS, useful for internal comparisons only:

| Weapon | Shield DPS | Armor DPS budget | Normal DPS budget | Energy / s |
|---|---:|---:|---:|---:|
| Pulse Repeater I | 20 | 20 | 20 | 20 |
| Pulse Repeater II | 37.5 | 37.5 | 37.5 | 30 |
| Heavy Autocannon | 10 | 60 | 60 | 16 |
| Railgun | 30 | 50 | 50 | 20 |
| Plasma Mortar | 40 | 40 | 40 | 25 |
| Scatter Cannon | 30 | 40 | 40 | 20 |

These are ideal budget rates while energy is available, not indefinitely
sustainable reactor-limited rates or measured damage/time-to-kill guarantees.
Spread, overkill, shield overflow, movement, geometry, and structural splitting
change practical results. There is no range falloff inside the listed travel
distance in this first pass; plasma's surface distribution still has falloff.

## Station catalog and validation

| Weapon | Price (credits) |
|---|---:|
| Pulse Repeater I | 100 |
| Pulse Repeater II | 200 |
| Heavy Autocannon | 150 |
| Railgun | 200 |
| Plasma Mortar | 150 |
| Scatter Cannon | 100 |

Each pilot receives one random offer at the starting base and when reaching
another Base node on the sector map. Winning an attack returns to the map,
not the shop, and does not reroll offers. Buying adds one gun to a 64-weapon inventory and marks that offer
sold; unsuccessful actions do not reroll it. Fitted weapons are separate from
storage capacity. The equipment screen swaps one exact mount and returns its
previous gun to storage. Buying/fitting clears personal readiness.

Focused [contract tests](../test/server/testtcpserver.cpp) cover surface versus
narrow-cone propagation (including off-center hits on scaled, rotated hulls),
mixed armor/normal budgets, propagation depth and fraction, plasma
occlusion, hard range, shield overflow, invulnerability, scatter totals,
purchase/swap validation, shared energy and mount fairness, once-per-volley
spending, depleted-shield recovery, partial-tick recharge, base refills,
shield switching/run resets, and TCP co-op replication. Protocol tests cover
resource round trips and malformed values. The tables above include
arithmetic reference predictions, not a claim that every row has its own test.
Remaining validation includes extensive balance playtesting, four-pilot UX,
equal-weight plasma fixtures, and worst-case profiling. No charge, heat,
shield-coupling, ammunition, ricochet, or equipment-disable system was added.

All damage stays on the authoritative fixed-tick server. Bound voxel work,
use stable impact ordering and deterministic scatter, and keep presentation
separate from damage. Validate high-speed collision sweeps, range limits,
armor occlusion, structural splitting, replication, and worst-case server cost.
Disable prototype invulnerability when evaluating combat balance.
