How to play
===========

You can fly around, fight and destroy other ships or run a campaign.

## Flight plane

The shared flight plane is XZ at world Y = 0, with +Y up. Ships spawn on
that plane and level, preserving their heading rather than facing a fixed
direction. Combat still takes place freely in three dimensions.
Idle and travelling AI gradually return to the plane using their engines;
patrol and formation destinations use the plane. Combat AI is not leveled
or pulled back until it has left combat.

Your ship gently levels pitch and roll when you release rotation controls:
rotation starts slowly, builds speed, then eases to a stop as it reaches level.
Keyboard/gamepad rotation, mouse steering enabled with Space, and steering
by holding the right mouse button suspend leveling, including when the mouse
is centered. Your altitude is never automatically corrected.

## Controls
**F3** opens the virtual base: the same station screen as a campaign base, with
unlimited funds and every item of every tier on the shelf. Its **TRADE** and
**ARMOURY** tabs buy and fit guns, shields, reactors, thrusters, mods and rockets
for the practice fighter; the **TUNING** tab replaces the bar with live sliders for guns,
rockets, combat effects and the campaign map's effects (**MAP**: the sun's flares and sparks and the lightning in nebulae and storms, shown live on the map behind
a narrow panel). F3 also opens it over the campaign map; from another mode it enters the local weapon range.
The local simulation pauses while the base is open. **F3**, **U** or **Esc**
close it, and a changed fit restarts the range with it. Tuning edits apply live;
**SAVE** persists only the selected gun, rocket or effect group across
restart/reload. Unsaved edits are discarded on restart and do not change a remote
server. See the [virtual base guide](17_developer_tools.md#weapon-test-range).

Catalog guns come in two kinds. Drilling guns (heavy autocannon, railgun) keep
**PROPAGATION RADIUS**, **DEGREES** and **FRACTION**: leftover damage after a
destroyed voxel carries on to neighbours within that radius. Splash guns (plasma
mortar) and rockets use **SPLASH RADIUS** / **BLAST RADIUS**, **PROPAGATION
DEGREES** and **PENETRATION**. Their **CENTER DAMAGE** is the damage every voxel
within one cell of the impact takes (50 destroys a voxel and hurts its
neighbours); it falls to zero one cell beyond the radius (up to 6). Internally
the weapon deals a total shared over the whole splash, so raising the radius at
a fixed total lowers the centre damage the page shows, and the page also shows the
total and how many 50 HP voxels deep the shot digs. **PENETRATION** is the share
of a destroyed voxel's leftover damage that continues to the voxel behind it: 0%
only scars the surface, 100% tunnels. Hidden voxels only take what survivors in
front pass on. Radius zero hits only the first voxel, zero degrees drills
straight ahead and a wider angle craters. Damage is wasted when the hit leaves
part of the splash in open space.

In the tuning tab, **EFFECTS** opens the combat-effects editor. **Q/R** cycles the
ten guns, hull shield, spherical shield, and global controls; the shield/global
buttons jump directly to those groups. Drag a slider, or use **Up/Down** to
select it and **Left/Right** for fine adjustment. **RESET** resets only
the current group. The animated preview keeps running while the local game is
paused.
Effects edits apply live to this client's visuals, including existing
projectiles and later local scenarios. They do not change damage, projectile
speed, collision, shield charge, or another player's settings.
**SAVE** keeps only the current effect group across restart/reload;
reset restores authored defaults but does not save them automatically.
A zero master brightness hides the luminous voxel effects.
Set **CAMERA KICK** in global effects to zero to disable the optional visual
camera movement; gun recoil has a separate per-gun control. Neither affects aim.

The game opens on a main menu. **Conquest** offers **Singleplayer**, **Host game** and **Join game**: the host runs a lobby server on this machine (port 27802, or `VL_CONQUEST_PORT`) and waits there; guests choose Join game, which connects to `-join <host[:port]>` or `VL_JOIN_ADDRESS` (default 127.0.0.1); everybody in the lobby presses ENTER to ready up and the game starts when all are ready, continuing the campaign saved on the server (or a new one). Every pilot has a fleet, wallet and jobs of their own, remembered under `conquest.player` (the identity file next to the game), so a returning pilot finds their fleet again and a new pilot starts fresh. The world waits while any pilot is in a briefing or fight, or while *all* pilots are docked; the first pilot to undock restarts it, and a corner icon announces each change. A pilot whose fleet is routed returns home with the same ships badly damaged (docking repairs them) and loses cargo, captives, spare gear and rescued crew; the campaign is saved whenever somebody docks at a base, and the game ends when the host leaves. While another pilot fights, the others on the map are offered a choice: **7** take over a living wingman of that fleet, **8** watch, or **9** join with their own fleet if it is within half the fighter's detection range (losses then apply to the joiner's fleet; no loot is shared). The fight ends when one side is gone; a pilot who loses their flagship takes over a living wingman after two seconds and watches the rest only if none is left. **Conquest** forks a local server that simulates a live campaign on a top-down voxel solar-system map showing the sun and five planets on marked orbits. The map is one zoomable view: zoomed out (mouse wheel or +/-) only the sun and planets show, zooming in reveals stations, shipyards and moons; right-drag pans, C centres on your fleet. Other fleets are only detected within a range of your fleet, and larger fleets are seen from further away: they fade in between 100% and 75% of that range, get their marker at 75%, and at 50% hovering shows their composition and course (further out only faction and size class). The name of a planet or base stands on a dark plate with the banner of the faction that owns it, and fleets carry their emblem next to their ship count. A ring in the colour of its faction marks each fleet (yours is brighter); zoomed far out only its emblem and ship count remain. A pulsing mark with crossed blades shows a fight, with an occasional shot if it is close to you or under the mouse. Lightning flickers in nebulae and storms, for looks only; click a planet, station or moon to travel, press D at a station to dock (market, jobs, shipyard, hangar and armoury tabs: trade cargo, take jobs, buy and sell ships without a fleet limit, buy guns, shields, reactors and mods in the armoury (Mk I-II everywhere, Mk III at planets and stations, Mk IV only at military bases; Mk V-VI are never sold; any gun fits any mount, and each hull caps the tier it may carry per gear type, see doc/11_equipment_scaling_concept.md. Bases differ by type: trading hubs have the biggest commodity stock and most jobs but sell only civil hulls; shipyards sell the whole roster of their owner; military bases sell weapons and sometimes mods; planets sell a varied, mostly mid-tier range with a good chance of mods and lots of commodities; outposts are small. Tier 2-3 mods are fitted only at shipyards and military bases. Stock rotates every two years, and each base type breeds its own fleets, e.g. freighters from hubs and cruisers from military bases) and fit them per ship in the hangar, where each hull takes gear up to its own tier cap; mods are trade-offs such as Overcharge (2x damage above 50% energy) or Redline (3.5x damage, can break an energy core); Page Up/Down scrolls long lists; the sixth tab, the bar, hires crew: every ship needs a captain to undock and has stations for gunners, engineers, navigators and a tactician on larger hulls, which may stay empty, and you are one of the crew: assign yourself in the armoury (CREW button or a green crew voxel, which is where that person sits; destroying the voxel in a fight costs the ship what they do, see [crew stations and defeat](18_combat_ai_concept.md#crew-stations-and-defeat)) to the ship you want to fly, which becomes the flagship; hired crew take an open place at once or wait in the shared hold (one cargo space each, you take none) until assigned or unassigned in the armoury, where every crew voxel is a station of its own like a gun mount; whoever is at a station when it is destroyed is dead or injured, and the injured recover in the hold for five minutes and return to their station once it is repaired (a ship may undock without them, but one without a captain stays behind); your own ship is beaten when your voxel is destroyed, but you are never hurt and you fight on in one of your other ships; the people at intact stations of a lost ship are saved if the battle is won, while a lost battle puts its whole crew at risk; bought ships come without crew and sold ships' crew moves to the hold; each hire asks a signing fee now and a yearly wage (some crew sign cheaply but cost more per year, others the reverse; both are shown in the bar); crew earn a wage once per planetary year, one lap of HAVEN around the sun (5 minutes of map time, shown in the station header), paid at the next dock, and quit if the debt grows beyond three years of wages; beaten fleets can drop only gear and mods they carried and that survived the fight, and rescued crew), hover a fleet for its ships, task and destination, click it to sail up to it and choose Attack, Demand Cargo, Demand Ransom or Leave (keys 1/2/3/4); traders, miners and smugglers may give in (the odds rise with your fleet's strength; they open fire otherwise) and a robbed convoy is left alone for two minutes, while robbing a lawful one costs standing; jobs now also include Raid convoys (Outlaw issuers), Search and Destroy criminal fleets (lawful issuers) and Collect N goods, bought or looted; destroyed crews may be taken prisoner (3 hold units each, they escape if there is no room) and are ransomed in the market tab at their own faction's bases, at lawful bases if criminal, or at freeports; map speed 10 is the maxSpeed of the starting ship (swift) and covers one map unit in 10 s (0.1 units/s); a fleet sails at the maxSpeed of its slowest ship relative to that (minus a small penalty per extra ship), so crossing the whole system takes about 5 minutes; planets spin and dock on their sunward side (fleets land at that dock, not the centre); and dock at bases for a few seconds (progress bar) before disappearing until they undock; meet hostile fleets and press ENTER to fight them or R to retreat. Every base belongs to a faction (nine: the Federation, Alliance, Union, Kingdom, Trade Federation, Bounty Hunters, Rogues, Syndicate and Ashen, with their sub-factions); you start in a Federation fighter and each shipyard sells the ships of its owner; fleets patrol between bases, hostile owners refuse docking, and secret bases only appear when you fly close. Derelict cruisers drift in the dark and only show when you fly near: sail to one and press S to salvage it once for a Mk V gun and shield, a mod and scrap money. Press T at a station or moon of another faction to storm it with your whole fleet against its fleets and garrison (you lose ships, and standing with the owner drops sharply). A base you take pays you its yearly tax (400 credits for a station, 150 for a moon, paid at the start of each planetary year), keeps selling its former owner's goods, and its former owner marches to take it back once hostile to you. The world has a life of its own: raiders hit other factions' fleets (shown in the news at the top), a faction that has been raided a few times sends its navy to strike the raiders' base, and the Federation and Alliance drift into wars in which fleets march on enemy bases and capture them; ownership changes are visible on the map; factions pay for replacement fleets from a treasury that their bases fill (a broke faction rebuilds slowly and makes peace). The campaign is saved to `conquest.sav` while you play and when you leave, and the world makes up (up to ten minutes of) the time you were away when you continue; delete the file for a new campaign (set `VL_CONQUEST_SAVE=off` or to another path to change that). A rough living economy runs under the map (nine goods, a step every 25 s, no per-item accounting): bases produce, need and process goods, trader, miner and smuggler convoys carry them, and a base cut off from supply (a blockade of armed hostile fleets idling near it for 75 s, or lost convoys) gets short of goods. Prices rise with scarcity (red with an arrow and a percentage in the market, with a cause overlay for the selected good) and fall with a glut; strained shipyards and military bases also lose the best hulls and Mk III-IV gear (a banner on the shipyard and armoury tabs says why). Traders and police respond first; the military only after about ten minutes of sustained pressure, free ports included. Pressure brings Break Blockade and Escort jobs, pays relief Collect/Deliver jobs more, and fleets with a high notoriety carry bounties. Contraband (Smugglers carry it, lawful bases confiscate and fine it when you dock) pays triple at lawful bases. Key 5 in a contact menu scans a fleet's cargo within close range; hovering a fleet shows its cargo only at short range. In the bar, **N** (or the VIEW button) cycles crew, NEWS for the base and the system, and a PRESSURE MAP of the surroundings. Fights between AI fleets play out live (about every half second each side takes damage until one fleet is destroyed; losers are lost), and armed fleets passing by can join either side at any time, escorts first. An **Escort** job spawns the convoy outside the base: it waits 3 minutes (a timer is shown), you fly to it, click it and choose ESCORT (key 1); it then sails to the destination and you must stay close (falling behind for 45 s aborts the mission). Pay arrives automatically on arrival, and popups announce started, aborted, failed and completed missions. The world only pauses while every connected player is docked or in a fight. Press F for your standing with each faction: trading and deliveries raise it, kills lower it, and prices follow it. **Scenarios** offers the
combat test scenarios (skirmish, shield range, large combat, AI comparison and weapon range),
without requiring a server. Selecting a scenario starts a fresh instance;
**Resume** returns to the current mode, **End combat** (only during a Conquest fight) leaves the fight and counts the enemy as defeated, **Settings** changes preferences, and
**Exit** closes the game. Use arrows or Tab and Enter, or the mouse. Esc opens
the menu during gameplay, returns from a submenu, or resumes the current mode.
Local scenarios pause in the menu. The online simulation continues while the
menu or a local scenario is open; your remote flight and firing are neutralized.
Connection information appears at the bottom, and a disconnected server does
not interrupt a local scenario.

For Conquest multiplayer, edit **Server address** before choosing **Join game**.
It accepts a hostname or IPv4 address, optionally followed by `:port`. Its initial
value comes from `-join`, then `VL_JOIN_ADDRESS`, or defaults to `127.0.0.1`;
edits last for the current session. Enter commits, Escape cancels, and Tab
commits and moves focus. The current font does not support Unicode or IME input.

In the campaign, **renown** sets how large a fleet you can lead. Destroyed ships, finished jobs and
taken bases earn it, and it is never lost. Each ship takes some of your command (a light fighter 1, a corvette 8, a
battleship 25); the station header shows COMMAND used/available and the shipyard your renown. A ship
beyond your command stays in the hangar, and the yard does not sell a hull that is too big for you.
Military bases, pirate yards and the planets of the great powers are guarded by battleships: strong
enemies, and the source of the best gear. Mods need gear of Mk III, rare ones of Mk V.
A gun or rocket launcher takes one mod, once you have bought its mod slot in the hangar.

Conquest saves the campaign as it advances and when a pilot docks. Relaunching
and choosing Conquest continues that saved world.

Choose **start game** in VS Code to build and
launch the menu. The [browser build](3_buildinstructions.md#browser-build)
also runs local browser play without a hosted server; click the game to
focus its controls. Browser saves belong to the site's local storage.
At a base, **Enter / H** opens the branching sector map.
Click a connected node or use the arrow keys to select it, then **TRAVEL / Enter**
confirms your destination. Every surviving co-op pilot must confirm; changing the shared
destination resets all readiness. **Esc** returns to the base from its map.

The route has ten intermediate depths and a finale at depth 11, with bases
available at depths 2, 4, 7 and 9. Attack nodes contain a Raider Patrol
(100 base credits), Debris Crossfire (150), or Fortified Blockade (200),
with different enemies, formations, and destructible
cover. Each sortie announces its name and objective across the HUD for a few
seconds. Each sortie randomly picks one of the cover layouts suited to the
level (open space, an asteroid field, an asteroid belt, a debris cluster, or a
huge derelict hulk), and its asteroids and wreckage are generated fresh; use
them to break line of fire. Enemies start out of range and hold position until you
close to about 900 units (1.5× the Pulse Repeater's range) or hit one, then the
whole squad engages. Enemy threat and counts increase with depth and surviving
pilots, not your current build. All fresh loadouts support five-second firing bursts.
Victory banks 50 + 10 x depth credits and displays three random personal loot
cards. Surviving attached gun mounts have a 12% recovery chance per equipped
gun; intact shield/energy generators each have a 15% chance. Destroyed modules
cannot yield equipment. Recovered generators grant up to two shield/reactor
stacks; generic salvage grants one. Upgrade and credit salvage fills the remaining choices;
a credit card is always available. Click **CLAIM**, use **1 / 2 / 3**, or select with
**Left/Right** and press **Enter**. Upgrades add 15% gun damage or 20% shield
capacity, or 25% weapon-energy capacity and regeneration per stack against base
values, including later refits. Each category allows six stacks. Capacity
upgrades retain the current charge fraction. All survivors must choose before
returning to the **map**. Shield stacks reduce gun energy cost by 10% each
(up to 40%) while shields are at least 90% charged.
Base nodes offer a shop, free shield and energy refills,
and paid repairs (the repair button). Only missing voxels persist across combat
missions until repaired at a base. Surviving voxels recover all HP for free after
each fight; partial HP damage is not saved in checkpoints or charged for repairs.
Repair rebuilds missing hull, engines and generators, and restores destroyed
mounts with their last fitted weapons. Each missing hull voxel costs
**1 CR**; an armed mount instead costs **half
its weapon's buy price**, rounded down. Empty mounts use the hull voxel price.
The displayed quote covers all repairs; unaffordable repairs change nothing.
**?** nodes offer derelict salvage
or an optional fight. The map previews the signal, known opposition, and reward.
In **Distress Call**, a friendly **WINGMAN** fights alongside you. Clear the
raiders to finish; a surviving wingman adds **75 CR** to the encounter's credit
offer, on top of depth scaling. Losing it forfeits only that bonus. The wingman
leaves after the fight and never replaces or revives a player.
Follow the links toward the final attack; visited nodes cannot be
replayed. At close range **G** marks a shield generator, **E** an energy
generator and **o** a gun
mount. Weaken the shield, then aim manually at a module: destroying a gun mount
removes its weapon; each destroyed generator removes its equal share of both
shield capacity and charge. Destroy all generators to disable the shield.
Each destroyed energy generator removes an equal share of weapon capacity and
regeneration. Losing every reactor disables firing. Generators and gun mounts
occupy separate voxels. Clearing the finale and choosing salvage opens the victory
debrief. Solo death or a party wipe opens the defeat debrief. **NEW RUN / Enter**
resets ships, credits, inventory, equipment, upgrades, statistics, and the map
without reconnecting; every connected co-op pilot must confirm. Settings persist.
There are **no revives**: dead pilots spectate for the rest of the run, including
base visits. They receive no rewards and cannot shop or confirm travel, but
can join everyone in the next fresh run.

At a Conquest base, the tab bar switches between Trade, Jobs, Shipyard, Armoury
and Bar (keys 1-5). **Trade** is the Bannerlord-style screen: the vendor's wares on
the left, your hold on the right, filtered by Commodities, Weapons, Rockets /
Equipment and Pilots (Left/Right). Left click moves one unit across, right click
ten; the bottom bar shows what you buy and sell, the balance and the hold after the
trade, and Confirm (Enter) settles it, Reset (Backspace) clears it. Cargo space: a
commodity or captured pilot takes 1, a gun 1/10, rockets, reactor, shield and
thruster parts and mods 1/50. Goods handed to you for a delivery job belong to the
customer and cannot be sold, and a base does not buy the goods it is paying you to
collect. **ABANDON** in the jobs tab (two clicks) gives up an accepted job. **FLY** in
the shipyard, or **FLY THIS SHIP** in the armoury, moves you to another of your ships.
The **Armoury** draws the selected ship as
transparent voxels with the special voxels coloured. Click a numbered mount to
list the guns and mods that fit; click shield, energy or thruster voxels (or the
buttons below) to assign parts from your hold with a slider capped at the voxel
count, so tiers can be mixed and replaced parts go back into the hold. A rocket
launcher holds 50 spaces of rockets (a barrage rocket takes 1, the strongest 5)
that are loaded the same way. See doc/13_inventory_concept.md.

On the map, **Space** or the **1X / 3X / 6X** buttons fast-forward while you sail
a course in singleplayer; the arrival time is shown, and a hostile fleet nearby ends
it. The
labels of accepted jobs can be clicked to set course. The briefing and the report
after a fight react only to their buttons and keys, not to a click elsewhere.

A fight looks like the place on the map it happens at. Nebulae, ion storms and anomalies
surround it with clouds and lightning, asteroid and debris fields with drifting rocks or
wreckage, and nearby planets, moons, stations and the sun stand in the distance, out of
reach. Clouds and lightning are for looks only. In asteroid belts, rings and debris fields
there is also cover to hide behind, and now and then in open space too. Large
ships carry far more energy than they recharge, so they cannot fire every gun forever.

Conquest fights use a unified combat HUD. Every enemy has red corner brackets
(an arrow on the screen edge when off screen); the selected enemy has larger
amber brackets or arrow, a name/distance label and the lead ghost for aiming.
The bottom-left list shows enemies by distance with hull bars, the bottom-right
panel renders the selected enemy's ship in role colours (red voxels are already
destroyed) with hull and shield, and the bottom-centre bars show your shield,
hull and weapon energy. **Tab / Shift+Tab** cycles the target, **T** targets
the enemy nearest the crosshair, **L** and **V** minimize the list and the
ship panel, **B** switches the panel between the target and your own ship. A
destroyed target passes the selection to the nearest remaining enemy. Green markers
show your wingmen.

* W,A,S,D - direction
* Left Mouse - fire toward the crosshair (within the guns' aiming limits);
  mouse aiming is independent of ship steering in solo and co-op.
  Empty-space fire converges at the shortest equipped gun range; a nearer
  voxel under the crosshair takes priority, excluding your own ship. Gun
  limits, obstacles, projectile lifetime, and movement may prevent a hit.
  To hit a moving enemy, pick the part of the ship you want to hit. Every gun
  then computes its own lead to that voxel, so guns of different projectile
  speeds all meet it; guns that cannot reach it hold fire. Cyan brackets around
  the crosshair show that a voxel is picked. **Settings > Gun aiming** chooses how:
  - **Lead ghost** (default): a cyan outline of the selected target shows where
    your shots will meet it, including its turn. Aim at a part of the outline to
    hit that part of the ship.
  - **Aim at ship**: point at the ship itself, selected or not, and the guns
    lead for you.
  Aiming slightly beside the hull still counts (`gameplay.aimMargin`, degrees).
  Sudden changes of course can still make a shot miss. The first run's
  opening attack also shows a lead-alignment prompt and an energy reminder.
* Right Mouse - click to select target / hold to change direction
* M - market at a base; free mouse cursor during flight
* Space - change to fight controls
* Q, E - roll
* R - Rocket: tap or hold to fire from the ship's rocket launcher (Conquest). It fires the first eligible stack in the bay order, works without a target (unguided), and every rocket type has its own cooldown. The HUD shows rockets left and the launcher recovery.
* Esc - equipment/map back at a base; otherwise main menu / resume
* Tab - cycle combat targets; Shift+Tab cycles in reverse
* P - Pause/resume a local scenario via the main menu (standalone shortcuts use the legacy pause)
* F6 loads the local skirmish scenario; F7 loads the shield range

The legacy mission/developer overlay opens with a usable cursor. For developer
overlays, press M to free the cursor. Drag the panel header to move it, drag its lower-right
corner to resize it, and use - to minimize or restore it. X closes the panel
and releases flight control. Drag/resize/minimize controls apply to the legacy
mission/developer overlays, not the fixed station/equipment screens.

**Unlimited funds (Conquest)** in Settings makes every Conquest purchase free. Invulnerability also applies to Conquest fights.

Player invulnerability is **Off** by default. Open **Esc > Settings >
Invulnerability** to toggle it, including during a mission. It prevents shield
and hull damage to your own pilot on the authoritative server, not enemies or
other pilots. Choose **Save settings** to keep the preference across launches
(on macOS, in `~/.voxellancer/settings.ini`). Disabling it restores normal combat damage;
it does not repair previously damaged hull.

You can configure the controls as you want. The instructions are currently only displayed in the console.

* F10 start gamepad/joystick configuration
* F11 start keyboard configuration

only for debugging:
* T - show active leafs of worldtree
* F8 - reload shader and configs
* F9 - world status information
* 1-9 - show framebuffer
* F - toggle flycam

## Commandline parameters

	Usage: voxellancer [-fullscreen] [-stereo] [-server-preview | -local-singleplayer | -multiplayer-client] [-benchmark-large-combat]

	  -fullscreen  fullscreen mode
	  -stereo      stereo rendering
	  -nointro     skip the intro
	  -mute        start without any sound; saved settings stay as they are
	  -server-preview  connect to a local authoritative server
	  -multiplayer-client  connect to the server on 127.0.0.1:27801
	  -local-singleplayer  start a local authoritative battle server (or benchmark)
	  -scenario <name>  start shield-showcase, ai-comparison, weapon-range, or
	                   biome-<name> (a skirmish in a biome of data/campaign/biomes.ini,
	                   e.g. biome-nebula)
	  -benchmark-large-combat  benchmark the server-side 800-ship battle
	  -benchmark-run-id <id>   group server and client reports
	  -benchmark-client-id <id> identify a graphical client report

## Server and benchmark commands

The VS Code **start game** task builds the client and local server and opens
the main menu. Multiplayer and benchmark commands remain available through the
[build and run harness](3_buildinstructions.md#build-test-and-run-harness).

The frame rate is hidden; set `showfps = true` under `[vfx]` in `data/config.ini` to
show it. `filllight` there sets how much light falls on the dark side of ships.

Settings offers VSync, antialiasing (SSAA / FXAA / Off), the flight HUD,
invulnerability, independent Music/Sound effects switches, and shield shape
(sphere by default, or hull). Shield shape applies to shielded ships in the
next local scenario; it does not add shields to
unshielded ships. Remote servers choose their own setting. Spherical shields
have a voxel-grid visual shell and a spherical collision boundary. Impacts and
continued thrust at the boundary damage shields; once a shield breaks, the
other ship can reach the hull.
Effects includes
weapons, engines, explosions, and combat cues, not spoken mission dialogue.
There is currently no background music track. Audio changes affect existing
and future sounds without losing their configured volume on unmute.
**Save settings** writes these preferences to `settings.ini` in the user
configuration directory (browser: site-local IndexedDB). It does not save
unsaved gun/effect edits; use their own save buttons. Configuration edits and
resets are never persisted automatically; browser save feedback waits for the
storage write to complete. Clearing browser site data removes saved settings.
The generated Voxellancer Flight font replaces voxel letters throughout the UI.

The seeded large-combat workload contains 400 AI ships per team. The server
advances exactly 1,800 intervals after all target clients connect. Client frame
recording begins on the first started-world snapshot, so its observed tick span
may be slightly shorter. Reports in
`benchmark-results\` use a shared run ID and explicit roles: one server report,
one `client-1` report, and one `client-2` report for multiplayer runs. Server
profiles include simulation, network polling, snapshot building, interest
filtering, delta construction, encoding, packet queue timings, and per-client
traffic. Client profiles include frame phases, network polling, snapshot
sampling, input prediction, replica updates, and GPU timings when supported.
Reports retain aligned per-interval/frame timings and p50/p95/p99/max summaries.
Nested timings overlap; server tick and client frame durations measure different
work and should not be summed or compared as equivalent.
