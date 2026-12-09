---
type: development-guide
title: Combat effects authoring and capture
description: Explains local gun/effect editing, scoped persistence, shared production rendering and fixed-step browser frame capture.
tags: [effects, rendering, tooling, settings, capture, testing]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
---

# Combat effects authoring and capture

Combat mechanics and cosmetic effects have separate owners. Damage comes from
the authoritative simulation; `CombatEffects` builds presentation boxes and
`CombatEffectRenderer` draws them. `EffectSequence` drives that same model for
isolated inspection, rather than substituting a mock animation.

## Live local editing

The weapon range is a local, single-gun test with unlimited energy.
F2 opens the developer armory; from Contracts it enters the local range and
leaves the remote run intact. T switches armory/tuning. Gun edits apply to new
shots, not the damage profile of existing projectiles. They do not tune a
remote server.

F2 then E opens the effect controls, with gun, hull-shield, sphere-shield and
global groups. The preview continues animating while local simulation is
paused. Sliders and fine keyboard adjustments share schema validation and
bounds. RESET changes the live draft. SAVE GUN and SAVE EFFECT persist only
the selected group, not every unsaved draft or general menu preferences.
See the [README controls](../../README.md#weapon-test-range).

## Isolated browser effect lab

Build the browser target using the [build workflow](build-and-test.md), then:

```sh
python3 tools/run-web.py --effect-lab --group sphereshield --effect shield-hit
```

`src/web/main.cpp` selects this path before normal game/session creation.
`src/web/effectlab.cpp` constructs an `EffectSequence` and renderer with a fixed
camera and exposes frame/settings operations for capture. No Contracts server,
gameplay world or unrelated effect scene is required.

Interactive controls are Space (pause), Right (step) and R (restart).
Interactive playback repeats; automated capture explicitly requests consecutive
frame indices for a single event. Authored defaults are used unless `saved=1`
is requested. The lab can load settings for comparison but never saves them.

## Reproducible capture

With an existing browser build, Node.js 22+ and Chrome/Chromium:

```sh
node tools/capture-effects.mjs --group pulselaser --effect muzzle --fps 60 --frames 30 --out build/effect-captures/pulse-muzzle
node tools/capture-effects.mjs --group sphereshield --effect shield-hit --frames 90 --out build/effect-captures/shield-hit
```

Use `--browser` or `CHROME_PATH` if browser discovery fails. The script starts
its own loopback server and temporary browser profile, waits for the lab API,
and cleans up its own processes. Existing output directories are rejected.
`--help` lists size, build directory and settings options.

Gun effects are muzzle, projectile and impact. Shield effects are shield-idle,
shield-hit, shield-break and shield-recharge; the group determines which kind
is valid. Transient shield captures suppress unrelated idle decoration.
Use `--settings <file>` and repeatable `--set group.field=value` overrides for
controlled comparisons; invalid fields/ranges fail rather than being ignored.

Each screenshot is awaited before advancing: frame time is index/FPS even
when capture is slower than real time. Output includes all PNG frames, a
contact sheet, offline playback/scrubbing HTML and `manifest.json` with exact
settings, camera, browser/renderer, timestamps, box counts, visible-pixel
bounds/brightness metrics and per-frame SHA-256. `complete` becomes true only
after all frames and reports succeed; failures leave an error report and exit
nonzero.

Compare captures at the same FPS, viewport, camera and renderer. Timing is
controlled, but pixel identity across GPUs/browser versions is not promised.
Check the full event through fade-out rather than accepting a single attractive
frame. These are isolated production-renderer captures, not in-game screenshots;
full gameplay/UI review belongs to the screenshot-testing workflow.

## Validation and related systems

`test/voxeleffect/testeffectsequence.cpp` covers isolated sequencing and
`test/voxeleffect/testcombateffects.cpp` covers the model/settings behavior.
`test/settings/testsettingsstore.cpp` covers persistence. See
[runtime](../architecture/runtime.md) for console and menu ownership, and
[shield/damage mechanics](../concepts/voxel-ships-and-damage.md) before changing
an effect to imply different gameplay behavior.
