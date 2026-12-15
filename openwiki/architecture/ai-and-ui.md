---
type: architecture
title: AI Tasks, Input, and HUD/UI
description: Documents the ship AI stack (AiTask, BoardComputer, ShootingController, fight/fly/patrol tasks), player input handling and flight-plane assistance, and the HUD/UI toolkit including the ServerProtocol-driven CombatHud and conquest campaign screens.
tags: [ai, combat, input, hud, ui, targeting, conquest]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
sources:
  - id: openwiki-source-fabccf872546643adb9395de
    resource: repo://src/ai/aigrouptask.h
  - id: openwiki-source-19593e0b4d809853c04c637e
    resource: repo://src/ai/aitask.h
  - id: openwiki-source-a1b72e46de2754d3a8a28900
    resource: repo://src/ai/basictasks/cruiserfighttask.cpp
  - id: openwiki-source-cc8d8bec158981413510740a
    resource: repo://src/ai/basictasks/fighterfighttask.cpp
  - id: openwiki-source-a45a856899d47a393add89b1
    resource: repo://src/ai/basictasks/fighttask.cpp
  - id: openwiki-source-4c800f79024da7a4ae1267b1
    resource: repo://src/ai/basictasks/interceptorfighttask.cpp
  - id: openwiki-source-315e0ea5843b88f5d53d5d67
    resource: repo://src/ai/boardcomputer.cpp
  - id: openwiki-source-c83c9e4ef4b6ba22a8ba6b0b
    resource: repo://src/ai/boardcomputer.h
  - id: openwiki-source-7bcc2a5d265a1d62a124cdcf
    resource: repo://src/ai/character.h
  - id: openwiki-source-89b9ef2ec1a853947d12188f
    resource: repo://src/ai/grouptasks/defendareatask.cpp
  - id: openwiki-source-9dfb163a8179b4b39caf0468
    resource: repo://src/ai/grouptasks/patrolwaypointstask.cpp
  - id: openwiki-source-7a0470f0406d0912bd47b984
    resource: repo://src/ai/shootingcontroller.cpp
  - id: openwiki-source-7d1e573300462fd782ceb91c
    resource: repo://src/ai/shootingcontroller.h
  - id: openwiki-source-0336ab0ced716dcbbcea256f
    resource: repo://src/campaign/conquest/ui/conquestmap.h
  - id: openwiki-source-0f2376aa6ff07de143fbf302
    resource: repo://src/campaign/conquest/ui/conquestmapview.h
  - id: openwiki-source-89791ed568fedd9971656929
    resource: repo://src/campaign/conquest/ui/conqueststation.h
  - id: openwiki-source-c9d05f4c55af65127be86b1f
    resource: repo://src/gamestate/gameplay/gameplay.h
  - id: openwiki-source-6b2a6c7206d17efc8910f7be
    resource: repo://src/gamestate/gameplay/gameplayinput.cpp
  - id: openwiki-source-c3ab61cfc7ad35e7c98e498d
    resource: repo://src/gamestate/gameplay/gameplayscene.cpp
  - id: openwiki-source-e347001ebfdb5f6cfeb827c2
    resource: repo://src/gamestate/gameplay/input/gameplaynormalinput.cpp
  - id: openwiki-source-f850ece1227b7a08a8939f66
    resource: repo://src/gamestate/gameplay/input/gameplaynormalinput.h
  - id: openwiki-source-f5f461c67f050b9accd6fbe8
    resource: repo://src/input/inputconfigurator.cpp
  - id: openwiki-source-f30911952fa822dbfa35319c
    resource: repo://src/input/inputhandler.h
  - id: openwiki-source-9f9ba31f6977d628e92ff57e
    resource: repo://src/player.cpp
  - id: openwiki-source-0dc85b31fec27b8aa84f24c6
    resource: repo://src/ui/hud/combathud.h
  - id: openwiki-source-1f2e20b2887674de55a69619
    resource: repo://src/ui/hud/combattargets.h
  - id: openwiki-source-44dcde89855381d444818fcc
    resource: repo://src/ui/hud/hud.cpp
  - id: openwiki-source-722939a4bdaa94882cfe8e3e
    resource: repo://src/ui/hud/hudoverlay.h
  - id: openwiki-source-9af648db37950a9cca11e89b
    resource: repo://src/ui/targetselector.cpp
  - id: openwiki-source-c44061015f6f0864ef6692d5
    resource: repo://src/ui/uicontrolrenderer.cpp
  - id: openwiki-source-5287917b32acf5da1d85daa9
    resource: repo://src/ui/uicontrols.h
  - id: openwiki-source-e0d4b51881a77b62643b7ea7
    resource: repo://src/ui/uistyle.h
  - id: openwiki-source-a87f7afcffeda046eec74212
    resource: repo://src/ui/uitextinput.h
  - id: openwiki-source-1e6297b49bb96c9671738dd6
    resource: repo://src/ui/uitooltip.h
  - id: openwiki-source-88a5169333bdd0c9cb68bd8f
    resource: repo://src/utils/flightplane.cpp
  - id: openwiki-source-ac3a8caf4099bcf2d9623f5b
    resource: repo://src/utils/flightplane.h
  - id: openwiki-source-c81d5930770913ad488b3719
    resource: repo://test/ai/testfighttask.cpp
  - id: openwiki-source-2d4decba19f0098901cfbfb2
    resource: repo://test/ai/testflightplane.cpp
  - id: openwiki-source-08c98898c9c488e2e527f595
    resource: repo://test/ui/testcombattargets.cpp
  - id: openwiki-source-90baba742f02dd3670646fb8
    resource: repo://test/ui/testhud.cpp
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
---

