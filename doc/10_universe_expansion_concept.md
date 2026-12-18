# Universe expansion concept

**Status: concept and to-do list. Nothing here is implemented.** Source and tests
remain authoritative; numbers are starting points for balance playtests.

The Conquest campaign currently has 5 planets (outermost orbit radius 0.97 × 2.0
stretch ≈ 1.94 map units), ~16 bases, 3 major factions (Confederation, Alliance,
Outlaws with 4 sub factions) and a 30-hull roster (10 per major faction). This
concept grows it into 8 planets over ~7 map units, ~53 dockable bases, 9 major
factions, 8 biomes and an 18-class, tiered ship roster.

Reference: Freelancer's vessel classes (light/heavy/very heavy fighter, freighter,
gunboat, cruiser, battleship). The fandom wiki is behind a Cloudflare challenge
for scripted requests, so the page was pasted in by the user (light and heavy
fighters, very heavy fighters, freighters). Section 5.5 calibrates the roster
against it.

Faction names are plain and descriptive: Confederation, Alliance, Science Union,
Kingdom (good); Trade Federation, Bounty Hunters (neutral); Rogues, Syndicate,
Ashen (evil). Decisions taken so far are listed in section 9.

## 1. Player goals

- A trip to the rim is a journey: inner space is safe and familiar, the far
  planets are dangerous, rich and politically different.
- Every dock has a reason to be visited (a ship, a gun, a cheap good, a faction
  service). The player learns *where to go for what*.
- Regions feel different: nebulas hide things, fields slow or hurt ships.
- Factions feel different, and the political map changes over a campaign (wars,
  ceasefires, conquered bases) within fixed rules for neutrals and aliens.

## 2. Map

### 2.1 Scale

- Planet orbit radius (x, with y = x / 2 as today): **0.7 → 7.0**, i.e. the
  farthest planet is ≈ 3.6 × the current maximum (1.94).
- `MapHalfWidth/Height` (2.3 / 1.1) become a larger world extent; the map view
  needs pan and zoom-to-fit, and the world must not clamp fleets to the old box.
- Fleet speeds (0.05–0.10 units/s) make the rim a 70–140 s trip from the sun;
  keep speeds, add optional jump lanes only if playtests find travel dull.
- The five current planets move outwards; Haven stays the calendar-year planet
  and the player home.

### 2.2 Planets

| # | Planet | Orbit x | Radius | Look (palette, modelled on) | Owner | Role |
|---|--------|---------|--------|-----------------------------|-------|------|
| 1 | HAVEN | 0.7 | 0.13 | Earth: deep blue oceans, green-brown continents, white clouds, polar caps | Confederation | capital, civil trade, luxuries/food |
| 2 | JOVEN | 1.3 | 0.30 | Jupiter: huge gas giant, banded orange/cream/brown/white, red storm spot | Trade Federation | fuel, floating trade platforms |
| 3 | CINDER | 2.0 | 0.07 | Mercury: small grey-brown cratered rock, glowing orange lava cracks | Alliance | ore, alloys, mining |
| 4 | CRIMSON HOLD | 2.8 | 0.10 | Mars: rust-red and ochre desert, dark basalt plains, white polar caps, dust haze | Syndicate | cartel capital, cheap munitions, contraband |
| 5 | VERDANCE | 3.7 | 0.15 | Venus-like jungle: thick yellow-cream cloud deck over teal/green, bright rim | Science Union | medicine, food, research |
| 6 | OBSIDIAN | 4.7 | 0.19 | Neptune: deep blue and indigo with white storm streaks, city-light speckles on the night side | Syndicate | luxuries, black market, mods |
| 7 | ARGENT | 5.8 | 0.24 | Saturn/Uranus: pale cyan and gold bands with a bold ring system | Kingdom | fortress world, warships |
| 8 | NADIR | 7.0 | 0.05 | Pluto: tiny brown, tan and cream dwarf with a bright heart-shaped ice plain | Rogues | lawless rim, rogue yards |

Territory rule: each good faction and the Syndicate holds **a planet and its
surrounding bases** (the Syndicate holds two; a good faction may take a second
planet by conquest). The Federation owns Joven and **every freeport**. Bounty
Hunter lodges sit at other factions' planets by contract. Rogues hold Nadir and
hide **sporadic bases in every region**. The Ashen hold no planet: their
colonies live in nebulas and asteroid fields.

Looks are data on the node: 3-5 palette colours, band/crater/cloud/continent
style, rotation, optional ring, atmosphere tint, so the map and docked backdrop
render each planet with several colours and sizes (0.05-0.30, a 6x spread).

### 2.3 Dockable stations (target about 50; this list has 53)

Dockable = planets, stations, moons and asteroid habitats (belts, biomes and
jump points are open space). `(H)` = hidden until discovered. Motion codes are
defined in 2.5: **SO** sun orbit, **PO** planet orbit, **FX** fixed relative to
planet, **ST** static in space.

