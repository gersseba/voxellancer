---
type: development-guide
title: Combat Effects, Particles, and the Web Effect Lab
description: How the voxel particle engine and combat effect stack (impacts, explosions, shield flashes) are modeled, rendered, tweaked in the browser Effect Lab, and captured frame-by-frame.
tags: [effects, rendering, particles, tooling, settings, capture, testing]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
sources:
  - id: openwiki-source-0a1be4e21a6e00b5ce4ebdca
    resource: repo://data/shader/voxelparticle/voxelparticle.frag
  - id: openwiki-source-091b3ec859fca47c13bfd107
    resource: repo://data/shader/voxelparticle/voxelparticle.vert
  - id: openwiki-source-23775c3de52f3ab95a13cb8b
    resource: repo://README.md
  - id: openwiki-source-c040b24d7af3d008d057d4f6
    resource: repo://src/ui/developerconsole.cpp
  - id: openwiki-source-042d6e920a28945ef1df19be
    resource: repo://src/voxeleffect/combateffectrenderer.cpp
  - id: openwiki-source-2629f88bd17f2ad9e3d61f5f
    resource: repo://src/voxeleffect/combateffects.cpp
  - id: openwiki-source-f9a56846b074270472805efc
    resource: repo://src/voxeleffect/combateffects.h
  - id: openwiki-source-84c22e52cb01540b497186ea
    resource: repo://src/voxeleffect/effectsequence.cpp
  - id: openwiki-source-9e476ab218a68549521cfa79
    resource: repo://src/voxeleffect/effectsequence.h
  - id: openwiki-source-ee5ddedd66ed6f8dae469c62
    resource: repo://src/voxeleffect/particlechecks/voxelparticleremover.cpp
  - id: openwiki-source-c25e5f9375bd3f8d7bda4550
    resource: repo://src/voxeleffect/voxelexplosiongenerator.cpp
  - id: openwiki-source-d469609598095b817727cba5
    resource: repo://src/voxeleffect/voxelparticleengine.cpp
  - id: openwiki-source-898c9f25fee2ac7d94bde54b
    resource: repo://src/voxeleffect/voxelparticleengine.h
  - id: openwiki-source-43fefcf1a85ee0eb4dc76181
    resource: repo://src/voxeleffect/voxelparticlerenderer.cpp
  - id: openwiki-source-ca6dcf91a1869cc323b8a8d4
    resource: repo://src/web/effectlab.cpp
  - id: openwiki-source-ad4c1bb134ad7c6457e50f84
    resource: repo://src/web/main.cpp
  - id: openwiki-source-05503bfeb17abff3049bf342
    resource: repo://src/world/clientpresentation.h
  - id: openwiki-source-d822b999e031aa3b7a0868ab
    resource: repo://src/world/world.cpp
  - id: openwiki-source-7768acd585f74ca2c13ef33e
    resource: repo://test/voxeleffect/testeffectsequence.cpp
  - id: openwiki-source-45adf46be1d625169d2a54e0
    resource: repo://tools/capture-effects.mjs
  - id: openwiki-source-e5f16f12834d4a9e509c9cf3
    resource: repo://tools/run-web.py
  - id: openwiki-source-0b4864f8b98013d73ea2ee48
    resource: repo://web/CMakeLists.txt
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
---

# Combat Effects, Particles, and the Web Effect Lab

Combat mechanics and cosmetic effects have separate owners. Damage comes from
the authoritative simulation; `CombatEffects` builds presentation boxes and
`CombatEffectRenderer` draws them. `EffectSequence` drives that same model for
isolated inspection, rather than substituting a mock animation.

## From damage event to rendered particle

```mermaid
flowchart TD
    subgraph Gameplay["Gameplay / world simulation"]
        Gun["Gun.cpp fire"]
        Bullet["Bullet.cpp impact"]
        Damager["Damager kick"]
        Mover["Mover impact"]
        Scene["GamePlayScene shieldHit and projectile events"]
    end
    Effects["CombatEffects model - bursts, trails, pulses, shields"]
    Boxes["build produces CombatEffectBox list"]
    Renderer["CombatEffectRenderer - combat.vert and combat.frag"]
    ParticleEngine["VoxelParticleEngine - explosions, debris, trails"]
    Gpu["VoxelParticleRenderer - voxelparticle.vert and .frag"]
    Gun --> Effects
    Bullet --> Effects
    Damager --> Effects
    Mover --> Effects
    Scene --> Effects
    Effects --> Boxes --> Renderer
    Bullet --> ParticleEngine
    Mover --> ParticleEngine
    ParticleEngine --> Gpu
```

This diagram shows how gameplay events feed the two presentation paths: the
box-based `CombatEffects`/`CombatEffectRenderer` stack for muzzle flashes,
projectile visuals, impacts, and shield pulses, and the instanced
`VoxelParticleEngine`/`VoxelParticleRenderer` stack for debris and explosion
voxels.

## CombatEffects: settings, bursts, shields, and trails