# AI Tasks, Input, and HUD/UI

Three client-adjacent systems share this page because they meet at the player:
the AI flies every non-player ship through `BoardComputer`, the input layer
turns GLFW events into engine states and target selections, and the HUD/UI
stack presents both local simulation state and replicated
[ServerProtocol](../architecture/client-server-simulation.md) snapshots to the
player. The world simulation that these systems drive is described in
[World Simulation](world-simulation.md); voxel damage that combat produces is
covered by [Voxel Ships and Damage](../concepts/voxel-ships-and-damage.md).

## AI task layer

### AiTask, Character, and Squad

`AiTask` (`src/ai/aitask.h`) is the basic unit of ship AI: a polymorphic task
with `update(deltaSec)`, `isFinished()`, and an `inCombat()` query. Each
`Ship` owns one `Character` (`src/ai/character.h`) that holds a single
`std::shared_ptr<AiTask>`; `Character::update` forwards to the task, so a
ship's pilot executes exactly one task at a time. Tasks are `Scriptable`, so
scenario scripts can install them.

`Squad` (`src/ai/squad.h`) groups ships under a leader and holds one
`AiGroupTask` (`src/ai/aigrouptask.h`). Group tasks never steer ships
directly; they react to `onNewLeader`/`onMemberJoin` by installing ordinary
`AiTask`s on each member's `Character`. `Squad::sharedPrimaryTarget` lets a
leader publish its primary target so followers concentrate fire.

### BoardComputer

`BoardComputer` (`src/ai/boardcomputer.h`) abstracts a `WorldObject`'s systems
to a level usable by tasks, the `Character`, and the `Player`. Its core
primitives are:

- `moveTo(position, decelerate)` — projects the transform one second ahead,
  computes a local-space direction toward the target, and writes it into an
  `EngineState`. When `decelerate` is false and the projection has already
  overshot, it fakes a target point on a sphere around the ship so it keeps
  thrusting.
- `rotateTo(position, up)` — computes the quaternion from the projected
  facing to the target direction, reduces it to signed Euler steps (bang-bang
  control via `glm::sign`), and adds an up-correction: either an explicit
  `up` vector or `rotateUpAuto`, which banks "into" turns wider than 10°.
- `shootBullet(targets)` / `shootBullet(target)` — per-hardpoint target
  selection with staggered refresh. Each hardpoint keeps a
  `GunTargetSelection` refreshed every 45 simulation ticks, offset by a
  `StaggeredPhase` key derived from the hardpoint voxel position so hundreds
  of ships don't all re-evaluate on the same tick. `selectGunTarget` prefers
  the current target unless a candidate is 25% closer, and rejects targets
  outside `maxBulletRange` or outside the hardpoint's field of aim. Firing
  adds distance-scaled random noise to the aim point.
- `shootBayRockets(target, accuracy)` — delegates to
  `WorldObjectComponents::launchRocketAi`.