| Location | Bases (type, owner, motion) |
|----------|-----------------------------|
| Haven | Haven (Settlement, Confed, SO), Haven Station (Tradeport, Confed, PO), Haven Shipyard (Shipyard, Confed, FX at L4), Fleet Arsenal (Military, Confed, PO), Luna Quarry (Mining, Confed, PO of Luna), Luna Observatory (Outpost, Confed, PO of Luna) |
| Joven | Joven Cloudcity (Settlement, Federation, SO), Exchange Prime (Tradeport, Federation, PO), Helios Refinery (Mining/fuel, Federation, PO), Europa Free Port (Freeport, Federation, PO of Europa), Ledger Works (Shipyard, civil only, Federation, FX), Ring Hab (Habitat, Federation, PO, ring) |
| Cinder | Cinder (Settlement, Alliance, SO), Cinder Mines (Mining, Alliance, PO), Prospect (Habitat, Alliance, in belt, SO), Cinder Yards (Shipyard, Alliance, FX), Muster Hall (Military, Alliance, PO), Gutter Dock (H, Rogue smuggler den, in belt, SO) |
| Crimson Hold | Crimson Hold (Settlement, Syndicate, SO), Slag Market (Tradeport/black, Syndicate, PO), Cartel Yards (Shipyard, Syndicate, FX), Vermilion Citadel (Military, Syndicate, PO), Ember Rock (Habitat, Syndicate, PO), Confederation Listening Post (Outpost, Confed, PO of a moon) |
| Verdance | Verdance (Settlement, Science Union, SO), Seedling Orbital (Shipyard, Science Union, FX), Helix Institute (Military/research: mods, Science Union, PO), Greenhouse Exchange (Tradeport, Science Union, PO), Canopy Habitat (Habitat, Science Union, PO), Thicket Roost (H, Rogue outpost, PO of a moon) |
| Obsidian | Obsidian (Settlement, Syndicate, SO), Onyx Exchange (Tradeport/black, Syndicate, PO), Glass Foundry (Shipyard, Syndicate, FX), Syndicate Vault (Military: mods, Syndicate, PO), Veil Rock (H, Habitat, Syndicate, PO), Obsidian Watch (Outpost, Alliance police, PO) |
| Argent | Argent (Settlement, Kingdom, SO), Citadel Argent (Military, Kingdom, PO), Argent Dockyards (Shipyard, capital hulls, Kingdom, FX), Ring Quarry (Mining, Kingdom, PO, ring), Iron Court Port (Tradeport, Kingdom, PO), Hunters' Tribunal (Outpost, Bounty Hunters, PO) |
| Nadir | Nadir (Settlement, Rogues, SO), Rogue Haven (Shipyard, Rogues, FX), Dead Man's Wharf (Tradeport/black, Rogues, PO), Nadir Mine (Mining, Rogues, PO), Hunters' Lodge (Outpost, Bounty Hunters, PO) |
| Deep space | Crossroads Free Port (Freeport, Federation, ST at Cinder–Crimson lane), Drift Free Port (Freeport, Federation, SO, rim), Hive Spire (Alien colony, Ashen, in Ember Nebula, ST), Cradle (Alien colony, Ashen, in Vorn Field, SO), Spore Reach (Alien colony, Ashen, in Rim Nebula, ST), Salvage Field (H, Mining/scrap, Rogues, in debris field, SO) |

Ashen colonies are dockable only by hostile means (siege/raid) or via special
jobs; they have no normal market, but drop unique alien salvage and mods.
Derelict wrecks stay (more, spread over the wider map).

### 2.4 Base identity (what each type offers)

| Type | Ships | Weapons / mods | Goods | Services |
|------|-------|----------------|-------|----------|
| Shipyard | **Full roster incl. top tiers; only place for gunships, corvettes, battleships** (battleships only at 1–2 capital yards: Argent Dockyards, Haven Shipyard) | Mk I–III | alloys, electronics | repair, hull trade-in |
| Military base | few warships (tier I–II) | **Strongest weapons (Mk IV+), mods, reactors**, faction kit | munitions, fuel | patrols, jobs |
| Tradeport / Freeport | civil hulls (cargo, freighters) | Mk I–II | **largest stocks of all legal goods, best prices**, many jobs; black ports add contraband | brokering |
| Mining / refinery | miners, cargo | Mk I | ore, fuel, alloys in bulk | cheap bulk goods |
| Asteroid habitat | light ships | Mk I | food, ore, small luxuries | cheap repairs, crew hire |
| Settlement (planet) | a bit of everything, rarely top tier | some mods | **high amounts of its specialty good** | crew, jobs, faction standing |
| Outpost | few civil hulls | Mk I | little | refuel, police presence, intel, bounty office (Bounty Hunters) |
| Alien colony | none | unique alien mods | alien salvage | none (hostile) |

Stock and offer lists are data (per base `profile`), derived from type + owner
faction + planet specialty. `BaseType` (Outpost, Hub, Yard, Military,
Settlement) gains `Mining`, `Habitat`, `Alien`; "Hub" is shown as TRADEPORT.

### 2.5 Movement of bodies, stations and biomes

Every node gets an explicit `motion` (replaces the implicit `Orbit.parent` use).

| Motion | Meaning | Used by |
|--------|---------|---------|
| **Sun orbit (SO)** | ellipse around the sun, period grows with radius | planets, belts and asteroid fields, field habitats, drifting wrecks, comets |
| **Planet orbit (PO)** | ellipse around a planet or moon; faster than the planet's own motion | most stations, moons, ring habitats |
| **Fixed to planet (FX)** | constant offset to a planet in its rotating frame (a Lagrange or geostationary point): it travels with the planet and never circles it | shipyards (stable docking), Trojan asteroid clusters, planetary rings |
| **Static (ST)** | fixed map coordinates; nothing moves it | nebulas (large, slow drift only for storms), freeports on trade lanes, jump points |
| **Drift (optional)** | slow straight/arc path across the map with a wrap | ion storms, comet swarms |

