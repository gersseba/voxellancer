---
name: ui-screenshot-testing
description: Capture and review real frames of Voxellancer's UI (station tabs, route, rewards, combat HUD) by reading the default framebuffer from a scripted local run. Use when checking UI layout, spacing, readability or asset quality.
---

# UI screenshot testing

Renders the real game, drives it into known UI states, saves frames, and reviews them.
OS screenshots (`screencapture`) are not usable: they need permissions the sandbox lacks.

## Rules

- **Ask the user before launching any game window.** On macOS the window takes focus
  and no GLFW hint prevents that (`GLFW_VISIBLE=false` yields blank frames).
- Tell the user roughly how long it takes (about 100 s for 8 frames) and stop the
  game and its `voxellancer-server` child afterwards (`kill <PID>`, no `pkill`).
- The hooks below are **temporary**. Mark them `TEMP-SHOT`, never commit them, and
  remove them when finished (`grep -rn TEMP-SHOT src`).

## Flow

1. **Add temporary hooks** (all inert unless `VL_SHOT_DIR` is set):
   - `src/ui/stationoutfitter.cpp`: define `std::string g_shotPath;`. At the end of
     `draw()`, when `visible()` or in flight, pace by `glfwGetTime()` (not frame counts, which stall when the window is
     occluded): every 3 s set `g_shotPath = dir + "/s<N>.ppm"` and increment `N`; 0.3 s later call `activate(<tab id>)` from a list (tab ids 60-65:
     overview, armory, market, shields, route, bar) so each tab is shown in turn.
   - `src/main.cpp` mainloop, after `game->draw()` and **before**
     `glfwSwapBuffers`: if `g_shotPath` is non-empty, `glBindFramebuffer(GL_READ_FRAMEBUFFER,0)`,
     `glReadBuffer(GL_BACK)`, `glReadPixels` RGB8 to a binary PPM, clear `g_shotPath`.
     Reading inside the HUD draw returns blank because the scene goes through the
     post-processing pipeline first.
   - `src/ui/mainmenu.cpp` `draw()`: when `VL_SHOT_DIR` is set, call `activate(0)`
     once (about the 300th frame) so Contracts starts without clicking.
2. **Build:** `cmake --build build/macos --target voxellancer -j 6`
3. **Run (after user approval):**
   `VL_SHOT_DIR=/tmp/shots build/macos/voxellancer -local-singleplayer -scenario contracts -nointro > /tmp/vl.log 2>&1 &`
   then wait ~100 s. The first shot is taken before the first tab switch, so it shows
   the overview; shots follow the tab list order shifted by one.
4. **Convert:** `glReadPixels` rows are bottom-up, so flip rows before converting
   (`sips -f vertical` is unreliable). Use python: read the 16-byte header
   `P6\n<w> <h>\n255\n`, reverse the rows, write a new PPM, then
   `sips -s format png in.ppm --out /private/tmp/shots/uN.png`.
   Wait for the conversion to finish before viewing; view by the `/private/tmp` path.
5. **Review** each PNG with the view tool against the checklist.
6. **Fix, rebuild, re-run** (ask again before each window). Remove hooks at the end.

## Checklist

- Text does not overlap other text, buttons or art; nothing is clipped at panel edges.
- Primary action is visually distinct; disabled controls are still recognisably controls.
- Current section/tab is obvious; hotkey hints are legible at 1280x800 and larger.
- Backgrounds have no seams or stretched/soft art; text stays readable over them.
- Status messages are relevant to the current screen and cleared when stale.
- Numbers, prices and states match the server status (e.g. missing voxels in red).

## States not covered by the tab loop

Reward cards, defeat/complete summary and the in-flight HUD need server state (win a
mission, lose the ship). Extend the hook to send `ContractActionKind::Ready`, or
capture in-flight with `flight == true` (frames are named `*_flight`).