`BoardComputer::update` applies the accumulated `EngineState` to the ship's
components only when a task wrote one (`m_overwriteEngineState`), then clears
it — so a task must call `moveTo`/`rotateTo`/`setEngineState` every frame it
wants thrust. `seedRandom`/`randomFloat` provide a per-ship reproducible
random stream (verified by `test/ai/testboardcomputer.cpp`, which also pins
the move/rotate sign conventions).

### ShootingController

`ShootingController` (`src/ai/shootingcontroller.h`) is the newer,
skill-parametrized gunner used by `FightTask`. A `ShootingSkill` carries
`lead`, `tracking`, and `accuracy` in [0,1] (validated; defaults read from
`aiShooting.*` properties). Per update and per gun hardpoint it:

1. Prunes `Aim` entries whose mount or weapon vanished.
2. Manages energy hysteresis: when weapon energy drops below the most
   expensive affordable gun it enters recharge, resuming at 60% capacity, so
   a starving mount cannot block all guns (`test/ai/testfighttask.cpp`
   "recovers its reactor in bursts...").
3. Picks a target: the fight task's `primaryTarget` if valid and in field of
   aim, otherwise the nearest eligible candidate via
   `BoardComputer::selectGunTarget`.
4. Slews the aim direction toward the lead-blended desired point. `tracking`
   scales the slew rate (5°/s at 0, up to 360°/s at 1); `lead` blends between
   the raw target position and the `HardpointAimHelper` intercept point.
5. Fires with Gaussian accuracy noise. The miss radius derives from the
   target's view-dependent silhouette (three axis projections of the voxel
   map, blended by the shot direction) or the bounding sphere for
   sphere-shielded ships; sigma is calibrated so hit probability equals
   `0.1 + 0.9 * accuracy`.