Rules: a node's world position is computed once per tick from its parent chain
(depth ≤ 3: sun → planet → moon → station); FX nodes copy the parent's rotation
phase; fleets docked at a node move with it (as `Fleet.at/offset` does today).
Planets also rotate in place for the backdrop only (no gameplay effect).
Biomes use the same motion codes: a biome is a node with a **radius** and
effects that apply to any fleet inside it.

## 3. Biomes

A biome is a region (circle/ellipse) with colour, backdrop look and rules for
**every fleet inside it, player and AI alike**. Fleets and bases inside are
listed to the player on entry.

| Biome | Look | Motion | Effects | Who lives there / why go |
|-------|------|--------|---------|--------------------------|
| **Nebula** (large, 3 colours: Ember red, Veil violet, Teal) | gassy clouds, lightning flashes | ST | radar and map detection range −60 %; bases and fleets inside show only when close (hidden bases); shield recharge slightly slower in Teal | Ashen colonies, hidden Rogue/Syndicate hideouts; ambush and smuggling |
| **Asteroid field** | dense rock field | SO (heavy rocks, slow) | fleets with large ships (frigate and above, freighters) move −40 %; small ships unaffected; cover from detection −20 % | habitats, mines, Ashen cradles, rogue ambush sites |
| **Debris field** | wrecks and scrap from old wars | SO (sluggish) | small ships take hull damage per second unless shielded/armoured; salvage jobs and free loot nodes | scrap rogues, salvage runs, wrecks |
| **Trojan cluster** | two rock groups at a planet's L4/L5 | FX | ore bonus for mining fleets; mild slowdown for large ships | stable mining outposts and shipyards |
| **Planetary ring** | thin bright ring plane | FX | −20 % speed for large ships; fleets inside are hidden from the other side of the planet | ring habitats, quarries, ice mining |
| **Ion storm** | roiling blue-white clouds with arcs | Drift | shields down, weapon energy recharge −50 %; no docking; storm warnings on the map | none; hazard to cross, drawn on routes |
| **Solar corona** | hot orange glare near the sun | ST | unshielded ships take heat damage; fuel and energy bonus for patient pilots | inner research outposts, a hazard for raiders |
| **Magnetic anomaly** | shimmering lensing arcs | ST | compass and map markers jitter, fleets inside cannot be tracked; jump points unstable | secret bases, bounty hunter traps, Syndicate vaults |
| **Gravity well** (dwarf star remnants, dense planets) | dark vortex | ST | fleets are pulled toward the centre; sailing out costs time | rare derelict sites with a big wreck |

Ownership: the Ashen live **only in nebulas and asteroid fields** (their
colonies and patrols); rogues hold sporadic hideouts in all biome types; every
other faction places stations at planets first and biomes second.
Planned biomes: Ember Nebula (Cinder–Crimson lane), Rim Nebula (beyond Nadir),
Veil Nebula (near Obsidian), Vorn asteroid field (between Verdance and Obsidian),
Cinder Belt (SO around Cinder), Salvage debris field (outer rim), Ring fields at
Joven and Argent, Trojan clusters at Haven and Joven, a solar corona around the
sun, an ion storm drifting through the middle, a magnetic anomaly beside Argent.

## 4. Factions

### 4.1 Alignment and relation rules

`Alignment` becomes `Player, Good, Neutral, Evil` (Lawful/Criminal map to
Good/Evil).

| Pair | Relation |
|------|----------|
| Good ↔ Evil | always hostile (≤ −85, never changes) |
| Good ↔ Good | dynamic diplomacy (4.2); war possible |
| Good ↔ Neutral | friendly-ish, **never war** (floor above hostile, > −40) |
| Neutral ↔ Evil | always hostile (≤ −85) |
| Neutral ↔ Neutral | friendly (partners) |
| Evil ↔ Evil | dynamic diplomacy (4.2), **except the Ashen** |
| **Ashen ↔ everyone** | always at war, fixed at −100; no diplomacy, no trade, never a ceasefire |
| Player | per-faction standing as today; standing never alters faction-to-faction relations |

### 4.2 Diplomacy

A seeded, deterministic state machine per pair, saved and replicated:
**Allied → Peace → Tension → War → Ceasefire → Peace**.

- **Good ↔ Good**: full machine; drivers are border proximity, trade flow,
  incidents (raids on convoys, sieges), faction doctrine, player actions and
  time. Range −100…+60.
- **Evil ↔ Evil** (Rogues ↔ Syndicate only): same machine but with its own
  doctrine: they start **Allied/trading** (the Syndicate buys rogue loot and
  sells them gear), and can drift to Tension and gang War over territory,
  convoy cuts or bounties; they never become hostile to the Ashen's enemies in
  a way that breaks the Good↔Evil rule.
- **Neutral and Ashen** are excluded from the state machine by construction;
  their relations come only from the fixed table above.
- War makes fleets cross into enemy space, besiege bases and raid convoys;
  ceasefire/peace forbids it. News and a diplomacy panel show current states.

Base conquest: **the Syndicate, and any good faction at war, can conquer
bases** (siege → owner change → new stock profile and patrols); rogues raid
and plunder but do not hold conquered bases; Ashen sieges destroy or corrupt
a base into an Ashen colony (reversible by the player or a good faction).

### 4.3 Good factions (nation-like, can wage war on each other)

