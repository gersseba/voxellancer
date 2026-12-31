---
type: architecture
title: World Simulation, Physics, and Collision
description: The authoritative per-tick simulation kernel. WorldLogic phases, God spawn/despawn scheduler, Physics and Movement, CollisionDetector and WorldTree broadphase, WorldObjectComponents and handler subsystems, and the EventPoll/Mission scripting trigger layer.
tags: [architecture, world, physics, collision, worldtree, events, missions]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
sources:
  - id: openwiki-source-8926abec0d4cf04126788739
    resource: repo://src/client/inputpredictor.cpp
  - id: openwiki-source-4d17a669f7978ed796e1380f
    resource: repo://src/collision/shieldcontact.cpp
  - id: openwiki-source-11effaa43ec0e9d1206994a9
    resource: repo://src/gamestate/gameplay/gameplay.cpp
  - id: openwiki-source-dd6600ebcef6778c27688c55
    resource: repo://src/gamestate/gameplay/running/gameplayrunning.cpp
  - id: openwiki-source-f3b131cfec992caceffcc7b6
    resource: repo://src/server/main.cpp
  - id: openwiki-source-5755e4066d8d2af940b39780
    resource: repo://src/simulation/simulationsession.cpp
  - id: openwiki-source-88a5169333bdd0c9cb68bd8f
    resource: repo://src/utils/flightplane.cpp
  - id: openwiki-source-7b722948afd514b26fa2b16c
    resource: repo://src/utils/simulationtickrunner.h
  - id: openwiki-source-56269a4ef6628765b5d62351
    resource: repo://src/world/basescenario.cpp
  - id: openwiki-source-7baa5ea3495f51ad7d52ba5d
    resource: repo://src/world/god.cpp
  - id: openwiki-source-d822b999e031aa3b7a0868ab
    resource: repo://src/world/world.cpp
  - id: openwiki-source-16a156df6b8a42ef80dacc61
    resource: repo://src/world/worldlogic.cpp
  - id: openwiki-source-42eade458ade851bd08201c8
    resource: repo://src/worldobject/ship.cpp
  - id: openwiki-source-21c13e08029057e33ca84ebd
    resource: repo://src/worldobject/ship.h
  - id: openwiki-source-7d54c53d91c204a211ae0787
    resource: repo://src/worldobject/worldobject.cpp
  - id: openwiki-source-ae23635257bfb1829e540daa
    resource: repo://test/simulation/testsimulationsession.cpp
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
---

# World Simulation, Physics, and Collision

The server-side simulation kernel owns every authoritative physical fact about the arena: where bodies are, how fast they move, what they hit, what breaks, and when scripted conditions fire. This page explains the per-tick pipeline that turns queued impulses and Lua intent into voxel-level damage, split hulls, wreckage, and mission state changes.

> Related pages: [Campaigns and Combat](campaigns-and-combat.md) for scenario flow and win/loss handling, [Voxel Ships and Damage](../concepts/voxel-ships-and-damage.md) for the voxel destruction model, [Client–Server Simulation](client-server-simulation.md) for how the server snapshot reaches clients, and [Lua Scripting](../integrations/lua-scripting.md) for the script binding layer.

## Architectural Role

The simulation kernel is the single writer of authoritative game state. Clients render and predict; the server decides. Every tick the kernel runs a fixed sequence: flush pending lifecycle work, integrate movement, gather voxel impacts, resolve damage, collect shield contacts, split damaged hulls, clean up wreckage, then advance scripts and mission triggers. Keeping this order deterministic is what makes the server the source of truth and keeps combat reproducible.

Three subsystems cooperate:

- **World** is the global singleton (`World::instance()`) that owns the simulation services and the object registry.
- **WorldLogic** is the fixed per-tick pipeline; it mutates the world in place and is the only path that changes authoritative physical state.
- **God** is the deferred spawn/despawn scheduler; it validates and applies lifecycle requests at phase boundaries so no object appears or vanishes mid-integration.

Scripts and missions are inputs to the kernel, not drivers of it. Lua spawns things by asking God and observes outcomes through EventPolls; it never touches physics directly.

## WorldLogic: the per-tick update pipeline

`WorldLogic::update(deltaSec)` runs the simulation forward by one frame in a strict order. The pipeline brackets all mechanics with two lifecycle flushes so that objects spawned or scheduled this frame never participate in the same frame's integration.