Every shot carries a `ShotRecord` into the shared `ShotStatistics`, which the
AI-duel scenarios use to score accuracy (`test/ai/testfighttask.cpp`
"calibrates accuracy with real pulse projectiles...", "counts a scatter
volley once...").

### Fight tasks

`FightTask` (`src/ai/basictasks/fighttask.h`) is the facade scripts install.
It selects an `AiArchetype` (`Fighter`, `Cruiser`, `Interceptor` — defaulted
from the owner's `ShipType`) and owns a matching `FightTaskImplementation`
plus a `ShootingController`. `setEngagementRange(range)` puts the ship in a
dormant hold: it faces the nearest target with zero thrust until a target
closes within `range` or its hull/shield integrity drops (tracked separately
so shield regeneration cannot mask hull damage). `update` then drives the
archetype implementation, the shooting controller, and rocket fire at the
primary target.

```mermaid
stateDiagram-v2
    [*] --> IDLE : no targets
    IDLE --> APPROACH : primary target set
    APPROACH --> ENGAGE : within maxBulletRange
    ENGAGE --> EVADE : closer than minEnemyDistance
    EVADE --> ENGAGE : evasion point reached and still in range
    EVADE --> APPROACH : evasion done, out of range
    APPROACH --> IDLE : targets empty
    ENGAGE --> IDLE : targets empty
```

State machine of `FighterFightTask` (`src/ai/basictasks/fighterfighttask.cpp`).
`CruiserFightTask` collapses this to IDLE/ENGAGE and simply closes to
`minEnemyDistance` while rotating toward the target. `InterceptorFightTask`
(`src/ai/basictasks/interceptorfighttask.cpp`) replaces the state machine with
a physics-based controller: it computes a desired velocity from cruise speed,
preferred standoff range, and closing speed, flips into a separating mode when
a collision is imminent, and maps desired accelerations onto per-axis engine
inputs clamped to [-1,1] — the same unit-vector contract the player input
uses (verified by "limits AI engine inputs to the same unit vectors as player
controls" and the interceptor braking tests in `test/ai/testfighttask.cpp`).

Primary-target selection is staggered (every 30/60 ticks per archetype) and
hysteretic: fighters prefer the nearest `ShipType::Fighter` and only switch
to a non-fighter when none exist; a challenger must be 25% closer to displace
the current target. `useSharedSquadTarget()` overrides selection with the
squad leader's target when available (squad target sharing is tested in
"shares the leader's primary target across squad members").

### Other basic and group tasks

- `FlyToTask` projects the target onto the flight plane and drives
  `moveTo`/`rotateTo` through `SimpleWayfind::calculateTravelPoint`; it
  finishes within `m_minDistance`.
- `DirectSuicideTask` rams a target: it rotates to the projected intercept
  and only thrusts toward it within 15° of the nose, otherwise it holds
  forward flight.
- `FormationMemberTask` keeps a squad member on its formation slot.
- `DefendAreaTask` (`src/ai/grouptasks/defendareatask.cpp`) patrols a point
  loop with the leader on a `FlyToTask` and members on `FormationMemberTask`;
  a `WorldTreeQuery` over a defend-range sphere with a ship-only
  `CollisionFilter` detects enemies by faction relation, at which point every
  member gets a `FightTask` seeded with the enemy list. When the sphere
  clears, the squad returns to patrol.
- `PatrolWaypointsTask` is the pure patrol variant: leader flies the waypoint
  loop, members follow in formation.

### Flight plane and aiming utilities

`FlightPlane` (`src/utils/flightplane.h`) constrains flight to the XZ plane.
`project` drops the y coordinate; `leveledOrientation` builds the nearest
yaw-only orientation (falling back to the right axis at vertical headings).
`playerInput` adds gentle auto-leveling for the player unless manual rotation
or mouse steering suspends it; `cruiseInput` gives AI ships altitude return,
leveling, and yaw ownership split between navigation (yaw) and the assist
(pitch/roll). `test/ai/testflightplane.cpp` verifies leveling, easing, cruise
return, spawn projection, and that combat AI is exempt while player ships are
never dragged back to the plane.

`Aimer` (`src/utils/aimer.h`) casts a `VoxelRay` along a `Ray` and reports
the hit voxel/point; the player uses it to converge manual fire on the
crosshair voxel.

## Player input

### InputHandler and the GamePlay input chain

`InputHandler` (`src/input/inputhandler.h`) is the platform-facing interface:
key, text, mouse-button, scroll, resize events, and per-frame `update`.
`GamePlay` owns a `GamePlayInput` chain (`src/gamestate/gameplay/gameplay.h`):
a waiting-only variant, `GamePlayNormalInput` for flying, and
`GamePlayFreecamInput` for the detached camera (toggled with F).

`GamePlayInput` (`src/gamestate/gameplay/gameplayinput.cpp`) handles the
shared keys: F2/developer-console routing, P to the main menu in local
scenarios, scenario hotkeys, station/combat key fall-through
(`scene().stationKey`, `scene().combatKey` — L/V/B toggle the combat HUD
panels), M to free the mouse cursor, and F for freecam. Mouse buttons first
go to `handleHudOverlayMouseButtonEvent`, which gives the station screen and
the focused `HudOverlay` priority over flight input.

### GamePlayNormalInput

`GamePlayNormalInput` (`src/gamestate/gameplay/input/gameplaynormalinput.cpp`)
maps raw devices to gameplay through a fixed set of `ActionKeyMapping`s —
fire, rockets, four move axes, six rotate axes, and select next/previous —
each backed by a primary and secondary `Property<InputMapping>`
(`input.mapping*Primary`/`Secondary` in `data/config.ini`). Per frame it:

1. Polls joystick buttons/axes into `SecondaryInputValues` (GLFW joystick 1).
2. While the `InputConfigurator` is running, defers to it; otherwise
   processes fire/move/rotate/target actions.
3. Handles the mouse: the left button fires, the crosshair is placed from the
   cursor position (`placeCrossHair` writes a normalized offset to the HUD),
   and rotation comes from cursor displacement relative to the window center,
   clamped to `cursorMaxDistance` and dead-zoned by `input.deadzoneMouse`.
   Space toggles `m_mouseControl` (mouse steers without a held button);
   holding the right button beyond `input.maxClickTime` also steers, while a
   shorter right-click is a `selectAtCrosshair()` pick.
4. `applyUpdates` normalizes move/rotate to unit length and calls
   `GamePlayRunning::submitRemoteInput(movement, aim, firePrimary,
   suspendAutoLevel, fireRockets)` so a connected server receives the same
   command, then applies the local `Player::move`/`rotate` (suppressed while
   a remote preview is authoritative). Fire goes through `Player::fire`,
   which uses the `Aimer` and falls back to lead-assisted fire when the
   crosshair lines up with the computed lead point.

`getInputValue` reads a mapping: keyboard keys via `glfwGetKey`, gamepad
buttons from the polled array, and gamepad axes normalized by `maxValue`
past `input.deadzoneGamepad`. Toggle actions (target selection) latch so one
press cycles once. All processing is skipped while the window is unfocused
(`input/windowfocus.h`) or the developer console is open, which zeroes the
player's engine input.

`GamePlayFreecamInput` reuses the same mapping machinery but drives a
`CameraDolly` with configurable `m_moveFactor`/`m_rotateFactor` multipliers.

### InputConfigurator

`InputConfigurator` (`src/input/inputconfigurator.cpp`) interactively rebinds
the action list. F11 starts primary (keyboard) configuration; F10 starts
secondary (gamepad) configuration when a joystick is present. It walks the
action vector, shows "Please press Key for action: ..." through
`HUD::showMessage`, and captures the next valid input. For axes it records
idle values at start and requires a deflection past the deadzone, tracking the
largest deflection as `maxValue` until the axis is released. When every action
has a mapping it writes the config back through `InputConfigWriter` (and the
web persistence layer under Emscripten).

## Target selection

The local (single-player and authoritative) path lives in `TargetSelector`
(`src/ui/targetselector.cpp`), owned by `Player`. `selectTarget(next)` walks
`World::worldObjects()` from the current target, wrapping around, and locks
the first object whose `WorldObjectInfo::canLockOn()` is true (excluding the
player's own ship). `Player::setTarget` pushes the choice to both
`Ship::setTargetObject` and `HUD::setTarget`. The click-path alternative,
`HUD::selectAtCrosshair`, projects the crosshair into clip space and picks
the smallest on-screen contact marker containing it. `WorldObjectInfo`
(`src/worldobject/worldobjectinfo.h`) carries the `showOnHud`, `canLockOn`,
and `shieldStatus` presentation flags; the HUD scanner collects contacts
within a 500 m `WorldTreeScanner` radius and filters by `showOnHud`.

In remote-preview mode the client cannot iterate the world, so target
cycling is pure snapshot arithmetic in `ui/hud/combattargets.h`:
`cycleTarget` sorts `TargetCandidate`s by distance and steps modulo the
candidate count (recovering to the nearest when the current target
disappears), and `targetNearestCrosshair` picks the candidate with the
highest crosshair cosine. Both are verified by `test/ui/testcombattargets.cpp`.

## HUD and UI stack

```mermaid
flowchart TD
    subgraph Local["Local world"]
        HUD["HUD (player, crosshair, contacts, lead)"]
    end
    subgraph Remote["Remote preview"]
        SNAP["ServerProtocol EntitySnapshots"] --> FRAME["GamePlayScene builds CombatHudFrame"]
        FRAME --> CHUD["CombatHud"]
    end
    HUD --> PAINTER["UiPainter primitives"]
    CHUD --> PAINTER
    OVER["HudOverlay (mission info, ObjectHudgetTracker window)"] --> QUAD["ScreenQuad + program"]
    UIC["UiControls / UiControlRenderer"] --> PAINTER
    UIC --> FONT["UiFont voxel font"]
    UIC --> STYLE["UiTheme / UiLayout / UiMetrics"]
    CMAP["ConquestMap / ConquestStation"] --> QUAD
    CMAPVIEW["ConquestMapView (voxel scene)"] --> WORLD["client World"]
```

Composition of the HUD/UI stack: two HUD front-ends share `UiPainter`
screen-space primitives; the conquest campaign adds its own full-screen
screens.

### HUD

`HUD` (`src/ui/hud/hud.h`) belongs to the `Player` and owns the crosshair,
the contact markers, the lead indicator, and mission text. The crosshair is a
direction in camera space (`crosshairPosition()` places it 5 m out);
`setCrossHairOffset` converts a normalized mouse offset through the view's
fov/aspect. `updateLead` asks each hardpoint's `HardpointAimHelper` for a
hittable intercept and shows a lead marker when the target is selected;
`leadIsLinedUp` tests the crosshair ray against a small sphere around that
point, which `Player::fire` uses to decide between lead-assisted and raw
crosshair fire. `draw` renders through `UiPainter`: crosshair (white while
firing), faction-colored brackets for on-screen contacts, arrows for
off-screen ones, shield status labels, and the three `TimedNotice` lines
(title/caption/message) shown by `showMissionInfo`/`showMissionMessage`.
`setCombatMarkers(true)` suppresses the markers when the `CombatHud` draws
them, so each contact appears once. Behavior is pinned by
`test/ui/testhud.cpp` (crosshair math independent of drawables, crosshair
selection, lead alignment, timed-notice expiry).

### CombatHud

`CombatHud` (`src/ui/hud/combathud.h`) is the unified combat display used by
`GamePlayScene` whenever the scene runs in combat mode (local combat or
remote preview). It is pure presentation: the caller builds a
`CombatHudFrame` — nearest-first `CombatHudContact`s with screen position
(clamped to the edge with `clearOfOwnShip` so markers never sit on the
player's own ship readout), the selected `EntityId`, the own-ship
`CombatHudShip`, and optionally the target ship. For remote play these come
straight from the `ServerProtocol` `EntitySnapshot`/`EntityContentSnapshot`
lists, including per-voxel state used to draw the ship silhouette layouts
(cached per `definitionKey`). It draws brackets and edge arrows, the enemy
list, and hull/shield/energy/rocket-bay status panels with `UiPainter`
primitives; L/V/B minimize the list, the panel, or toggle the own-ship view.
Selection state stays with the caller (`cycleTarget`), not the widget.

### HudOverlay

`HudOverlay` (`src/ui/hud/hudoverlay.h`) is a draggable, resizable,
minimizable window rendered on a `ScreenQuad`: text lines plus an optional
primary action button. `GamePlayInput` routes mouse events to it before
flight input, and its focus state (with `GamePlay::mouseCursorFree`) decides
whether the mouse steers the ship or the UI. It survives GL context rebuilds
via `ContextDependant` (`beforeContextDestroy`/`afterContextRebuild`).

### UiControls toolkit

`UiControls` (`src/ui/uicontrols.h`) is a retained-mode interaction model for
menus and settings screens: the screen owns values, the control set owns
focus/press/popup/text-editing state, and every interaction emits a
`UiAction` the screen applies. Kinds are Button, Toggle, Select (with
popup), Slider, and TextInput; navigation works by pointer or `UiKey`
(Up/Down/Tab/Activate/Cancel...). `UiControlRenderer` (`uicontrolrenderer.cpp`)
draws the set with `UiPainter`, `UiTheme` (accent/background/disabled colors
from `UiStyle`), `UiLayout` (logical pixels ↔ normalized coordinates), and
`UiFont` (the voxel bitmap font in `voxelfontconstants.h`). `UiTextInput` is
a single-line editor with caret, selection, and font-supported character
filtering; `UiTooltip` shows delayed hover help (0.5 s) without a GL context.
The suite is covered by `test/ui/testuicontrols.cpp` (theme/layout, control
behavior, tooltips) and `test/ui/testconfigurationmenu.cpp`.

### Conquest campaign UI

The [conquest campaign](campaigns-and-combat.md) adds three full-screen UIs
under `src/campaign/conquest/ui/`:

- `ConquestMap` — the strategic screen: system nodes and lanes drawn as
  panel/wire primitives, pan and wheel-zoom, engagement selection, travel,
  briefing and report flow, and an `engage` callback into combat. It owns a
  `ConquestStation`.
- `ConquestStation` — the docked screen with market, jobs, shipyard, hangar,
  armoury, bar/news and heat-map tabs over station background art. All state
  lives in `ConquestSession`; the screen only presents it and emits actions.
  Ship previews render cached per-hull voxel layouts.
- `ConquestMapView` — the map as a voxel scene inside the client's `World`:
  sun, orbiting bodies, bases, belts, jump points and one ship per fleet on
  the XZ plane, camera straight above. It is rebuilt after every scenario
  load and only displays — nothing in it collides — while cosmetic particles
  (corona, engine trails, fight tracers) animate over the session state.

## Verified behaviors

- `test/ai/testboardcomputer.cpp` — move/rotate sign conventions and the
  reproducible per-ship random stream.
- `test/ai/testfighttask.cpp` — archetype defaults from `ShipType`, dormant
  engagement ranges, fighter/cruiser target preferences, squad shared
  targets, projectile lead, unit-vector engine inputs, interceptor braking,
  reactor recharge bursts, skill blending/validation, tracking slew rates,
  accuracy calibration, and scatter-volley statistics.
- `test/ai/testflightplane.cpp` — leveling, cruise return, spawn projection,
  combat exemption, and waypoint projection.
- `test/ui/testhud.cpp` — crosshair math, crosshair selection, lead
  alignment, timed notices.
- `test/ui/testcombattargets.cpp` — snapshot target cycling, crosshair
  nearest, marker clearance.
- `test/ui/testuicontrols.cpp` — theme/layout, control interactions, tooltips.