| Faction | Colour | Identity | Doctrine / strengths | Base design (voxels) |
|---------|--------|----------|----------------------|----------------------|
| **Terran Confederation** (existing) | blue | democratic federation, bureaucratic, balanced | shields, all-rounders, strong police | white-blue symmetric rings and spokes, clean panels, blue running lights |
| **Frontier Alliance** (existing) | gold | colonist/miner league, rugged | cargo, mining, tough hulls, cheap | asymmetrical scaffolds, exposed girders, hazard-stripe trims, bolted-on modules |
| **Science Union** | green | scientist republic, bio-engineering | energy weapons, efficient reactors, mods | curved, organic pods and tori, translucent green domes, symmetrical branches |
| **Kingdom** | silver | militarist monarchy, drilled | armour and kinetics, battleships, slow but sturdy | blocky fortress citadels, heavy plating, banners, long docking spines |

Sub factions follow the existing pattern (police, navy, trade, mining/energy);
new ones: Union Wardens/Fleet/Institute, Kingdom Guard/Fleet/Foundries.

### 4.4 Neutral factions (never at war with good, always hostile to evil)

| Faction | Colour | Identity | Notes | Base design |
|---------|--------|----------|-------|-------------|
| **Trade Federation** | copper | merchant guilds, profit above politics | best prices, largest convoys, escorted freighters; **owns every freeport**, plus Joven | stacked cargo-container hubs, wide docking arms, bright advertising lights |
| **Bounty Hunters** | bone/ochre | licensed contractors, honour code | hunts evil factions and high-heat players, sells light/medium hunter hulls and scanners; bounty jobs; lodges at other factions' planets | small angular lodges, trophy spikes, no big yards |

### 4.5 Evil factions (always hostile to good and neutral)

| Faction | Colour | Identity | Strengths | Base design | Territory |
|---------|--------|----------|-----------|-------------|-----------|
| **Rogues** (was Corsairs) | violet | loose union of **bandits** (hunt small trade fleets), **raiders** (attack large fleets and even bases) and **smugglers** (run contraband); no capital power | fast gunships, boarding, ambushes, cheap kit | hollowed asteroids and captured hulls, mismatched plating and sail fins | Nadir plus **sporadic bases in every region** (often hidden, in belts, debris fields, nebulas) |
| **Syndicate** | dark magenta | classic organised crime: cartels, bribery, protection, front companies | contraband, mods, stealthy couriers; **conquers bases**; **trades with Rogues** (loot, black market) | sleek dark "legit" spires hiding hangars, neon accents | Crimson Hold and Obsidian systems |
| **Ashen** | ember orange/black | **actual aliens**: grown, not built; implacable | swarms and heavy hits, regeneration, corrupt bases | wholly different voxel style: organic crystal and ribbed shells, no straight panels, glowing vents | **nebulas and asteroid fields only**; no planets |

Rebels dissolve into the Syndicate (insurgent cells); Smugglers become a Rogue
role. Existing Outlaw hulls map to the Rogue roster. Ashen need their own
hull silhouettes and loadouts (see 5.4); they share the class stat rows.

### 4.6 Joining and leaving a faction (player)

The player can join one faction at the **bar** of one of its major stations
(the bar already has crew, news and heat-map pages; a **FACTION** page is
added). Everything is server-authoritative: the client sends `JoinFaction` /
`LeaveFaction`, the server validates, stores the membership in the player's
saved state and replicates it.

| Aspect | Rule |
|--------|------|
| Where | at a base of the faction with a bar: its planet settlement, capital shipyard and military hubs; Bounty Hunters at the Tribunal and Lodge; Rogues at Nadir and Dead Man's Wharf; Syndicate at Crimson Hold and Obsidian. Data flag `recruiter` per base |
| Who | Confederation, Alliance, Science Union, Kingdom, Trade Federation, Bounty Hunters, Rogues, Syndicate. **Never the Ashen** |
| Requirements | good and neutral factions: standing ≥ +20 and no crimes against them; criminal factions: standing ≥ +20 with them or heat above a threshold (outlaw record) |
| Membership | one faction at a time; joining costs a small oath fee; the player's own fleet keeps its flag but the faction is named in the HUD and station screens |
| Effects | standing floor with the faction (never below neutral); its enemies at war become hostile to the player; faction jobs; faction patrols recognise the player. No ranks, discounts or extra shop tiers for now: ships, weapons and mods stay governed by the base type (2.4) and the owner's stock. Escorts are a separate game mechanic |
| Alignment consequence | docking depends **solely on the owning faction** of a base: a docking request is refused when the owner is hostile to the player's faction (or to the player). A Syndicate or Rogue member is refused at good and neutral bases (including freeports); a member of a good or neutral faction is refused at Syndicate, Rogue and Ashen bases |
| Leaving | free: at the bar of any base of that faction, no standing penalty and no cooldown; a member who attacks its faction or an ally is expelled automatically |
| Wars | members only **participate** in wars; they cannot start or end them. When a member's faction is at war, the enemy's bases refuse **both** the member **and** non-members with high standing (≥ +60) with the member's faction |
| Server | membership and standing are part of the player state in the save; commands are validated in `conquestcommand.cpp`; clients only show it |

Edge cases: one membership at a time (joining another requires leaving the
first); joining while docked at an enemy-faction base is refused; leaving with
active faction jobs fails them; a conquered recruiter base keeps the membership
but cannot be used to join or leave until its ownership is stable.

Ownership rule for neutral bases: a freeport or Bounty Hunter base taken by an
evil faction **stays with it**. Trade does not work under evil ownership, so
good and neutral factions are motivated to retake it. Traders and hunters often
lack the firepower, so in practice a good faction retakes it and then **returns
it to its rightful (original) owner** instead of keeping it. Good factions that
take each other's bases keep them.