`CombatEffectSettings` defines nine groups: six gun groups (`pulselaser`,
`pulselasermk2`, `heavyautocannon`, `kineticrailgun`, `plasmamortar`,
`scattercannon`), `hullshield`, `sphereshield`, and a `global` group with
brightness, view distance, box budget, and camera kick. Each group carries a
fixed field schema (labels, min/max, integer flag) that the UI and the web lab
share, so sliders and keyboard fine adjustment obey the same bounds.

`CombatEffects` owns the live presentation state: muzzle/impact `Burst`s,
projectile `Trail`s, shield `ShieldPulse`s (hit, break, recharge), per-entity
recoil, and the camera-kick value. `fire()`, `impact()`, `shieldHit()`,
`shields()`, and the projectile bracket are called from gameplay;
`advance(deltaSec)` ages everything; `build(viewer, includeShieldIdle)`
converts the state into a flat `std::vector<CombatEffectBox>` clipped by the
global `BoxBudget`. Nearby simultaneous shield hits merge into one bounded
patch, and shield sweeps run at repeatable but randomized intervals derived
from the entity id.

`CombatEffectRenderer` turns each box into a 14-vertex unit-cube triangle
strip and issues one `glMultiDrawArrays` with additive blending
(`GL_SRC_ALPHA, GL_ONE`), depth test on, and depth writes off. It saves and
restores every GL state it touches so it can run inside the game, the
in-game developer preview, and the browser lab unchanged.

## VoxelParticleEngine: debris, explosions, and GPU streaming

`VoxelParticleEngine` lives in `ClientPresentation` next to `Player`, `Skybox`,
and `CombatEffects`; a headless server world throws if you ask for it. It
keeps a CPU `m_cpuParticleBuffer` of `VoxelParticleData` slots, a free-index
stack, and a dirty range (`m_gpuParticleBufferInvalid` plus begin/end). When
the free list empties the buffer doubles; when more than 512 dirty slots
accumulate between two free positions it flushes the old range early so a
single large spawn does not force one huge upload.

`addParticle` accepts a `VoxelParticleSetup` and a creator cluster; if
`VoxelParticleFutureCheck::intersectsIn` predicts the particle would intersect
its creator within 0.5 s the spawn is skipped, keeping debris from flashing
inside the ship that produced it. Removal is amortized: `VoxelParticleRemover`
walks a rotating window sized by `particle.checkinterval`, using a
`ThreadPool<VoxelParticleData>(4)` when `particle.multithreaded` is enabled,
and applies `VoxelParticleExpireCheck` and `VoxelParticleIntersectionCheck`.

On draw, `VoxelParticleRenderer` uploads the dirty range with `setSubData`,
then draws `drawArraysInstanced(GL_TRIANGLE_STRIP, 0, 14, m_bufferSize)` using
the shared `VoxelMesh` cube and per-instance attributes bound with divisor 1.
The vertex shader integrates `directionalSpeed` and `angularSpeed` from
`creationTime` to the uniform `time`, so the CPU never re-simulates positions;
the fragment shader discards fragments whose `f_deathTime` has passed.

## EffectSequence: fixed-step isolation for the lab

`EffectSequence` wraps `CombatEffects` plus a `ShieldEffectBody` and exposes
`frame(index)`. The constructor validates the group and kind, rejecting a
shield kind for a gun group and vice versa, and requires `fps` in 1..240.
`frame(index)` accepts 0..14400, restarts when seeking backward, then steps
the model at exactly `1/fps` per frame until it reaches the requested index,
so a given frame always produces identical geometry. For transient shield
captures it passes `includeShieldIdle=false` to `build`, suppressing unrelated
idle decoration; only `shield-idle` keeps the idle sweep. Settings changes are
picked up on the next `frame` call without rebuilding the sequence.

## Browser Effect Lab

Build the browser target using the [build workflow](build-and-test.md), then:

```bash
python3 tools/run-web.py --effect-lab --group sphereshield --effect shield-hit
```

`run-web.py` configures the `web/` CMake project with the Emscripten and vcpkg
toolchains, builds in Release, and serves the result at
`http://127.0.0.1:8000/voxellancer-web.html?scenario=effect-lab&group=...&effect=...`.
It requires an activated Emscripten SDK (`EMSDK`) and a bootstrapped vcpkg
(`VCPKG_ROOT`) and fails early with a clear message when either is missing.

In `src/web/main.cpp`, `main()` initializes properties, GLFW, and WebGL 2,
then calls `startEffectLab()` before reading the worldobject/equipment
property directories or constructing a `Game`. When the `scenario=effect-lab`
query parameter is present, `src/web/effectlab.cpp` constructs an
`EffectSequence` and a `CombatEffectRenderer` with a fixed camera
(eye 10,8,18, 35-degree FOV) and returns `true` so the normal game loop never
starts. No gameplay world or unrelated effect scene is required.