<!-- openwiki: mermaid parse failed and this diagram was converted to a text fence so it does not break rendering. Fix the diagram source and restore the mermaid fence. Parser error: Heuristic: an unescaped angle bracket inside a label breaks rendering; rephrase the label. -->
```text
flowchart TD
    subgraph Frame["WorldLogic::update per tick"]
        A["god.spawn()<br/>apply queued spawns"] --> B["mover.moveWorldObjects()<br/>integrate acceleration, thrust, damping"]
        B --> C["collect impacts<br/>moveAndCollectImpacts + moveProjectilesAndCollectImpacts"]
        C --> D["damager.applyDeltas(impacts)<br/>voxel + impulse damage"]
        D --> E["garbageCollector.applyOnGarbageWorldObjects()<br/>queued destruction callbacks"]
        E --> F["collect shield contacts<br/>checkShieldContacts on moved objects"]
        F --> G["damageImpacts()<br/>forward unresolved voxel impacts to DamageImpactGenerator"]
        G --> H["impacts()<br/>resolve shield contacts into hullDamageImpacts"]
        H --> I["damageImpactGenerator.spawn()<br/>visual/audio effects"]
        I --> J["projectilesInUpdate<br/>detonate rockets, dampen bullets"]
        J --> K["splitDetector.searchSplitOffs<br/>find detached voxel clusters"]
        K --> L["wrecker.detectWreckedObjects<br/>recoil + hull damage on split parts"]
        L --> M["wrecker.applyOnWreckage<br/>schedule wreck removal"]
        M --> N["god.remove()<br/>apply queued despawns"]
    end
    style Frame fill:#eef,stroke:#557
```

Key invariants and phase semantics:

- **Spawns first, despawns last.** `god.spawn()` at the top and `god.remove()` at the bottom mean a candidate that fails its spawn collision check this frame is dropped before it can affect movement, and a scheduled removal never outlives the frame that produced it.
- **Movement precedes collision.** `mover.moveWorldObjects(deltaSec)` integrates acceleration, engine thrust, friction, and angular damping into transforms; only then does the world gather impacts against the new positions.
- **Impacts are collected, then resolved.** `moveAndCollectImpacts`/`moveProjectilesAndCollectImpacts` build a `std::list<Impact>`, which `damager.applyDeltas` turns into voxel damage and impulse damage. This separation lets collision detection run against the broadphase while damage application stays independent.
- **Shield contacts are a separate, post-garbage phase.** After queued destruction callbacks run, `checkShieldContacts` gathers `ShieldContact`s for every moved object, `impacts()` resolves them into per-voxel hull `DamageImpact`s, and `damageImpacts()` forwards any unresolved projectile hits to the `DamageImpactGenerator` for effects.
- **Structural splitting is derived from damage, not causes it.** `splitDetector.searchSplitOffs` finds voxel clusters that lost connectivity, `wrecker.detectWreckedObjects` applies recoil and hull damage to both the remaining object and each split-off, and `wrecker.applyOnWreckage` schedules wreck cleanup. Splitting therefore happens after all direct damage in the same frame.

The old prose said the pipeline brackets mechanics with lifecycle flushes and processes "shield/hull contact" before splitting. That ordering is preserved, but the current implementation gathers shield contacts *after* the garbage-collection phase and resolves them through `damageImpacts()` and `impacts()` before projectile cleanup and splitting.

## God: spawn/despawn scheduling and collision gathering

`God` (`src/world/god.h`) is the only sanctioned way to create or destroy `WorldObject`s during play. It exists so that scripts and handlers can request lifecycle changes at any time without invalidating iterators or colliding with a half-integrated object.

`God::spawn()` (god.cpp lines 49–98) processes the spawn queue:

1. For each candidate it **projects the ship's future state** via `projectObjectSpawn` (up to `k_maxSpawnAttempts`) and **levels** it with `projectObjectLevel` so a spawning ship is oriented and moving sensibly before it is checked.
2. It runs a **worldtree collision check** with `CollisionFilterIgnoringCreator` and a margin; a candidate that would overlap an existing body is rejected with a warning instead of being wedged into geometry.
3. Accepted candidates are leveled (`setLevel`), inserted into the world's `Ship`s, `WorldObject`s, and the `WorldTree`, and their `onSpawn()` hook fires.

`God::remove()` (god.cpp lines 132–160) deduplicates the removal set, then for each object runs `onDespawn()`, detaches engine/bullet/sound handles and scheduled-for-deletion hooks, unregisters from factions and ship lists, removes it from the `WorldTree`, erases it from the object registry, and finally deletes it.