## 5. Ship roster

### 5.1 Classes and variants

Light fighter (3 tiers), heavy fighter (3), bomber (3), cargo ship (3),
freighter (2), gunship (2), corvette (1), battleship (1) is the **ceiling per
class**; each faction fields only the part of it that fits its role and the
whole roster is about 87 hulls (see 5.4). Tiers: I = standard, II = improved,
III = elite.

### 5.2 Scaling

Define by mount count `m` (ratio `r = m / 3`). Stats grow faster than linearly
in mounts and cost faster still, so a battleship is ~100× a light fighter:

- energy ≈ 300 · r^1.36, shield ≈ 200 · r^1.43
- hull voxels ≈ 200 · r^2.1 (× 1.6 for cargo classes)
- price ≈ 1000 · r^2.4 · class factor
- speed and turn rate fall with size; cargo is a separate, role-driven number

| Class | Tier | Mounts | Energy | Shield | Hull voxels | Speed | Turn | Price |
|-------|------|--------|--------|--------|-------------|-------|------|-------|
| Light fighter | I / II / III | 3 / 4 / 5 | 300 / 440 / 600 | 200 / 300 / 420 | 200 / 370 / 580 | 150 / 140 / 130 | 190 / 175 / 165 | 1,000 / 3,800 / 14,000 (see 5.5) |
| Cargo ship | I / II / III | 2 / 3 / 4 | 170 / 300 / 440 | 110 / 200 / 300 | 140 / 320 / 590 | 110 / 105 / 100 | 120 / 110 / 105 | 300 / 800 / 1,600 |
| Heavy fighter | I / II / III | 5 / 6 / 7 | 600 / 770 / 950 | 420 / 540 / 670 | 580 / 860 / 1,190 | 120 / 115 / 110 | 150 / 140 / 135 | 3,900 / 6,100 / 8,800 |
| Bomber | I / II / III | 6 / 7 / 8 | 770 / 950 / 1,140 | 540 / 670 / 810 | 860 / 1,190 / 1,570 | 100 / 95 / 90 | 110 / 105 / 100 | 6,300 / 9,200 / 12,600 |
| Freighter | I / II | 4 / 6 | 440 / 770 | 300 / 540 | 590 / 1,370 | 60 / 55 | 40 / 35 | 1,800 / 4,800 |
| Gunship | I / II | 9 / 12 | 1,340 / 1,980 | 960 / 1,450 | 2,010 / 3,680 | 85 / 80 | 90 / 85 | 16,000 / 32,000 |
| Corvette | I | 15 | 2,680 | 2,000 | 5,870 | 70 | 60 | 57,000 |
| Battleship | I | 20 | 3,960 | 3,010 | 10,750 | 40 | 25 | 100,000 |

Cargo capacity (target): cargo ship 20 / 40 / 70, freighter 250 / 600. Armed
mounts on cargo classes are light; freighters trade guns for holds. Tune in one
balance sheet (data), not in code. Check voxel counts against render/collision
performance (measure the current `capital`). Biome speed penalties key off the
class (large = frigate-size and up), so the roster needs a `size class` field.

### 5.3 Roles

- **Light fighter**: cheap, agile dogfighter, escort screens.
- **Heavy fighter**: durable fighter, anti-fighter and anti-bomber.
- **Bomber**: slow, heavy mounts, vulnerable; the anti-capital strike tool.
- **Cargo ship**: small armed hauler/courier for the player's first trade runs.
- **Freighter**: big holds, convoy target, needs escorts.
- **Gunship**: mid-line brawler, escort commander, jobs/bounty fights.
- **Corvette**: first "warship": many mounts, patrol and picket.
- **Battleship**: fleet flagship; sold at 1–2 capital yards; the endgame goal.

### 5.4 Roster by faction (semantic, not uniform)

Every faction's hulls of the same class/tier share the stat row above (±5 %
spread allowed for flavour: Kingdom +hull voxels −speed, Science Union +energy
−hull, Rogues +speed −shield). Identity comes from silhouette, voxel
distribution, mount layout and default loadout, not raw power. **Ashen hulls use
the same stat rows but a separate alien design language** (organic shells,
forward claws as mount points; not for sale).

Roster follows role. Counts are hulls (tier variants) per class; `LF` light
fighter, `HF` heavy fighter, `B` bomber, `Cg` cargo ship, `Fr` freighter, `GS`
gunship, `Cv` corvette, `BS` battleship.

| Faction | LF | HF | B | Cg | Fr | GS | Cv | BS | Total | Concept |
|---------|----|----|---|----|----|----|----|----|-------|---------|
| Confederation | 3 | 2 | 1 | 2 | 1 | 1 | 1 | 1 | 12 | balanced, escorts and a capital yard |
| Alliance | 3 | 3 | 2 | 3 | 2 | 1 | 1 | - | 15 | rugged, strong in cargo; its LF/HF/B share one design scaled up |
| Science Union | 2 | 2 | 1 | 1 | 1 | 1 | 1 | - | 9 | few, high-energy ships |
| Kingdom | 2 | 2 | 1 | 1 | - | 2 | 1 | 1 | 10 | warships, no freighters, a capital yard |
| Trade Federation | 1 | - | - | 5 | 3 | 1 | - | - | 10 | most trade variants: cargo and freighter lines in two designs each (courier/bulk, tanker/container) |
| Bounty Hunters | 3 | 3 | 1 | - | - | 1 | - | - | 8 | small and medium hunters; no large ships, no trade |
| Rogues | 3 | 2 | 1 | 2 | - | - | 1 | - | 9 | many small ships, runners for smugglers, one large ship, no freighters |
| Syndicate | 2 | 1 | - | 3 | - | 1 | 1 | - | 8 | fast couriers and covert transports, no capital ship |
| Ashen | 2 | 1 | - | - | - | 1 | 1 | 1 | 6 | alien swarm craft; not for sale |
| **Total** | 21 | 16 | 7 | 17 | 7 | 9 | 7 | 3 | **87** | |

