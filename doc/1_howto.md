How to play
===========

You can fly around, fight and destroy other ships or do missions.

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
For weapon balancing, **F2** opens the developer console on live stat sliders for guns (**K** switches to rockets and back); **T** opens the armory. All ten guns are available for free fitting. From Contracts this
enters the local weapon range without changing the saved contract run.
The local simulation pauses while the console is open. Edits apply live;
**SAVE GUN** persists only the selected gun across restart/reload.
Unsaved edits are discarded on restart and do not change a remote server. See the
[developer armory guide](../README.md#weapon-test-range).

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

Inside that console, **E** opens the combat-effects editor. **Q/R** cycles the
ten guns, hull shield, spherical shield, and global controls; the shield/global
buttons jump directly to those groups. Drag a slider, or use **Up/Down** to
select it and **Left/Right** for fine adjustment. **RESET EFFECT** resets only
the current group. The animated preview keeps running while the local game is
paused. **Esc** returns to the armory; **F2** closes the console.
Effects edits apply live to this client's visuals, including existing
projectiles and returning to Contracts. They do not change damage, projectile
speed, collision, shield charge, or another player's settings.
**SAVE EFFECT** keeps only the current effect group across restart/reload;
reset restores authored defaults but does not save them automatically.
A zero master brightness hides the luminous voxel effects.
Set **CAMERA KICK** in global effects to zero to disable the optional visual
camera movement; gun recoil has a separate per-gun control. Neither affects aim.

The game opens on a main menu. **Contracts** and **Conquest** first ask for
**Singleplayer** or **Multiplayer**; Singleplayer starts a local server process and
connects to it (Contracts multiplayer is not available yet). **Conquest** also offers **Host game** and **Join game**: the host runs a lobby server on this machine (port 27802, or `VL_CONQUEST_PORT`) and waits there; guests choose Join game, which connects to `-join <host[:port]>` or `VL_JOIN_ADDRESS` (default 127.0.0.1); everybody in the lobby presses ENTER to ready up and the game starts when all are ready, continuing the campaign saved on the server (or a new one). Every pilot has a fleet, wallet and jobs of their own, remembered under `conquest.player` (the identity file next to the game), so a returning pilot finds their fleet again and a new pilot starts fresh. The world waits while any pilot is in a briefing or fight, or while *all* pilots are docked; the first pilot to undock restarts it, and a corner icon announces each change. A pilot whose fleet is routed returns home with the same ships badly damaged (docking repairs them) and loses cargo, captives, spare gear and rescued crew; the campaign is saved whenever somebody docks at a base, and the game ends when the host leaves. While another pilot fights, the others on the map are offered a choice: **7** take over a living wingman of that fleet, **8** watch, or **9** join with their own fleet if it is within half the fighter's detection range (losses then apply to the joiner's fleet; no loot is shared). The fight ends when the fighter's flagship or all hostiles are gone. **Contracts** enters the station/mission/shop loop once pilot
assignment and initial world/contract state arrive. **Conquest** forks a local server that simulates a live campaign on a top-down voxel solar-system map showing the sun and five planets on marked orbits. The map is one zoomable view: zoomed out (mouse wheel or +/-) only the sun and planets show, zooming in reveals stations, shipyards and moons; right-drag pans, C centres on your fleet. Other fleets are only detected within a range of your fleet, and larger fleets are seen from further away: they fade in between 100% and 75% of that range, get their marker at 75%, and at 50% hovering shows their composition and course (further out only faction and size class). Engine exhaust, the sun's corona and tracers and hit bursts of fleets locked in a fight are drawn on the map; click a planet, station or moon to travel, press D at a station to dock (market, jobs, shipyard, hangar and armoury tabs: trade cargo, take jobs, buy and sell ships without a fleet limit, buy guns, shields, reactors and mods in the armoury (Mk I-II everywhere, Mk III at planets and stations, Mk IV only at military bases; Mk V is never sold. Bases differ by type: trading hubs have the biggest commodity stock and most jobs but sell only civil hulls; shipyards sell the whole roster and alone refit hulls; military bases sell weapons and sometimes mods; planets sell a varied, mostly mid-tier range with a good chance of mods and lots of commodities; outposts are small. Tier 2-3 mods are fitted only at shipyards and military bases. Stock rotates every two years, and each base type breeds its own fleets, e.g. freighters from hubs and cruisers from military bases) and fit them per ship in the hangar, where R refits the hull to a higher grade that carries higher Mk gear and a bigger power budget; mods are trade-offs such as Overcharge (2x damage above 50% energy) or Redline (3.5x damage, can break an energy core); Page Up/Down scrolls long lists; the sixth tab, the bar, hires crew: every ship except your flagship needs a captain to leave the hangar, larger hulls want gunners, engineers, navigators and a tactician whose absence weakens guns, energy, shields, map speed or auto-resolve; each hire asks a signing fee now and a yearly wage (some crew sign cheaply but cost more per year, others the reverse; both are shown in the bar); crew earn a wage once per planetary year, one lap of HAVEN around the sun (5 minutes of map time, shown in the station header), paid at the next dock, and quit if the debt grows beyond three years of wages; beaten fleets can drop only gear and mods they carried and that survived the fight, and rescued crew), hover a fleet for its ships, task and destination, click it to sail up to it and choose Attack, Demand Cargo, Demand Ransom or Leave (keys 1/2/3/4); traders, miners and smugglers may give in (the odds rise with your fleet's strength; they open fire otherwise) and a robbed convoy is left alone for two minutes, while robbing a lawful one costs standing; jobs now also include Raid convoys (Outlaw issuers), Search and Destroy criminal fleets (lawful issuers) and Collect N goods, bought or looted; destroyed crews may be taken prisoner (3 hold units each, they escape if there is no room) and are ransomed in the market tab at their own faction's bases, at lawful bases if criminal, or at freeports; fleets move slowly, the larger and heavier the slower, and dock at bases for a few seconds (progress bar) before disappearing until they undock; meet hostile fleets and press ENTER to fight them or R to retreat. Every base belongs to a faction (the Terran Confederation, the Frontier Alliance, the Outlaws and their sub-factions); you start in a Confederation fighter and each shipyard sells the ships of its owner; fleets patrol between bases, hostile owners refuse docking, and secret bases only appear when you fly close. Derelict cruisers drift in the dark and only show when you fly near: sail to one and press S to salvage it once for a Mk V gun and shield, a mod and scrap money. Press T at a station or moon of another faction to storm it with your whole fleet against its fleets and garrison (you lose ships, and standing with the owner drops sharply). A base you take pays you its yearly tax (400 credits for a station, 150 for a moon, paid at the start of each planetary year), refits hulls for free, keeps selling its former owner's goods, and its former owner marches to take it back once hostile to you. The world has a life of its own: raiders hit other factions' fleets (shown in the news at the top), a faction that has been raided a few times sends its navy to strike the raiders' base, and the Confederation and Alliance drift into wars in which fleets march on enemy bases and capture them; ownership changes are visible on the map; factions pay for replacement fleets from a treasury that their bases fill (a broke faction rebuilds slowly and makes peace). The campaign is saved to `conquest.sav` while you play and when you leave, and the world makes up (up to ten minutes of) the time you were away when you continue; delete the file for a new campaign (set `VL_CONQUEST_SAVE=off` or to another path to change that). A rough living economy runs under the map (nine goods, a step every 25 s, no per-item accounting): bases produce, need and process goods, trader, miner and smuggler convoys carry them, and a base cut off from supply (a blockade of armed hostile fleets idling near it for 75 s, or lost convoys) gets short of goods. Prices rise with scarcity (red with an arrow and a percentage in the market, with a cause overlay for the selected good) and fall with a glut; strained shipyards and military bases also lose the best hulls and Mk III-IV gear (a banner on the shipyard and armoury tabs says why). Traders and police respond first; the military only after about ten minutes of sustained pressure, free ports included. Pressure brings Break Blockade and Escort jobs, pays relief Collect/Deliver jobs more, and fleets with a high notoriety carry bounties. Contraband (Smugglers carry it, lawful bases confiscate and fine it when you dock) pays triple at lawful bases. Key 5 in a contact menu scans a fleet's cargo within close range; hovering a fleet shows its cargo only at short range. In the bar, **N** (or the VIEW button) cycles crew, NEWS for the base and the system, and a PRESSURE MAP of the surroundings. Fights between AI fleets play out live (about every half second each side takes damage until one fleet is destroyed; losers are lost), and armed fleets passing by can join either side at any time, escorts first. An **Escort** job spawns the convoy outside the base: it waits 3 minutes (a timer is shown), you fly to it, click it and choose ESCORT (key 1); it then sails to the destination and you must stay close (falling behind for 45 s aborts the mission). Pay arrives automatically on arrival, and popups announce started, aborted, failed and completed missions. The world only pauses while every connected player is docked or in a fight. Press F for your standing with each faction: trading and deliveries raise it, kills lower it, and prices follow it. **Scenarios** offers the
legacy and test scenarios, including the weapon range and AI comparison,
without requiring a server. Selecting a scenario starts a fresh instance;
**Resume** returns to the current mode, **Settings** changes preferences, and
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

