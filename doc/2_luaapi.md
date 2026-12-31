Lua API bindings
================
generated from a47d65f

## squadbindings.h

    apikey createSquad(apikey leader);
    int joinSquad(apikey squad, apikey ship);
    int createPatrolWaypointsTask(apikey squad);
    int addPatrolwWaypointPoint(apikey task, const glm::vec3& point);
    int createDefendAreaTask(apikey squad, const glm::vec3& point, float range);
    int addDefendAreaPoint(apikey task, const glm::vec3& point);


## commonbindings.h

    bool valid(apikey key);
    int showMessage(const std::string& string);
    int playVoice(const std::string& soundFile);
    int setEventActive(apikey eventPoll, bool active);
    apikey createSingleShotTimer(const std::string& callback, float delta);
    apikey createLoopingTimer(const std::string& callback, float delta);


## worldobjectbindings.h

`spawn` places ships on XZ at Y = 0 and levels them with +Y up while preserving
their heading. World objects and projectiles are not projected. Leave enough
XZ spacing between authored ships; differences in Y no longer separate spawns.

    apikey playerShip();
    apikey createShip(const std::string& name);
    apikey createWorldObject(const std::string& name);
    int spawn(apikey worldObject);
    int remove(apikey worldObject);
    int setPosition(apikey worldObject, const glm::vec3& position);
    int setOrientation(apikey worldObject, const glm::vec3& orientation);
    glm::vec3 position(apikey worldObject);
    glm::vec3 orientation(apikey worldObject);
    int setShowOnHud(apikey worldObject, bool show);
    int setCanLockOn(apikey worldObject, bool lockon);
    apikey onWorldObjectDestroyed(apikey worldObject, const std::string& callback);
    apikey onAABBEntered(apikey worldObject, const glm::vec3& llf, const glm::vec3& urb, const std::string& callback);


## externalmissionbindings.h

    apikey missionStart(const std::string& name);
    apikey onMissionFailure(apikey missionKey, const std::string& callback);
    apikey onMissionSuccess(apikey missionKey, const std::string& callback);


## internalmissionbindings.h

    int missionSucceed();
    int missionFail();
    int missionMessage(const std::string& message);
    int missionFailureMessage(const std::string& message);
    int missionSuccessMessage(const std::string& message);


## squadbindings.h

    apikey createSquad(apikey leader);
    int joinSquad(apikey squad, apikey ship);
    int createPatrolWaypointsTask(apikey squad);
    int addPatrolwWaypointPoint(apikey task, const glm::vec3& point);
    int createDefendAreaTask(apikey squad, const glm::vec3& point, float range);
    int addDefendAreaPoint(apikey task, const glm::vec3& point);


## aibindings.h

Fly-to, patrol, and formation destinations are projected onto Y = 0. AI returns
gradually using its engines outside combat; fight tasks remain three-dimensional.

    std::string getFaction(apikey ship);
    int setFaction(apikey ship, const std::string& faction);
    float getFactionRelation(const std::string& factionA, const std::string& factionB);
    int setFactionRelation(const std::string& factionA, const std::string& factionB, float friendliness);
    apikey onAiTaskFinished(apikey aiTask, const std::string& callback);
    apikey createFlyToTask(apikey ship);
    int setTargetPoint(apikey flyToTask, const glm::vec3& point);
    apikey createFightTask(apikey ship);
    apikey createFightTaskWithArchetype(apikey ship, const std::string& archetype);
    int setFightTaskShootingSkill(apikey fightTask, float lead, float tracking, float accuracy);
    int addFightTaskTarget(apikey flyToTask, apikey worldObject);
    apikey taskExecutor(apikey aiTask);

`createFightTask(ship)` chooses `fighter` or `cruiser` from the ship's
`[general] archetype` (Fighter, HeavyFighter and Bomber fly as `fighter`, every other class as `cruiser`). Scenario and mission scripts can override that choice
with `createFightTaskWithArchetype(ship, "fighter")` or
`createFightTaskWithArchetype(ship, "cruiser")`. The opt-in
`createFightTaskWithArchetype(ship, "interceptor")` uses relative-velocity
range control, braking separation, and damped steering. `interceptor` is a
flight archetype, not a new ship class.

All three archetypes now use the same gun controller. Its independent,
normalized skills default to `[aiShooting] lead`, `tracking`, and `accuracy`
in [config.ini](../data/config.ini), currently 0.5 each. This intentionally
replaces the former archetype-specific firing accuracy and acquisition delay;
the default fighter/cruiser **flight** selection remains unchanged.