Neutral stat rows do not bend: a Bounty Hunter heavy fighter and a Kingdom
heavy fighter of the same tier are equally strong; they differ in layout.
Shared designs (a class family that is scaled up per tier, same silhouette,
more voxels and mounts) bring the roughly 87 hulls down to about 55 distinct
voxel designs. Do data and stats first with shared placeholder voxels per
class, then replace with faction art over time.

### 5.5 Calibration against Freelancer

Observations from the reference tables:

- **Power comes from gun class and energy, not mount count.** Light fighters
  keep 3-4 guns from the Starflier (lvl 0) to the Banshee (lvl 20) but move from
  max weapon class 3 to 7 and energy from 1,000 to 4,700. Heavy fighters sit at
  5-6 guns; very heavy fighters at 6 guns plus a torpedo/turret slot with class
  9-10 and energy up to 11,900.
- **Energy and recharge scale about linearly with level** (energy ≈ 1,000 + 190 ·
  level, recharge ≈ energy / 10), while **price is steeply exponential**: a
  light fighter goes 7.6k → 17k → 35k → 52k → 142k over lvl 1 → 20, and the top
  very heavy fighter costs ~100× the first light one.
- **Hulls of the same level share energy, recharge and price** across factions
  (every lvl-13 fighter: 3,400 / 345 / $71,210). Manufacturers differ in turn
  rate, hold and gun layout only. This supports the "same power level, different
  identity" rule in 5.4.
- **Freighters** have the same energy/price per level as fighters but 2-4 guns
  plus 4-6 turret slots, the slowest turn rate (0.4-0.9 against 1.0-1.7), and
  hold 80-275 (fighters 20-70).
- A level ladder gates what a player may buy; progress comes from stepping up
  the ladder, not from variety within one level.

Adjustments adopted:

- Each hull gets a **max weapon class** (the Mk level of the existing gear):
  light fighter I/II/III → Mk I-II / II-III / III-IV; heavy fighter and
  bomber one step higher; gunships and larger up to Mk V. Shops sell a
  weapon only to hulls that can mount it.
- Price grows by about 3.5-4× per tier in the small classes (light fighter
  1,000 / 3,800 / 14,000) so tier III is a real goal; the heavy classes keep the
  table values, which already follow the same curve (price ≈ 1000 · r^2.4).
- Turn rates stay as in 5.2 but the **freighter and battleship turn at ≤ 0.4×
  the fighter value**; freighters carry 2-4 fixed guns and extra turret slots
  (auto-fire when the player is flying), with a 5-10× fighter hold.
- Hulls of one class and tier share energy, recharge, shield and price; per-faction
  variation is limited to the ±5 % in 5.4 plus turn rate and hold.
- A very heavy fighter class is **not** added: bombers and gunships fill that
  step in this roster.

## 6. Technical impact (traced)

- `src/campaign/conquest/conquestsession.cpp` (`build()`): hard-coded node
  layout, markets, patrols and wrecks; move to data with planet look, motion,
  stations, biomes, profiles and patrols.
- `conquestworld.h`: `Orbit` gets a motion mode (SO/PO/FX/ST/drift), `NodeKind`
  gains `Biome` (nebula, field, …) with radius and effect data; fleet movement
  and detection (`conquestworldmovement.cpp`, `DiscoverRange`) apply biome rules.
- `conquestfactions.{h,cpp}`: static table and relations; needs 9 majors, new
  alignments, dynamic Good↔Good and Rogue↔Syndicate diplomacy, fixed Ashen and
  neutral rules, base conquest hooks (`conquestwar.cpp`).
- `conquesteconomy.{h,cpp}`: `HullCount = 30`, 10 hulls per faction, archetype
  strings; loadouts keyed by archetype (`conquestloadout.cpp`); `HullInfo`
  index is a `uint8_t` (fits ~87 hulls) and part of save/wire formats.
- `conquestbase.h`: `BaseType` and voxel base layout key (`data/voxelcluster/bases`).
- `conquestmapview.cpp`: map constants, camera, level of detail for ~53 nodes
  and biomes, biome overlays.
- `conquestsave.cpp`, `conquestwire.h`: save/replication versions.
- `data/worldobjects/ships/*`: INI + `.vxl` per hull.
- `test/`: Bandit tests for relations, roster, economy, biomes, save round-trips.

## 7. To-do list

### Phase 0 – Decisions
- [ ] Names, planet order and the roster composition are decided (section 9); settle the open questions on membership.
- [ ] Hand-check class ladder against the Freelancer vessel-types page.
- [ ] Decide to re-space existing planets (breaks old saves) or keep a legacy map.
- [ ] Decide numbers for biome effects (percentages above are starting values).