Local solo contracts save automatically when you arrive at a base (including
the starting station) and when you confirm travel out of it. You can quit
anywhere. After relaunching, choose **Contracts** to return to the last saved base.
A departure checkpoint keeps your purchases, repairs, loadout, and chosen
destination; confirm travel again when ready. Changes after the latest
checkpoint, including combat and salvage before the next base, are lost.
Co-op runs do not use this checkpoint.

Choose **start game** in VS Code to build and
launch the menu. The [browser build](3_buildinstructions.md#browser-build)
also runs solo contracts locally, without a hosted server; click the game to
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

At bases, a tab bar (Overview, Armory, Market, Shields, Route, Bar) switches
sections with one click, the credit balance sits in the header, and primary
actions (buy, fit, repair, travel) are filled in the accent colour. The overview highlights sections on hover: **A/E** opens Armory,
**M** opens Market, **B** opens Bar, and **H** opens Hangar. Gambling in the
bar is not implemented. The Armory ship screen shows missing voxels as **red
ghost outlines**, with a missing-voxel count; repaired voxels return to the
normal hull outline. Missing weapon mounts cannot be fitted until rebuilt.
In the market, click **BUY** or press **Enter** to
store the current personal random gun offer. Select a stored weapon and click
**SELL** or press **S** to sell one for half its catalog price, rounded down.
Fitted weapons cannot be sold. **N** opens shield builds. Use **1/2/3**, **Left/Right**, or click to select
Balanced Mk2, Bulwark, or Flux, then **Enter / Buy and Equip** to purchase.
Balanced costs 100 credits; Bulwark and Flux cost 150.
**4/5/6** buy reactor/payload/shield upgrades in this panel,
for 75 + 25 x existing stacks credits. TP shows build strength; a starter has
6 TP, with an intended late-run build of 18-24 TP.
The old shield is replaced without a refund; **N** or **Esc** returns to the base. Only one gun may be
bought per base visit (100–200 credits); reaching another base
refreshes the offer. Fighting alone does not reopen a sold offer.
In the armory, click a numbered mount on the hollow ship, select a stored
weapon, then **FIT WEAPON / Enter**. The replaced weapon goes back to inventory.
**Left/Right** selects mounts, **Up/Down** selects inventory, and **Q/R** rotates
the preview. **Esc** returns to station services. Inventory lists only stored
weapons. Weapon cards compare
velocity, range, shield, armor, and normal-block damage; splash/volley values are
totals, including your run's damage bonus. Cards also show energy per shot.
Inventory and fitted weapons last only for this run.
**Tab** toggles the station/objective panel; **HIDE** closes station services.
Hiding it at
the base does not launch: press Enter to open the map. **O** restores the
station/objective panel. See the [contract guide](../README.md#station-contracts-first-progression-slice)
for local co-op startup and current limitations.

The starter ship has five weapon mounts, two fitted with Pulse I guns. The
reactor recharges while you fire, so both guns can fire nonstop. An identical
starter shield breaks after about five seconds of that fire when all shots hit.
The flight HUD shows **shield HP** on the left and **weapon energy** on the
right, including shield recharge countdowns. The starter has 100 energy,
recovering 40/s at all times; reactor upgrades improve both. Stronger guns and extra mounts can spend faster
than that; an unaffordable gun does not fire until the reserve recovers.
Scatter spends once for the whole volley. Active shields recharge after their
build's hit delay. Broken shields require at least five seconds without damage
to the ship; further hull hits restart that wait.
Bulwark favors capacity, Flux favors recovery, and Balanced sits between them.
Bases refill both reserves for free; hull repair is a separate purchase. These meters follow
the HUD visibility setting and are hidden for dead spectators. Prototype
invulnerability must be turned off in Settings to take shield or hull damage.

Contract enemies have orange-red brackets and an **ENEMY** label. Their
distance is shown in world units (**U**). Look toward the screen-edge indicator
for an off-screen enemy; **ENEMY BEHIND** means you need to turn around. Your
co-op partners are never marked as enemies. Turning Flight HUD off also hides
these markers. Enemy marking identifies a contact; it does not auto-lock guns.

Conquest fights use a unified combat HUD. Every enemy has red corner brackets
(an arrow on the screen edge when off screen); the selected enemy has larger
amber brackets or arrow, a name/distance label and the lead cue for aiming.
The bottom-left list shows enemies by distance with hull bars, the bottom-right
panel renders the selected enemy's ship in role colours (red voxels are already
destroyed) with hull and shield, and the bottom-centre bars show your shield,
hull and weapon energy. **Tab / Shift+Tab** cycles the target, **T** targets
the enemy nearest the crosshair, **L** and **V** minimize the list and the
ship panel, **B** switches the panel between the target and your own ship. A
destroyed target passes the selection to the nearest remaining enemy.

* W,A,S,D - direction
* Left Mouse - fire toward the crosshair (within the guns' aiming limits);
  mouse aiming is independent of ship steering in solo and co-op.
  Empty-space fire converges at the shortest equipped gun range; a nearer
  voxel under the crosshair takes priority, excluding your own ship. Gun
  limits, obstacles, projectile lifetime, and movement may prevent a hit.
  Otherwise, line up the lead marker before firing and each gun will lead the target
  independently. Standalone scenarios show the marker for your selected
  target; networked contracts show a cyan `+` for the enemy lead point
  nearest the crosshair, changing to `(+)` when lined up. The cue aims near the
  center of mass at a surviving hull voxel; sudden movement or rotation can
  still make a shot miss. The first run's
  opening attack also shows a lead-alignment prompt and an energy reminder.
* Right Mouse - click to select target / hold to change direction
* M - market at a base; free mouse cursor during flight
* Space - change to fight controls
* Q, E - roll
* R - Rocket: tap or hold to fire from the ship's rocket launcher (Conquest). It fires the first eligible stack in the bay order, works without a target (unguided), and every rocket type has its own cooldown. The HUD shows rockets left and the launcher recovery.
* Esc - equipment/map back at a base; otherwise main menu / resume
* Tab - show/hide the contract panel and switch between cursor and flight control
* P - Pause/resume a local scenario via the main menu (standalone shortcuts use the legacy pause)
* F1-F7 change local scenarios; F7 loads the shield showcase

The station panel opens with a usable cursor. Tab also frees the cursor when
opening the contract panel in flight. For other developer overlays, press M
to free the cursor. Drag the panel header to move it, drag its lower-right
corner to resize it, and use - to minimize or restore it. X closes the panel
and releases flight control. Drag/resize/minimize controls apply to the legacy
mission/developer overlays, not the fixed station/equipment screens.

**Unlimited funds (Conquest)** in Settings makes every Conquest purchase free. Invulnerability also applies to Conquest fights.

Player invulnerability is **On** by default for testing. Open **Esc > Settings >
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
	  -server-preview  connect to a local authoritative server
	  -multiplayer-client  connect to the server on 127.0.0.1:27801
	  -local-singleplayer  start a local authoritative contracts server (or benchmark)
	  -scenario contracts  open the contracts main menu (also the default)
	  -benchmark-large-combat  benchmark the server-side 800-ship battle
	  -benchmark-run-id <id>   group server and client reports
	  -benchmark-client-id <id> identify a graphical client report

## Server and benchmark commands

The VS Code **start game** task builds the client and local server and opens
the main menu. Multiplayer and benchmark commands remain available through the
[build and run harness](3_buildinstructions.md#build-test-and-run-harness).

Settings offers VSync, antialiasing (SSAA / FXAA / Off), the flight HUD,
invulnerability, independent Music/Sound effects switches, and shield shape
(sphere by default, or hull). Shield shape applies to shielded ships in the
next local scenario or solo Contracts sortie; it does not add shields to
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
