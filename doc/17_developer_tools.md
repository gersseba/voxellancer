# Weapon range, effect tools, and settings

## Weapon test range

Choose **Scenarios > Weapon Test Range**, or:

```sh
cmake -DMODE=Run -DRUN=WeaponRange -P tools/agent-check.cmake
```

Fly a single-gun fighter with unlimited energy against a shielded, stationary
C306, the largest available ship. **0** resets the fighter and target. This
standalone local test does not use a server or alter campaign progress.

**F3** opens the virtual base, the campaign's station screen with unlimited funds
and every item of every tier. Buy and fit gear for the practice fighter in its Trade
and Armoury tabs; the Tuning tab (the bar's place) holds live gun, rocket and effect
sliders. From another mode it enters the local weapon range. Drag sliders, or use
Up/Down to select a stat and Left/Right for fine adjustments. F3, U or Esc close the
base and a changed fit restarts the range with it. The local simulation pauses while it is open.
Changes affect local guns and new projectiles immediately. **SAVE** keeps
the selected gun's configuration across launches; other drafts remain unsaved.
Reset restores authored INI defaults and must also be saved to keep the reset.
Guns expose velocity, cadence, energy, range, shield/hull damage, scatter,
pellets, and common propagation radius/angle/fraction controls. A narrow cone drills into the hull;
a wide cone spreads damage. There is no separate penetration setting.
The range retains unlimited energy. Remote servers are never tuned here.

**F3, then the Tuning tab's MAP** tunes the campaign map's sun effects (solar flares
and sparks) live: F3 also opens over the campaign map, and the map stays visible
beside a narrow panel.

**F3, then the Tuning tab's EFFECTS** opens live combat-effects controls with an animated preview.
Use **Q/R** to cycle the guns with their own effects, hull/spherical shields, and global settings.
Drag sliders or use the arrow keys to adjust muzzle flashes, projectile shapes,
trails, impacts, recoil, shield idle/hit/break/recharge effects, camera kick, colors, and rendering
budgets. **RESET EFFECT** restores the selected group. These visual settings
apply to local rendering and affect only your client.
**SAVE EFFECT** persists only the selected gun/shield/global effect group;
reset is live but does not overwrite the saved configuration.
The preview animates while the local simulation stays paused.
Both editors use the same schema-driven numeric controls, bounds checking,
slider/fine-adjust handling, and rendering. Gun edits apply to the next shot
without reattaching; projectiles already in flight keep their damage profile.
Effect edits apply on the next rendered animation frame.

## Isolated effect analysis

The **start effect lab** VS Code task builds/opens an isolated browser scene
using the real combat-effect model and renderer, without ships, gameplay or
audio. **Space** pauses, **Right** steps, **R** restarts.
For automated frame-by-frame capture after building the browser target:

```sh
node tools/capture-effects.mjs --group plasmamortar --effect impact --fps 60 --frames 60 --out build/effect-captures/blast-impact
```

This captures every fixed-step frame, including frame zero and the fade-out,
as PNGs, plus a contact sheet, an offline scrub/playback page, and JSON with
timestamps, exact configuration, visible-pixel bounds/brightness metrics, and
image hashes. The tool uses Node.js 22+ and local Chrome/Chromium; no packages
or hosted services are needed. See [effect lab options](3_buildinstructions.md#effect-lab-and-frame-capture)
for isolated shield effects, configuration overrides, and reproducible comparisons.

## Settings and audio

**Esc > Settings** includes independent **Music** and **Sound effects** toggles.
Sound effects covers weapons, engines, explosions, and combat cues; spoken
mission dialogue remains audible. No background music track is currently
configured. Changes apply immediately, including to playing/looping sounds.
**Save settings** persists general/audio preferences, not unsaved weapon or
effect drafts. There is no automatic save for these configuration menus.

Preferences and explicitly saved gun/effect groups share `settings.ini` in the
user configuration directory (`~/.voxellancer` on macOS/Linux,
`%APPDATA%/voxellancer` on Windows). The browser keeps it in local IndexedDB
storage for that site; clearing site data removes it. Save feedback reports
pending, completed, or failed browser writes. Weapon tuning remains a local
developer override and does not change remote server rules.