### Phase 1 – Data-driven foundations
- [ ] Move node layout, markets, base profiles, biomes and patrol set-up out of `ConquestSession::build()` into data files with a loader and validation.
- [ ] Add node properties: motion mode, planet radius/look, base profile, specialty goods, hidden flag.
- [ ] Implement motion modes (SO, PO, FX, ST, drift) and the position pass; test that FX nodes keep their offset and docked fleets move with nodes.
- [ ] Add `BaseType::Mining`, `Habitat`, `Alien`; rename UI label Hub → TRADEPORT; base layouts/palettes.
- [ ] Version save and wire formats; migration or clean reset for old saves.

### Phase 2 – Factions and diplomacy
- [ ] Extend `Alignment`; add 6 major factions and sub factions, colours and map hulls.
- [ ] Implement the relation rules in 4.1 (neutral floor, evil hostility, Ashen at −100) with tests asserting the invariants for every pair.
- [ ] Implement the diplomacy state machine for Good↔Good and Rogues↔Syndicate (Ashen/neutral excluded), saved/replicated, with news and a diplomacy panel.
- [ ] Base conquest by Syndicate and warring good factions; owner change updates stock, patrols and layout; Ashen corruption.
- [ ] Rogue roles (bandits hunt small convoys, raiders hit large fleets and bases, smugglers run contraband) in the fleet AI.
- [ ] Update war/patrol/convoy/siege AI (no neutral targets, Hunters take bounties, Federation convoys safe from good factions).
- [ ] Fold Rebels into the Syndicate, Smugglers into Rogues; adapt jobs, standing and starting standings.

### Phase 3 – Biomes
- [ ] Biome node type with shape, colour, motion, effects; effect hooks for speed, detection, damage, shields and docking.
- [ ] Ship size class on hulls for biome rules.
- [ ] Place the planned biomes (section 3) and tie Ashen colonies and rogue hideouts to them.
- [ ] Map rendering: nebula clouds, field particles, storm drift, legends and warnings.

### Phase 4 – Ship roster
- [ ] Add a roster data table (class, tier, mounts, energy, shield, voxels, speed, turn, cargo, price) and generate/validate scaling from 5.2.
- [ ] Replace the fixed `HullCount`/10-per-faction layout with data-driven hull lists; map the 30 existing hulls to new classes.
- [ ] Loadout sets per class and tier; confirm weapon/shield mounts per hull.
- [ ] Measure voxel/perf budget (capital, battleship) before authoring large hulls.
- [ ] Placeholder voxel ships per class, then faction-specific designs (use the ship-creation skill), starting with Confederation and Alliance; a distinct alien style for the Ashen.
- [ ] Update dogfight AI and fleet rating (`shipPower`) for bomber and battleship.

### Phase 5 – Map and stations
- [ ] Enlarge world extent, add map pan/zoom, update fleet clamping and arrival ranges.
- [ ] Place 8 planets with distinct looks and sizes; add the stations of section 2.3 with owners, motion and orbits.
- [ ] Per-type shop rules: ship tiers (top hulls only at shipyards), weapons/mods (Mk IV+/mods at military bases), stock multipliers (tradeports, settlements, mining, habitats).
- [ ] New markets per base; trade-route and job variety for a longer map.
- [ ] Faction base voxel designs: per-type layouts with faction palettes and signature modules.
- [ ] Map UI: level of detail for ~53 nodes, faction/alignment legend, base type icons.

### Phase 6 – Validation and docs
- [ ] Bandit tests: relations, diplomacy determinism, roster scaling, base offers, biome effects, motion, save/load, wire.
- [ ] Playtest balance: travel time to the rim, biome penalties, prices vs ship tiers, war frequency.
- [ ] Update `doc/1_howto.md`, `doc/2_luaapi.md`, `doc/5_engine_architecture.md` and this file as parts land.
- [ ] Run `cmake -P tools/agent-check.cmake` and the UI screenshot check for the map and station tabs.

## 8. Implementation plan

Each step ships on its own, builds, passes `cmake -P tools/agent-check.cmake`
and keeps the campaign playable. Order follows dependencies: data first, then
rules, then content.

| # | Step | Result | Depends on |
|---|------|--------|------------|
| 1 | **Roster as data.** Replace the `HullCount = 30` table in `conquesteconomy.cpp` with a loaded roster (class, tier, size class, max weapon class, stats, price, cargo). Map the 30 existing hulls 1:1; keep behaviour identical. | Hull lists per faction are data; tests pass unchanged | - |
| 2 | **Save/wire versioning.** Version bump in `conquestsave.cpp`, `conquestwire.h`; hull ids stay `uint8_t` (≤ 255). | Old saves rejected or reset cleanly | 1 |
| 3 | **World as data.** Move the node, market and patrol set-up out of `ConquestSession::build()` into a data file plus loader and validator; reproduce today's 5-planet map exactly. | Map editable without C++ | 1 |
| 4 | **Motion modes.** Add SO/PO/FX/ST/drift to `Orbit`, position pass in `conquestworld.cpp`; docked fleets follow. Tests for FX offsets. | Stations can be fixed to a planet | 3 |
| 5 | **Factions and relations.** New `Alignment`, 9 majors, table and fixed rules (neutral floor, Ashen −100); sub factions with roles; map hulls. Rebels/Smugglers folded in. | Relation invariants tested for every pair | 3 |
| 6 | **Diplomacy.** Seeded state machine (Good↔Good, Rogues↔Syndicate), saved and replicated; news and a diplomacy panel; AI respects states in `conquestwar.cpp`. | Wars start and end deterministically | 5 |
| 7 | **Base conquest and rogue roles.** Owner change on siege, stock/patrol/layout refresh, Ashen corruption; bandit/raider/smuggler behaviours in fleet AI. | Syndicate and warring factions take bases | 6 |
| 8 | **Biomes.** Biome node type with shape, motion, effects hooks in movement, detection, damage and docking; overlays in `conquestmapview.cpp`. | Nebula, field, debris effects live | 4 |
| 9 | **Base types and shops.** `Mining`, `Habitat`, `Alien`; shop rules (top hulls only at yards, Mk IV+/mods at military bases, stock multipliers); layouts and palettes per faction. | Stations have identity | 1, 5 |
| 10 | **Big map.** Larger extent, pan/zoom, LOD for ~53 nodes, the 8 planets with looks, all stations and markets, biomes and patrols from the data file. | The expanded universe | 3, 4, 8, 9 |
| 11 | **Roster content.** About 85 hulls (5.4): placeholder voxels per class first, loadouts, AI/fleet rating for bomber and battleship, then faction art (ship-creation skill), Confederation and Alliance first, Ashen alien style last. | Full roster | 1, 5 |
| 12 | **Faction membership.** Server-side join/leave commands, saved player membership, a FACTION page in the station bar, relation and docking effects (4.6). | Player can join and leave factions | 5, 9 |
| 13 | **Balance, docs, screenshots.** Playtest travel time, prices, war frequency; update `doc/1_howto.md`, `2_luaapi.md`, `5_engine_architecture.md`; UI screenshot check. | Release-ready | all |