Because both queues are applied only at the WorldLogic phase boundaries, mid-frame lifecycle requests from Lua (`apiSpawnShip`, `apiRequestDestruction`) are always deferred to a safe point.

## Physics and Movement

`Physics` (`src/physics/physics.h`) is the per-object integrator and impact collector. It owns mass (with an `updateMassFromVoxelCluster` path that adds the voxel cluster's mass), acceleration plus a transient `angularAcceleration` for recoil, directional damping and directional mass, and two impact-resolution entry points: `moveAndCollectImpacts` for world objects and `moveProjectilesAndCollectImpacts` for bullets/rockets. Recoil from applied voxel damage is accumulated into `angularAcceleration` and cleared each frame (`clearRecoil`).

`Movement` (`src/physics/movement.h`) is a generic `WorldObjectHandle`-driven helper that applies an acceleration/rotation over a bounded series of `k_timeSteps` and interpolates the transform. `GenericMovement` is the concrete free-moving implementation; `Bullet` and `Rocket` specialize its `update`/`postprocess` to add detonation or muzzle logic. `Mover` (`src/world/handler/mover.h`) batches this for the whole world: `moveWorldObjects` calls each object's `Physics::move`, while `moveWorldObjectsWithThrust` is the path used when engine thrust must be applied this frame.

## Collision detection and the WorldTree broadphase

The broadphase is the `WorldTree` (`src/worldtree/worldtree.h`): a dynamic axis-aligned tree of `WorldTreeNode`s (leaf and shadow nodes) whose leaves are `WorldTreeGeode`s — one per `WorldObject`, holding the object's AABB and a back-pointer. The tree self-optimizes up from modified leaves and exposes a templated `WorldTreeQuery<InsertStrategy>` plus `WorldTreeScanner` implementations (`WorldTreeScanner`, `WorldTreeSpecificScanner`, `WorldTreeFilteredScanner`) for AABB, ray, capsule, and nearest-body queries.

The narrowphase is `CollisionDetector` (`src/collision/collisiondetector.h/.cpp`), owned by each `WorldObject`. It maintains `m_voxelTree` (a voxel cluster tree for precise voxel hits) plus worldtree geodes for the object and each `WorldObjectCollision` subtree. It answers voxel, capsule, AABB, ray, and swept-geode checks, and `checkCollisions` produces `WorldObjectCollision` pairs while `checkShieldContacts` produces `ShieldContact`s. A `CollisionFilter` (or `CollisionFilterIgnoringCreator`, which excludes any candidate whose `creator()` matches) prunes pairs before the expensive voxel walk.

Collision results are typed: `VoxelCollision` carries the collided voxel and the two colliders; `WorldObjectCollision` carries the two `WorldObjectCollision` subtrees; `ShieldContact` (`src/collision/shieldcontact.cpp`) records that one object's AABB entered another's shield zone and exposes `voxeltreeNode()` so the impact phase can convert the contact into per-voxel hull damage.

## World and WorldObject lifecycle

`World` (`src/world/world.h/.cpp`) is a process-wide singleton (`World::instance()`). Its constructor builds the simulation services in order — `God`, `WorldLogic`, `WorldTree`, `EventPoller`, `Factions`, `ScriptEngine`, `MissionSystem`, `DamageImpactGenerator`, `SplitDetector`, `Wrecker`, `GarbageCollector`, and the `Mover`/`Damager`/`ElasticImpulseGenerator` handlers — and stores the global `deltaSec`. `World::update(deltaSec)` stores the frame time and runs the ordered per-frame services: `Player`, `WorldLogic`, `ScriptEngine`, `EventPoller`, `MissionSystem`, then each `WorldObject`'s `update`, and finally the `WorldTree` self-optimization. A client-side subclass adds presentation services (particles, sound, HUD) and updates them in the same ordered pass.

`World::reset()` destroys all current `WorldObject`s via `god.scheduleRemoval` + `WorldLogic::update(0.0001f)` (so destruction runs through the normal pipeline), resets the `Player`, and re-creates the simulation services in place. The singleton pointer never changes; scenario code clears the world by calling `World::instance()->reset()`, which rebuilds the services rather than swapping the global instance.

`WorldObject` (`src/worldobject/worldobject.h`) is the base for every physical entity. It owns its `CollisionDetector` and `Physics` (both `std::unique_ptr`), plus `CrucialVoxel`/`CockpitVoxel`/`FuelVoxel` handles, an optional `EngineState`, `WorldObjectInfo`, a `creator()` back-pointer, and a `Faction` membership. `WorldObjectComponents` (`src/worldobject/worldobjectcomponents.h`) is the composition root: it aggregates a `CollisionDetector`, a `Physics`, a `WorldObjectHandle`, and a `GenericEngineState` for one object, and `setObject` wires them to a concrete `WorldObject`. `Ship` extends `WorldObject` with engines, weapon hardpoints, ammo, shield and reactor voxels, an `AI `system, and a `ShipFormation`; `updateShipStatus` enforces hull-energy and explosion invariants.

## Damage feedback: DamageImpact, Damager, Mover, and Splash

The handlers close the loop from collision back into world state:

- `DamageImpact` (`src/world/helper/damageimpact.h`) is a typed, per-voxel damage packet (`DamageImpactType::kProjectile`, `kSplash`, `kHullContact`, `kShieldContact`) carrying a `WorldObject` pointer, a voxel, and a damage field. The `DamageImpactGenerator` accumulates them and spawns the corresponding visual/audio effect.
- `Damager` (`src/world/handler/damager.h/.cpp`) converts a list of `Impact`s into world changes. `applyDeltas` skips creator-filtered pairs, builds a `VoxelDamageAccumulator`, runs `ElasticImpulseGenerator` to convert relative momentum into impulse damage, pushes recoil into each participant's `Physics`, and applies the accumulated voxel damage.
- `Mover` batches movement across all objects so the integration phase is a single pass.
- Splash damage (grenades, area effects) is delivered as a `DamageImpact` of type `kSplash` from weapon code; it flows through the same accumulator and generator path as direct hits.

Because all of these run inside the WorldLogic frame, damage is always consistent with the just-integrated positions and is visible to the split/wreck phases in the same tick.

## Event polls and the mission trigger layer

Scripts observe the world through `EventPoll` (`src/events/eventpoll.h`). An `EventPoll` is an active-check object: `update()` polls its condition each frame and, when `poll()` returns true, fires a Lua callback through `EventHook`. Concrete polls cover the common triggers: `AabbEnteredPoll` fires when a registered object's AABB enters a named box (using `WorldTreeQuery` with a `WorldTreeFilteredScanner`), `WorldObjectDestroyedPoll` fires when a named object leaves the world, `MissionStatePoll` fires when a named mission reaches a state, and the timer family (`Timer`, `SingleShotTimer`, `LoopingTimer`) fires after delays. `EventPoller` owns every poll, forwards `update`, and provides `makePoll`/`createTimer` factories plus `removePoll`.

`MissionSystem` (`src/missions/missionsystem.h/.cpp`) is the scripting-driven campaign layer. It runs the active `Mission` scripts, exposes Lua-visible game state (`apiUpdateState`, `apiSetMissionActive/Failed/Succeeded`), and on each `update` ticks the mission `SystemOperations` then polls every `MissionStatePoll` it owns. Missions are how Lua scenarios react to the simulation without ever mutating physics directly.

## BaseScenario and the scenario classes

`BaseScenario` (`src/world/basescenario.cpp`) is the abstract base for runnable scenarios. Its script-facing API is three calls: `populate(GameScript* script, World* world)` runs the scenario's `populateWorld` on an explicit `World`, then flushes pending spawns with `world->god().spawn()` and starts that world's scripts with `world->scriptEngine().start()`; `reset(GameScript* script, World* world)` clears that world; and `eventPoller(GameScript*)` exposes the scenario's `EventPoller` for polls. `GamePlay::onScenarioChoosen` clears the previous scenario (`clear()`) before instantiating the selected one by class name, and the battle server (`src/server/main.cpp`) uses the scenario's `player()` as the preferred actor. The concrete scenario classes that remain in `src/scenarios/` are `aiduelscenario`, `largecombatscenario`, and `weaponrangescenario`; they subclass `BaseScenario` and implement `populateWorld` to set up their arenas.

## Where this layer is exercised

The per-tick invariants — spawn-before-move, damage-before-split, despawn-last, and the shield-contact resolution order — are what the combat, weapon, and formation tests lean on. Changes to phase order, impact ownership, or the god scheduling contract ripple directly into deterministic replays and multiplayer snapshots, so the pipeline above is the authoritative reference for safe modification.