`setFightTaskShootingSkill(task, lead, tracking, accuracy)` returns 0 on success
or -1 with a warning for an unknown task or a non-finite/out-of-range value.
It leaves the previous settings unchanged on failure.

- Lead: 0 aims at current position; 1 uses the perfect constant-velocity
  projectile intercept. Intermediate values blend those points.
- Tracking: 0 slews the crosshair at 5 degrees/second; 1 immediately follows
  the desired aim point. Target switches retain the crosshair position.
- Accuracy: 0 applies strong symmetric jitter calibrated near 10% hits in
  stationary reference tests with perfect lead/tracking; 1 adds no jitter.
  Actual combat rates depend on geometry, motion, weapon spread, and mounts.

```lua
local task = createFightTaskWithArchetype(ship, "interceptor")
setFightTaskShootingSkill(task, 0.7, 0.4, 0.6)
addFightTaskTarget(task, opponent)
```

These skills apply to guns, not existing homing-rocket guidance. See the
[AI comparison guide](7_dogfight_ai.md) for the sixteen-pair controlled
evaluation scenario, calibration, and limitations.
Ship definitions require an `archetype` (the hull class) in the `[general]` section;
the fighter or cruiser flight AI follows from it. `maxSpeed` (units/s straight ahead), an optional
`acceleration` (units/s^2; default `maxSpeed` times the global dampening, and the
hull's own drag is `acceleration / maxSpeed`) and `turnRate` (degrees/s) there set a
hull's base handling independent of its mass and engine slot count; engines only scale it through an optional `thrust=` rating
(default 1) in their ini, which is the hook for engine upgrades. Hulls without
both keys keep the raw engine accelerations. Existing assets use their CSV dimension product as an
upper-bound size estimate, with the legacy 10,000-cell cutoff; this is not a
count of occupied voxels. Ships assigned to the same squad share the squad
leader's primary target when their flight type (fighter or cruiser) matches; mixed-type members
retain individual targeting. Ships outside squads also select independently.


Ini Objects
===========

## engines

 * candle
 * enginemk1
 * enginemk3
 * rocketthrusteragile
 * rocketthrusterheavy
 * rocketthrustermk1


## bullets

 * barrage_bullet, disruptor_bullet, heavyautocannon_bullet, kineticrailgun_bullet,
   plasmamortar_bullet, pulselaser_bullet, pulselasermk2_bullet, scattercannon_bullet
 * rocket_torpedo_child (what a torpedo splits into)

Every bullet needs an `[impact]` group with its range and damage.


## rockets

 * rocket_barrage, rocket_dart, rocket_hydra, rocket_seeker, rocket_stinger, rocket_torpedo

A rocket INI in `data/equipment/projectiles/` holds all its stats: `[general]` `speed`
and `cooldownTime`, `[impact]` `range`, `damage` (whole warhead) and `radius`,
`[homing]` `turnRate` and `seekerCone` (omit the group for an unguided rocket),
`[launcher]` `tier` and `size`, and `[shop]` `name`, `price` and `foundOnly`.
`src/equipment/rocketcatalog.cpp` lists the types.


## guns

 * barrage, disruptor, heavyautocannon, kineticrailgun, plasmamortar, pulselaser,
   pulselasermk2, scattercannon


## ships

 * the 84 roster hulls listed in `data/campaign/roster.txt`, generated by `tools/generate-ships.py`. A ship INI holds only general data (faction, class, speed, turn, hardpoint and engine directions); a ship without `mountable` lists accepts any equipment. Game-mode data sits in `conquest.ini` beside it (`[conquest]`: name, variant, tier ranges, price; `[loadout]`: default guns, shield, energy tier and thruster variant (`thruster=BALANCED|DRIVE|AGILE`); `thrusterTier` is a `low-high` range; a hull's shield, energy and cargo are not stored but counted from the shield, energy and cargo voxels of its model times the per-voxel values of `[voxel]` in `data/campaign/equipment.ini`), so another mode can add its own file. Generator inputs are in `tools/ship-targets.ini`; `generate-ships.py` also creates new ships (`--create`), re-places the special voxels of a hand-edited model (`--refit`) and always saves `<key>.png` next to the model (see the `ship-creation` skill);
   each ship's `faction` is the roster faction key (`federation`, `alliance`, `union`, `kingdom`,
   `trade_federation`, `bounty_hunters`, `rogues`, `syndicate`, `ashen`)

Each ship's `[general] faction` names its roster.


## colorcodess

 * engineSlot: 0x000E
 * hardpoint: 0x000D
 * shield generator: 0x000B
 * cockpit: 0x000C
 * fuel: 0x000F
 * crucial: 0xC00C