Parallelisable once 1 and 3 land: 4 (motion), 5 (factions) and 11's voxel work.
The riskiest steps are 6-7 (AI behaviour, replication) and 10 (map UI scale);
prototype them early on a 2-planet test map.

Tests per step use Bandit in `test/campaign/` (conquest, command and network
suites already exist and reference `HullCount`).

### Status

Landed: 4 motion modes, 5 factions, 8 biomes, 9 base types and shop rules (yards alone build
gunships, corvettes and cruisers; military bases arm fighters and frigates), 10 big map (8 planets,
about 53 bases), 12 membership (FACTION view in the bar; join at standing +20, one at a time, leave
for free; members are refused by their faction's enemies) and the retake-and-return rule of step 7
(`ConquestWorld::capture`). Open: 1/3 data-driven roster and map files, 6 the diplomacy state
machine, the rest of 7 (rogue roles, Ashen corruption), 11 roster content (the donor-hull fallback
in `hullsOfFaction` stands in), 13 balance and docs.

## 9. Decisions and open questions

Decided:

1. **Saves:** old campaigns are reset on the version bump; no migration.
2. **Planets:** the five current planets may be re-spaced, resized and recoloured (several colours each, solar-system palettes, section 2.2).
3. **Names:** plain, descriptive faction names (Science Union, Kingdom, Bounty Hunters, Syndicate, Rogues, Ashen).
4. **Roster:** not every faction gets every class; the roster follows each faction's role (5.4).
5. **Size:** about 85 hulls built from roughly 55 distinct voxel designs; tiers of a class may share a design with more voxels and mounts.
6. **Ashen:** no docking or trade for the player for now; combat, salvage and sieges only.
7. **Wars:** the player only participates, and cannot start or end wars for now.
8. **Biomes:** effects apply to all fleets, player and AI.
9. **Station count:** 53 is fine; all numbers in this document are orientation values.
10. **Authority:** the server owns and simulates everything (systems, bases, fleets, rosters, diplomacy, membership); clients only receive state and send commands.
11. **Factions:** the player can join and leave a faction at the bar of one of its major stations (4.6), except the Ashen.

12. **Docking:** depends solely on the owning faction's attitude to the player; a neutral or good base that an evil faction takes reverts to its original owner.
13. **Leaving:** free, no penalty or cooldown. **One membership** at a time.
14. **Membership effects:** standing floor, enemy hostility, faction jobs; no ranks, discounts or extra shop tiers for now. Escorts are a separate mechanic.
15. **Wars and docking:** enemy bases refuse both members and non-members with high standing with the member's faction.

16. **Reconquest:** evil-held neutral bases stay evil until retaken; a good faction that retakes one returns it to the original owner.
17. **Numbers:** join standing >= +20, high-standing refusal >= +60; tune later.

## 10. Data files, reputation and diplomacy (implemented)

- **Data files:** `data/campaign/roster.txt` (list of 84 hull keys; stats, tier ranges and default loadout live in each ship folder's `conquest.ini`), `equipment.ini` (tier curves), `data/equipment/{shield,energy,thruster}.ini` (voxel base values, variants, tier growth) and `factions.ini` (palettes) and `data/campaign/universe.txt` (planets, moons, bases, belts, biomes, wrecks, home) are `|`-separated, `#` comments allowed, read by `conquestdata.cpp`. Errors name the file and line. Patrol rules stay in code.
- **Reputation:** a non-member's standing per major faction is their own record. Hostile acts against a faction lower it fully; its enemies gain and its friends lose 30% of the change (`TransitiveShare`, using current diplomacy).
- **Membership:** while a member, standing follows the faction's diplomacy (100 with its own faction) and the own record is frozen. Leaving keeps 50% of the old record (`LeaveRetention`), i.e. it levels toward neutral.
- **Diplomacy:** factions keep no scores of each other. Free pairs (good vs good, Rogues vs Syndicate; never the Ashen) hold a state: war, peace, trade agreement or alliance, and semi-randomly change it. Exhaustion ends a war. The state is saved (save v9) and replicated (protocol 19).
