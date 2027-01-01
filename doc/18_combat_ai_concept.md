# Combat AI: pilots, doctrines and fleet tactics

Status: steps 0 to 5 are implemented, see [dogfight AI](7_dogfight_ai.md#doctrines-pilots-and-fleets) for how it works
and what was measured. [What differs](#what-differs-from-this-concept) lists the deviations.

**Goal: distinct and believable, not stronger.** Ship classes, pilots and factions should be recognisable by how they
fight. A new behavior does not have to win more often than the old one.

Scope: how AI ships **fly** and **whom they attack**. Gun handling (lead, tracking, accuracy) already has its own
parameters, see [dogfight AI](7_dogfight_ai.md), and stays as it is.

## What the AI does today

There are three flight behaviors, and the campaign uses two of them.

| Behavior | Flown by | Flying | Target choice |
|---|---|---|---|
| Fighter | Fighter, HeavyFighter, Bomber | Straight at the target; at 100 U picks a random escape point, then returns | Nearest fighter-type ship, then anything |
| Cruiser | Gunship, Corvette, Battleship, Courier, Freighter, Miner | Straight at the target until 50 U, then only turns | Nearest ship |
| Interceptor | Only when a scenario asks for it | Holds 55% of its shortest gun range and strafes | Same as Fighter |

Findings that shape the concept:

1. **Every pilot is the same.** Conquest never fills `Plan::fleetAi` or `Plan::hostileAi`, so all ships use the
   hull default and shooting skill 0.5/0.5/0.5.
2. **Most classes fly against their purpose.** Freighters, couriers and miners charge the enemy. A bomber prefers
   fighters to battleships. A battleship with railguns (range 1400) closes to 50 U.
3. **The installed guns do not matter.** Ranges run from 350 (scattercannon) to 1400 (railgun), but the Fighter and
   Cruiser behaviors turn away or stop at fixed distances.
4. **There is no fleet.** `Squad` can share the leader's target, but Conquest never puts ships in a squad. Each ship
   picks its own target, mostly the nearest, and nobody avoids friends or cover.
5. **The dice repeat.** AI randomness is seeded from the ship's entity ID, so setting up the same fight again gives
   every pilot the same random numbers.
6. **Nobody reacts to damage.** A ship at 5% hull flies like a fresh one.
7. **Bug: escape points are mirrored.** `FighterFightTask::findRandomEvasionPoint` and the off-angle branch of `ENGAGE`
   compute `vector * orientation`, which in GLM applies the *inverse* rotation. At yaw 0 or 180 degrees the result is
   right; at yaw 90 degrees "ahead" points backwards.

### What the roster asks for

90 hulls in nine classes. Speed, turn rate and gun cones set what each class can do:

| Class | Hulls | Speed | Turn (deg/s) | Gun cone | Mounts |
|---|---:|---:|---:|---:|---:|
| Fighter | 19 | 105-127 | 143-179 | 90 | 3-4 |
| HeavyFighter | 14 | 88-99 | 95-112 | 90 | 5-6 |
| Bomber | 8 | 78-86 | 70-81 | 90 | 3-4 |
| Gunship | 14 | 66-77 | 50-67 | 70 | 6-8 |
| Corvette | 8 | 55 | 40 | 70 | 10 |
| Battleship | 7 | 40 | 20 | 70 | 16 |
| Courier | 11 | 78-90 | 68-85 | 70 | 1-2 |
| Freighter | 6 | 45-50 | 30-34 | 70 | 3-4 |
| Miner | 3 | 56 | 50 | 70 | 2 |

The cone is the angle to *either* side of the mount direction. Fighters can therefore shoot while flying sideways.
All guns on gunships, corvettes and battleships face forward, so a broadside would silence them. Large ships must keep
the enemy within 70 degrees of their nose.

**Fleets are small.** Sampling the campaign's patrol recipes (4,000 fleets each) gives a median of 2 ships for
police, 2-3 for raiders, 3-4 for navies and 4-6 for convoys. Up to three more fleets can join per side. Tactics must
work with two to six ships. A battleship costs 25 rating points and the largest patrol budget is 13, so patrols never
contain one. Trade convoys have no armed ship of their own: their only warship, the corvette, costs 8 of a budget of
2.5. The convoy tactic needs a guard fleet or a changed recipe to show its full effect.

## The idea: three independent layers

| Layer | Question it answers | Chosen by | Updated |
|---|---|---|---|
| **Fleet tactic** | What is our plan, and what is your job in it? | Faction and role of the fleet | 1 per second |
| **Doctrine** | How does this kind of ship fight? | Ship class, adjusted by its guns | 1 per second for targets, 5 per second for flight |
| **Pilot rank** | How well is it carried out? | The pilot | Limits both of the above |

A rookie and an ace in the same bomber both make attack runs. The ace times the break-off, covers the
escape and comes back from another side; the rookie flies in straight and breaks late.

The layers multiply instead of needing a hand-made AI per combination: 9 classes x 4 ranks x 6 tactics from 19 small
data entries.

## Layer 1: pilot rank

Rank changes what a pilot **notices, decides and dares**. It never changes engine power, speed or turn rate, so an
ace obeys the same physics as the player.

| Parameter | Rookie | Regular | Veteran | Ace |
|---|---:|---:|---:|---:|
| Reaction delay to a new threat (s) | 1.2 | 0.7 | 0.4 | 0.2 |
| Control precision (share of ideal steering correction) | 0.5 | 0.7 | 0.85 | 1.0 |
| Target judgement (0 = nearest, 1 = full scoring) | 0.1 | 0.5 | 0.8 | 1.0 |
| Discipline (chance to follow a fleet order) | 0.5 | 0.8 | 0.95 | 0.9 |
| Attackers it can keep track of | 1 | 2 | 3 | 4 |
| Breaks off below this share of hull | 0.15 | 0.35 | 0.40 | 0.30 |

Maneuvers unlock with rank, which makes rank visible to the player:

| Rank | Adds | What the player sees |
|---|---|---|
| Rookie | Straight attack, late break | Predictable; can be out-turned |
| Regular | Range keeping, random jinking under fire | Harder to hit on approach |
| Veteran | Lead pursuit, break toward the attacker, drag an attacker to a wingman | Gets onto your tail |
| Ace | Drift turns (fly one way, aim another), attack from blind spots, use of cover | Rarely offers a clean shot |

Notes:

- The AI updates five times per second, so 0.2 s is the shortest reaction that means anything.
- The ace's slightly lower discipline is deliberate: aces may leave formation for a good kill.
- Rank also picks a **shooting** preset. Rookie, Veteran and Ace use the presets already suggested in the dogfight
  document; Regular stays at 0.5. Both can still be set separately, which the tests need.

### Who gets which rank

Rank is rolled once from the table below when the fleet is created, and stored with each ship. It has to be stored:
deriving it from the ship's place in the fleet would reshuffle the ranks whenever a ship is lost.

| Fleet | Typical ranks | Leader |
|---|---|---|
| Miners, traders, smugglers | Rookie to Regular | Regular |
| Police, raiders | Rookie to Regular | Veteran |
| Syndicate cells | Regular | Veteran |
| Navies | Regular to Veteran | Veteran |
| Bounty hunters | Veteran | Ace |
| Ashen | Regular, all identical | none |
| Fleets notorious enough for a bounty (3+) | One rank higher | Ace |

### Captains of the player's wingmen

A wingman flies at the rank of its hired **captain**. The bar shows the rank, and fee and wage follow it.

- **Now:** the rank is part of every `CrewMember` and starts with what their seed gives; gunners have one as well. Most
  people for hire are Rookies and Regulars, Veterans are rare, Aces are not for hire.
- **Later:** captains gain experience in fights they survive and **rank up**. This adds an experience value to
  `CrewMember` (save and network format). Combat receives a finished rank
  either way, so the AI does not change.

### Showing the rank

Every ship shows its pilot's rank, friend or foe: as a small insignia (one to four marks) on the target display and in
the target list. The server sends the rank once with the ship's other fixed data, not in every snapshot.

## Layer 2: doctrine per ship class

| Class | Role | Flying | Prefers to attack |
|---|---|---|---|
| **Fighter** | Dogfighter | Turning fight; stays behind the target; breaks and re-engages | Bombers, then fighters, then couriers |
| **HeavyFighter** | Brawler | Fast head-on passes, wide turns, little circling | Heavy fighters, gunships, bombers |
| **Bomber** | Striker | Attack run: approach, release, break, extend, repeat. Avoids dogfights | Battleships, corvettes, freighters, gunships |
| **Gunship** | Escort | Stays near its ward; circles slowly at medium range | Whoever attacks the ward, then fighters and bombers |
| **Corvette** | Line ship | Holds range with the nose on the enemy; backs off when rushed | Gunships, corvettes, then heavy fighters |
| **Battleship** | Anchor | Advances slowly to gun range and stops; the fleet forms around it | Largest enemy in range; smaller ones only when close |
| **Courier** | Runner | Flees on a weaving course | None; shoots what follows |
| **Freighter** | Cargo | Moves away steadily, behind its escorts | None; defends itself |
| **Miner** | Cargo | Like a freighter, but uses nearby cover | None; defends itself |

### Range comes from the guns

Preferred range is a doctrine factor times the distance at which **half of the ship's gun damage** still reaches.
The same hull then fights differently by loadout, without extra rules:

| Loadout | Effect |
|---|---|
| Scattercannon "Brawler" fighter | Closes to about 200 U |
| Railgun "Sniper" corvette | Stands off at long range |
| Plasma mortar "Breaker" bomber | Short, hard attack runs |

### Target scoring

One scoring function for all classes replaces the separate "nearest" rules:

```text
score = class preference x closeness x damage opportunity x threat to me or my ward x fleet order
        - penalty for every friend already attacking it
```

- *Damage opportunity* rises when the target's shield is down or its hull is weak.
- The current target gets a 25% bonus, so ships do not flicker between targets (today's rule, kept).
- Target judgement blends this score with plain distance. A rookie goes for the nearest ship, as today.

### Several targets at once

Large ships may engage more than one target. The ship **flies** relative to its primary target; its other guns may
work on secondary targets.

One **gunner** engages one enemy, as long as the gunner lives (see [crew stations](#crew-stations-and-defeat)): a
battleship starts with three targets, a corvette and a gunship with one. Ships without gunners have one target; their
captain fires.

- The gunners share the guns evenly. The best gunner works on the primary target, each of the others on a target of
  their own; a gun that cannot reach the target of its gunner helps with another one in its cone and range.
- Gunners without a target of their own join in on the primary one. A *focus fire* order puts all of them on it.
- Secondary targets come from the same scoring, with a preference for ships that are attacking this one or its ward.
- Assignments are reviewed once per second, so the guns do not flicker between targets.

Today every gun already keeps its own aim, and a gun that cannot reach the primary target picks the nearest enemy on its
own, without a limit. The change is who assigns the targets, not how guns aim and fire.

### Shared flight building blocks

Doctrines are not nine new state machines. They combine eight maneuvers that share one flight controller:
`Pursue`, `AttackRun`, `Orbit`, `HoldRange`, `Evade`, `Extend`, `KeepStation` (formation or ward) and `Flee`.

The controller follows the Interceptor's approach of choosing a desired velocity and working out the thrust. It must
fix one weakness: the Interceptor caps its speed by the *weakest* engine axis, which makes single-engine hulls crawl.
Avoidance of friends, large ships and cover is added in the controller, so every maneuver gets it.

## Crew stations and defeat

Every crew member has a station, a voxel of its own inside the hull (type `crew` in `data/voxels.ini`, its group is the
role). `crewRequired` gives the crew of each class, and the hulls have exactly those stations. When a station is
destroyed, the ship loses what that person did:

| Role | Lost with the station |
|---|---|
| Captain | The helm: the ship drifts. A ship without gunners can no longer fire either. A fleet led by this ship needs a new leader |
| Gunner | One target; without any gunner a ship that had some cannot fire |
| Engineer | Their share of the shield regeneration and of half the energy regeneration; without engineers shields do not recover |
| Navigator | 40% of the turn rate |
| Tactician | Takes over at once when the fleet loses its leader, so there is no confusion while one lives |

A ship is beaten and becomes a wreck (`Ship::defeat`) when

- it has lost 70% of its voxels (`gameplay.defeatVoxelLoss` in `data/config.ini`), parts that broke off included,
- it cannot fire: its last gun or last energy generator is gone, a ship without gunners lost its captain, or one that
  started the fight with gunners lost the last of them,
- or a player flies it and its captain's station is destroyed, whatever the size of the ship: the player is the captain.
  The fight goes on until one side is gone, and the player watches the rest of their fleet.

Losing the engines is no defeat for now. A ship without engines, or a large one without its captain, stays in the fight as a drifting battery if the AI flies it. When a ship breaks apart, the part
with the captain remains the ship; without a captain, the biggest part does. `ai-match` prints how often each cause
decided (`AI_MATCH DEFEATS`).

### Who sits where

The campaign alone knows the crew. The stations of a hull are numbered by role, then by cell (`stationBefore`), and every
`CrewMember` aboard has the number of their station (`OwnedShip::crew`). Captains and gunners have a rank; it starts with
what their seed gives and is saved, so experience can raise it later. Ships of other fleets follow the same system:
`crewedShip` gives each a complete crew when it takes the field, led by the pilot of the `FleetShip`, with gunners who
match that rank or are one better or worse.

A fight gets no crew. `toAi` turns it into numbers and `reduceToAi` takes the people off the ships before the plan is
sent: the captain's rank becomes the pilot, and `CombatAi::stations` says for each station whether it is manned and how
well its gunner shoots.

| In the campaign | In the fight |
|---|---|
| Station 1: a Rookie gunner | Station 1: lead 0.55, tracking 0.3, accuracy 0.3 |
| Station 2: an Ace | Station 2: lead 0.95, tracking 0.85, accuracy 0.9 |
| Station 3: empty or destroyed earlier | Not manned: its voxel is missing from the start |

The gunners left share the guns evenly, and each gun shoots with the skill of its gunner. The best one works on the primary
target, every other one on a target of their own if there is any. When a station is destroyed, the ship has one target less
and only the skills of the others. A ship that starts without any gunner is fired by its captain, like a small one.

The fight reports the stations each ship lost (`FleetReport::stationsLost`), and the campaign decides what that means:

- Whoever sat there is injured (60%) or dead (40%). The player is
  never hurt.
- A lost ship is gone, but if the battle is won, only the people at the stations destroyed by the moment of its defeat are
  rolled for; the others go into the hold unhurt. If the battle is lost, everybody aboard a lost ship is rolled for. Leaving
  a fight early counts as losing it, ending it from the menu as winning it.
- A ship needs only its captain to undock. Any other station may be empty.
- The injured go into the hold and need five minutes of real time (`InjurySeconds`), docked or not, also while the game is
  off. Their station is kept for them.
- Docking repairs the stations. Whoever is fit then returns to their station at once; for the others it stays empty until they
  are well. Somebody else can be assigned to it in the meantime.
- A fight that is not played (auto-resolve, storming a base) has no voxels: each station of a surviving ship is hit with a
  chance that follows from the hull it lost.
- Ships of other fleets that survive a played fight are taken as repaired, hull and crew alike.

## Layer 3: fleet tactics

Each fleet gets a commander object that runs once per second. It gives every ship a **job** (attack a target, protect a
ship, hold a position, withdraw). Doctrine carries the job out.

| Tactic | Behavior | Used by |
|---|---|---|
| **Wing pairs** | Leader and wingman; the wingman covers the leader and attacks whoever follows it | Police, Federation Navy; default |
| **Battle line** | Large ships hold a line; fighters screen them; bombers wait until shields drop | Alliance, Union and Kingdom navies |
| **Focus fire** | Two or three ships pick one target, weakest first, and come from different sides | Syndicate |
| **Hit and run** | Attack together, scatter under pressure, regroup out of range, return | Bounty hunters, Rogue raiders |
| **Swarm** | Everyone rushes the nearest enemy from all sides; no retreat, no formation | Ashen |
| **Convoy** | Cargo ships run; armed ships stay between them and the attacker | Traders, miners, smugglers |

Faction equipment already points the same way, so a few modifiers on top are enough:

| Faction | Roster trait | Modifier |
|---|---|---|
| Alliance | Strong guns, weak shields | Shorter range, bombers commit earlier |
| Union | Strong shields, weak guns | Longer fights, rotates damaged ships to the rear |
| Kingdom | Heavy hulls, no light fighters | Tight formation, slow advance |
| Bounty hunters | Fastest hulls, thinnest shields | Breaks off early, never circles |
| Rogues | Strong guns, thin shields | Picks weak targets, loses heart early |

Rules for all tactics:

- **Leader lost** (the ship or its captain)**:** the next leader takes over after a few seconds of confusion, during
  which ships fight alone; a tactician in the fleet prevents the confusion. Killing
  the leader first becomes a real choice for the player. The Ashen ignore this.
- **Fair pressure on the player:** the number of ships attacking the player at once is limited (proposal: 2 for
  rookie-led fleets, 3 for veterans, 4 for aces). The others screen, circle or take other targets.
- **Mixed fleets:** the tactic is re-chosen when its key ships are gone. A battle line without large ships becomes wing
  pairs.

## Randomness: different every time, repeatable on demand

Every fight gets one **fight seed**. Normal play draws a fresh one at each start, so repeating the same encounter plays
out differently. Tests and developer runs set it. The server logs the seed, so an odd fight can be replayed.

Every ship derives its own random streams from the fight seed and its place in the setup: one each for
flight, targeting and shooting. The fleet commander has its own. Separate streams mean that an extra roll in one place
does not change the others.

| What varies | When | Amount (proposal) |
|---|---|---|
| Start position and heading | Fight start | Up to 40 U and 10 degrees, never overlapping |
| Fleet tactic | Fight start | Usual tactic 75%, a fitting alternative 25% |
| Pilot temperament: range, aggression, break-off point | Fight start | Up to 15% around the rank and doctrine values |
| Reaction delay | Each new threat | Up to 25% |
| Break direction, jink rhythm, side of an attack run | Each maneuver | Free choice among the sensible options |
| Target choice | Each review | Only between targets whose scores are within 10% |

Random never means erratic: it chooses between good options and never changes rank, hull or engine power. The Ashen get
no temperament, which makes them feel alien.

For repeatable tests, AI code takes random numbers only from these streams, never from the global generator, and breaks
ties by entity ID instead of by container order. The promise is the same result for the same seed on the same build;
different platforms may still drift apart through floating-point differences.

## Example: navy patrol against the player

A Federation patrol of one gunship and three fighters, led by a veteran:

1. The gunship advances to medium range. One fighter stays with it, two form a pair.
2. The pair attacks from two sides. The rookie in it goes straight in and breaks late.
3. The player follows the rookie. The gunship and the screening fighter turn on the player, because their friend is the
   one under threat.
4. The gunship, the leader, is destroyed. For a few seconds the fighters fight alone; then the best remaining pilot
   takes over.

## How it fits the code

| Part | Change |
|---|---|
| `CombatAi`, `CombatShip` | Add pilot rank, doctrine and number of targets |
| `CombatSetup`, `CombatSpec`, conquest `Plan` | Add the fight seed and the fleet tactic; `encodePlan`/`decodePlan` carry all new values |
| `World`, `BoardComputer`, `ShootingController` | Take their seeds from the fight seed instead of the entity ID |
| `ShootingController` | Accepts assigned targets instead of one preferred target; aiming stays as it is |
| `FleetShip` | Stores the pilot rank (save and network format) |
| Protocol, combat HUD | Send and show the rank of every ship |
| `FightTask` | Keeps its interface; runs a doctrine instead of one of three classes |
| `Squad`, `AiGroupTask` | Reused for the fleet commander; Conquest fleets join a squad |
| `Ship` | Exposes its real class; `ShipType` only knows Fighter and Cruiser |
| `ConquestCombatScenario` and its host | Choose rank and tactic from faction, role and notoriety |
| `data/ai/pilots.ini`, `doctrines.ini`, `tactics.ini` | New; all numbers above live here |
| Combat layer | Still knows nothing about factions; it receives a tactic name and modifiers |

The three older behaviors stay available for scripts, controlled duels and comparisons.

Automatically resolved battles ignore pilots today. Once rank matters, a fleet's average rank should be a factor there
too, otherwise the odds shown in the briefing are wrong.

## Steps

Each step can be played and measured on its own.

| # | Step | Result for the player |
|---|---|---|
| 0 | Fix the mirrored escape point; add the fight seed; record baseline duels | Fighters break away properly; no two fights are alike |
| 1 | Shared flight controller, avoidance, class doctrines, gun-based range | Ship classes feel different |
| 2 | Target scoring, several targets for large ships | Bombers hunt capitals, gunships protect, battleships fight off groups |
| 3 | Pilot ranks for enemies and captains, rank display | Easy and dangerous opponents, recognisable at a glance |
| 4 | Fleet commander with wing pairs, convoy and swarm | Fleets act together |
| 5 | Battle line, focus fire, hit and run, faction modifiers | Factions feel different |
| Later | Captain experience, target count from actual gunners, leaving a fight, orders for wingmen | |

## How we know it works

`ai-match` plays fixed seeds from both sides with **shooting skill held equal**, and reports how the ships flew next to
who won:

- The same seed gives the same fight twice; different seeds give different fights.
- Every class has its own flight signature: range, speed, time with the nose on the enemy, closing and leaving.
- Strength stays in the range of the older behaviors. It is watched, not maximised.
- Cargo ships run but stay within reach.
- A battleship facing six fighters engages up to four of them, a fighter one.
- Friends hardly ever come close to ramming each other.
- The AI of a large battle stays a small part of the simulation tick.

All table values are starting points for tuning.

## What differs from this concept

- **No limit on how many ships attack the player at once.** Ships prefer targets that fewer friends attack, but when the
  player is the only target everybody attacks. Holding back would look staged.
- **Faction modifiers** are limited to preferred range and how early damaged ships pull back.
- **Maneuvers unlocked by rank** are gradual: pursuit, dodging, precision and judgement grow with the rank. Drift turns,
  dragging an attacker to a wingman and attacks from cover do not exist.
- **Automatically resolved battles** and the odds in the briefing still ignore the pilots' ranks.
- **The combat HUD shows ranks of enemies only,** because it has no markers for friends. Captains show theirs in the bar
  and the hangar.

## Decisions

1. **Ships cannot leave a fight for now.** Damaged ships pull back behind their fleet and return; cargo ships keep their
   distance. Leaving needs an "escaped" result with rules for loot and bounties, and can come later.
2. **The captain's rank sets how wingmen fly.** Experience and ranking up follow in a later version.
3. **The rank is shown for every ship.**
4. **Every fight is random but seeded.**
5. **Large ships engage several targets,** later limited by their weapons officers (the existing Gunner role).