The lab exports a `Module.effectLab` JavaScript bridge built from the live
`CombatEffectSettings` schema: `describe()` returns groups and fields with
current values, `frame(index)` renders one indexed frame and reports box
count, visible pixels, peak and energy bounds, `set(group,key,value)` applies
a validated override, and `loadSettings(text)` writes `/effect-lab.ini` and
restores it. Authored defaults are used unless `saved=1` is requested. The
bridge never saves settings back.

With `capture=1` the lab draws frame 0 once and waits for the capture script.
Otherwise it installs keyboard controls (Space pause, Right step, R restart)
and runs `emscripten_set_main_loop` at the requested FPS, looping every 2
seconds for transient effects and 8 seconds for `shield-idle`.

## Frame capture with capture-effects.mjs

With an existing browser build, Node.js 22+ and Chrome/Chromium:

```bash
node tools/capture-effects.mjs --group pulselaser --effect muzzle --fps 60 --frames 30 --out build/effect-captures/pulse-muzzle
node tools/capture-effects.mjs --group sphereshield --effect shield-hit --frames 90 --out build/effect-captures/shield-hit
```

Use `--browser` or `CHROME_PATH` if browser discovery fails. The script starts
its own local HTTP server and a headless Chrome instance with SwiftShader,
drives the page over the DevTools protocol, and cleans up both processes on
exit. Existing output directories are rejected so a capture is never
overwritten. `--help` lists size, build directory and settings options.

Gun effects are `muzzle`, `projectile`, and `impact`; shield effects are
`shield-idle`, `shield-hit`, `shield-break`, and `shield-recharge`. A shield
kind is valid only for the `hullshield`/`sphereshield` groups. Transient shield
captures suppress unrelated idle decoration. Use `--settings <file>` and
repeatable `--set group.field=value` overrides for controlled comparisons;
invalid fields or ranges fail rather than being ignored.

Each screenshot is awaited before advancing, so frame time is exactly
index/FPS even when capture is slower than real time. Output includes all PNG
frames, a contact sheet, an offline playback/scrubbing `index.html`, and a
`manifest.json` with exact bounds/brightness metrics and a per-frame SHA-256.
`complete` becomes true only after every frame, the contact sheet, and the
report are written; any failure leaves a `capture-error.txt` and a nonzero
exit code.

Compare captures at the same FPS, viewport, camera, and renderer. Timing is
controlled, but pixel identity across GPUs or browser versions is not
promised. These are isolated production-renderer captures, not in-game
screenshots; full gameplay/UI review belongs to the screenshot-testing
workflow.

## Live local editing and scoped persistence

The weapon test range is a local, single-gun test with unlimited energy.
F2 opens the developer armory; T switches armory/tuning, and E opens the live
combat-effects panel with an animated preview that keeps running while the
local simulation is paused. Gun edits apply to new shots, not to the damage
profile of existing projectiles, and never tune a remote server.

Gun, rocket, and effect editors are local and save only the selected
configuration group. Sliders and fine keyboard adjustments share schema
validation and bounds. RESET changes the live draft but does not persist until
SAVE GUN / SAVE EFFECT is pressed; saving writes only that group into
`settings.ini` (via `SettingsStore` under `effects_<group>` / `weapon_<key>` /
`rocket_<key>`), leaving other unsaved drafts and general menu preferences
untouched. See the [README controls](../../README.md#weapon-test-range).

## Shaders and programs

- `data/shader/effects/combat.vert` / `combat.frag` — the
  `CombatEffectRenderer` program. The vertex shader passes position and color
  through `viewProjection`; the fragment shader derives a face normal with
  `dFdx`/`dFdy`, applies a fixed directional shade, and writes color plus a
  small emissiveness term so additive flashes bloom.
- `data/shader/voxelparticle/voxelparticle.vert` / `.frag` — the instanced
  particle program. The vertex shader integrates motion from per-instance
  spawn attributes; the fragment shader discards expired particles and routes
  color/emissiveness/normal through the shared `lib/voxel.frag` helpers.
- `data/shader/postprocessing/` — `screenquad.vert` with `blit.frag`,
  `blur.frag`, `combine.frag`, and `fxaa.frag` for the full-screen pipeline.
- `data/shader/starfield/starfield.*` — the starfield backdrop.
- `data/shader/voxelcluster/voxelcluster.*` — the main voxel ship renderer.
- `src/programs/blitprogram.*` and `stereoblitprogram.*` — the C++
  `BlitProgram` base copies a texture to an FBO through a `ScreenQuad`;
  `StereoBlitProgram` adds VR distortion coefficients, scale, and lens center.

## Tests and further reading

`test/voxeleffect/testeffectsequence.cpp` covers isolated sequencing,
deterministic replay after seeking, live settings changes, and validation of
group/kind/FPS/frame-index arguments. `test/voxeleffect/testcombateffects.cpp`
covers the model and settings behavior (trail expiry, shield attachment,
budgeting, recoil/camera kick bounds, previews). `test/settings/testsettingsstore.cpp`
covers scoped persistence. See [runtime](../architecture/runtime.md) for
console and menu ownership, and [shield/damage mechanics](../concepts/voxel-ships-and-damage.md)
before changing an effect to imply different gameplay behavior.
