# HUD inventory and reusable UI library

This is the implemented HUD/UI inventory and the target for consolidating it.
"Screen-specific" means a feature exists, but cannot yet be used as an
independent control. A drawing primitive is not a complete interactive widget.
The [UI style guide](9_ui_style_guide.md) defines shared visual tokens,
configuration and interaction rules.

## Implemented flight HUD elements

| Element | Implementation and current scope |
|---|---|
| Aim crosshair and firing feedback | `ui/hud/hud`: screen-space crosshair follows mouse/gamepad aim; firing changes its emphasis. Aim direction is independent of drawing. |
| Local gun lead cue and alignment highlight | `HUD`: first hittable gun/target intercept, with the existing aim tolerance used by local firing. |
| Remote gun lead cue | `GamePlayScene::drawRemoteContacts`: projected intercept, aligned cue and first-contract aiming instructions; remote target selection stays with the scene. |
| Local contact brackets | `HUD`: scanned objects within 500 units, relation colors, selected-target outline and shield-status text. |
| Local off-screen contact arrows | `HUD`: edge-clamped directional markers; selectable by a short right-click with the crosshair over the marker. |
| Local target selection/readout | `HUD`: short right-click chooses the smallest overlapping marker; current target name appears at the bottom. Keyboard target cycling remains in `TargetSelector`. |
| Local speed/shield readouts | `HUD`: speed and shield status, suppressible where the scene supplies other readouts. |
| Mission title and objective banner | `HUD` with `TimedNotice`: authored duration, caption disappears half a second before the title. Lua/mission entrypoints remain supported. |
| Mission/general notification | `HUD` with `TimedNotice`: replacement message with an eight-second lifetime; also used by input configuration. |
| Contracts enemy markers | `GamePlayScene::drawRemoteContacts`: hostile brackets or off-screen cue, name, distance and behind label; does not mark co-op partners hostile. |
| Wingman marker | `drawRemoteContacts`: friendly distress-wingman cue, name and behind indicator. |
| Module tutorial annotations | `drawRemoteContacts`: shield-generator G, energy-generator E and weapon o markers with a legend in the introductory contract. |
| Conquest selected-enemy markers | `CombatHud`: normal/selected corner brackets and directional arrows; selected name and distance. |
| Hostile list | `CombatHud`: distance-sorted rows, hull bars, selection highlight, total and overflow count; L minimizes it. Up to six rows are displayed, not a scrollable list. |
| Ship detail panel | `CombatHud`: target/own title, functional-color rotating damage preview, hull/shield and optional energy percentages; V minimizes, B changes subject. |
| Own ship resource bars | `CombatHud`: shield, hull and weapon-energy fractions, low-energy emphasis. |
| Rocket ammunition/recovery row | `CombatHud`: rounds remaining and launcher recovery bar while ammunition remains. |
| Contracts flight-resource meters | `StationOutfitter::drawFlightResources`: shield HP/capacity/regeneration/delay and weapon energy/capacity/regeneration; uses authoritative Contracts data or local flight data. |
| Distress objective status | `drawFlightResources`: protect-wingman/rescue-bonus status during the encounter. |
| Flight action/objective strip | `GamePlayScene::draw`: hostiles remaining, station/reward actions, ready/waiting, spectator or end-of-run hints. |
| Focusable information window | `HudOverlay`: text lines, primary action, hide, close, minimize/restore, drag and resize; takes pointer focus explicitly. |
| Contracts information/status | `updateRemoteInfoOverlay`: mission/station information, credits, party readiness, request results and session-ended text inside `HudOverlay`. |
| Remote diagnostic readouts | `updateRemoteInfoOverlay`: server position, hull/shield, engine axes and up to six equipment rows, with overflow count. |
| Lobby/loading state | `GamePlayScene::draw`: connecting, waiting for players and session-ended labels. |
| FPS readout | `GamePlayScene::draw`: frame-rate text. |
| Weapon-range instructions/selection | `GamePlayScene::draw`: hotkeys and temporary selected-gun label. |
| AI comparison overlay | `GamePlayScene::draw`: A/B markers, watched-pair selection, experiment/skill values, shots/hits, win/hull results, time limit and controls. |

Conquest's Tab/Shift+Tab and T target-selection behavior lives in
`GamePlayScene::combatKey`, not in a drawing widget. HUD elements consume state;
they must not become authoritative simulation or campaign state owners.

## Other implemented UI building blocks

These are not all flight-HUD elements, but are useful candidates for the same
library rather than a second UI system.

| Element | Current implementation / reuse status |
|---|---|
| Text labels and weapon icons | Shared `UiFont`: atlas text, alignment, width fitting, screen/world placement and weapon icons. Font-size names are retained metrics, not voxel geometry. No general multiline layout/editing. |
| Panels, outlines, progress bars, brackets, arrows, crosshairs | Shared `UiPainter`, used by local `HUD`, `CombatHud` and `MainMenu`. Draws in normalized top-left screen coordinates with viewport aspect correction, nested scissor clipping and scoped GL-state restoration. |
| Theme and scaling | `UiTheme` and `UiMetrics`: shared palette/type/spacing tokens, validated accent/scale/opacity settings. `UiLayout` converts logical pixels to normalized drawing and pointer coordinates, including high-DPI displays. Applied to MainMenu first, not yet all HUD/campaign screens. |
| Timed labels | Shared `TimedNotice`: text replacement, expiry, no renderer dependency. |
| World/contact projection and marker hit testing | Shared `contactmarker.h`: readable screen margins, behind-camera handling and aspect-correct hit rectangles. |
| Slider value/row interaction | Shared `ConfigurationMenu` and `ConfigurationLayout`: drag-fraction mapping, fine adjustment and row selection. Rendering/focus are still supplied by the owning screen. |
| Focusable floating panel | Reusable `HudOverlay`; its title controls/action footer and text sizing are one composite, not independently reusable controls. |
| Buttons, toggles, selects and sliders | Shared `UiControls` interaction state and `uicontrolrenderer.cpp` presentation, used throughout `MainMenu`. Stable IDs, disabled states, press/release capture, focus traversal, explicit checked/value state and typed actions. Settings persistence stays in the owning screen. |
| Scroll region and dropdown popup | `UiControls`: vertical clipping/scroll offset, wheel scrolling, keyboard-focus reveal; one dropdown per group, disabled options, keyboard/pointer selection, viewport-safe placement and Escape/outside dismissal. Not yet a general inventory/list model. |
| Hover tooltips | Shared `UiTooltip` timing/wrapping/placement, attached through `UiControl::tooltip` and rendered by the control group. Half-second delay, disabled-control help, screen-edge flipping, normal-size wrapped text and overflow ellipsis. Passive: never captures focus or actions. Used by menu settings, Save and Resume. |
| Single-line text input | `UiTextInput` and `UiControls`: caret, selection, editing, clipboard, length limit and clipped horizontal text. The Conquest menu uses it for the server address; the screen owns the committed value. |
| Tabs and navigation cards | `StationOutfitter` and `ConquestStation`: active section, hotkeys and selected/disabled visuals. No shared tab-control API. |
| Inventory/list/table rows | Station market, armoury, jobs, crew, shipyard and hangar screens: selected rows, quantities, buy/sell/fit/mod actions. Some Conquest lists have page/scroll indices, not a generic scroll container. |
| Stat comparisons and equipment cards | Contracts weapon/shield displays; owned/stored state, prices, deltas and fit compatibility. Screen-specific. |
| Reward cards and debrief/stat panels | `StationOutfitter::drawRewards` / `drawSummary`: selection, confirmation and ready state. |
| Ship/equipment preview | `shippreview`, `StationOutfitter::drawShip` and `CombatHud::drawShip`: visual/functional ship projection, numbered mounts and missing/damaged cells. Different callers still provide their own interaction/presentation. |
| Gun/rocket/effect configuration | Developer `StationOutfitter`: sliders, selected field, reset/save, feedback and effect preview; uses `ConfigurationMenu`. |
| Route graph | `StationOutfitter::drawRoute`: connected/visited/selected nodes and travel confirmation. Specialized composite. |
| Strategic map and standing/report panels | `ConquestMap` / `ConquestMapView`: world-space map, pan/zoom, labels, picking, fleet/contact actions, briefing/results and faction standings. Not a basic widget. |
| Image/background panels | Menu/station screens: textured backgrounds, tint and transition/zoom. Not yet a common image widget. |
| Status/error/pending feedback | Menu connection/save errors, outfitter acknowledgement/pending errors and command results. Existing inline labels, not a shared notification system. |
| Ship-viewer controls | Ship/faction selection, visual/functional toggle and view/reset controls in `shipviewer/main.cpp`; another screen-specific consumer. |

## Reusable library goal

Build on `src/ui/`; do not reintroduce the voxel-widget hierarchy or add a
second renderer for each screen. `UiPainter` is a rendering foundation, not a
finished widget toolkit. Within its `draw` callback, primitives use `(x,y,w,h)`
or `(x,y)` in [0,1] with top-left origin. Text goes through `UiFont`. GPU
resources are lazy and context-managed; non-visual state and hit tests can be
tested without a game window.

Separate three responsibilities:

1. Drawing/theme/layout: geometry, text, spacing and visual states.
2. Interaction: focus, pointer capture, keyboard/controller navigation and activation.
3. Screen composition: game-specific data, callbacks and authoritative request/response feedback.

Keep the existing campaign, settings and selection owners. A generic button
should emit an action, not know about credits, buying, targeting or TCP packets.
Use labels, icons and focus/selection shapes as well as color.

## Missing or incomplete basic components

The initial library now supplies regular buttons, toggles, sliders, dropdowns, hover tooltips,
vertical scroll regions, logical scaling and keyboard/pointer focus/capture.
Main menu, mode selection, scenarios and settings use those controls; campaign
screens still own their bespoke controls. Remaining work:

| Priority | Component | Required behavior / current gap |
|---|---|---|
| First | Button / icon button adoption | Migrate station/viewer controls; add icon buttons when a consumer needs them. Regular button behavior is shared. |
| First | Focus and input routing adoption | Migrate other screens and add controller navigation. Menu input remains routed exclusively to MainMenu; no global multi-panel focus manager yet. |
| First | Layout adoption and composition | Move remaining normalized layouts to shared metrics/scale as appropriate; row/column/grid helpers remain future work. |
| First | Selectable list model | Reuse existing clip/scroll/focus machinery for inventories, jobs, crew and hostile lists; add selection, empty/loading states and virtualization if needed. |
| Next | Searchable combo box | Basic dropdown is implemented. Search requires text input. |
| Next | Radio group | Toggle is implemented; grouped mutually exclusive choices still need a shared API. |
| Next | Numeric stepper | Slider rendering/capture/focus is shared and uses the same range mapping as `ConfigurationMenu`. Editable numeric fields/controller fine adjustment remain. |
| Next | International text input | The single-line input currently supports only UI font glyphs, not Unicode or IME composition. |
| Next | Tabs / segmented selection | Shared active tab, disabled state, content switching and keyboard navigation. |
| Next | Popover / context menu | Basic hover tooltips are implemented. Interactive popovers, context actions and keyboard-focus descriptions still need a shared API. |
| Next | Modal dialog | Focus/input trap, explicit confirm/cancel, restore prior focus; useful for destructive purchases/sales or starting a new run. |
| Later | Table / sortable columns | Reuse list/scroll infrastructure; column alignment, sorting and consistent row actions. Existing market tables are specialized. |
| Later | Image/icon and preview containers | Aspect-preserving image fit, empty/error/loading states and clipped preview regions; keep ship rendering a specialized child. |
| Later | Notification/toast queue | Build on `TimedNotice` with severity, priority, stacking and optional action; current messages replace one another. |

Consolidate in that order rather than implementing a speculative full toolkit:
move existing controls into shared components, migrate one screen at a time,
then add genuinely missing interactions. The initial library is separate from
the preceding HUD retirement.

## Using the initial controls

Compose `UiControl` values with stable nonnegative IDs, logical `(x,y,w,h)` bounds,
labels and enabled states. `setItems` replaces the screen snapshot while retaining
valid focus/capture; `reset` cancels state on page changes. Selects carry options,
selected index and an optional custom-value label. Sliders carry a
`ConfigurationField`, current value, step and formatted value label.

```cpp
UiLayout layout(framebufferSize, theme.scale);
UiControl proceed{1, {20, 20, 400, 52}, "Continue"};
proceed.tooltip = "Return to the current game.";
controls.setItems({proceed},
    {20, 20, 400, 300}, layout.size());
controls.update(deltaSec);
painter.draw([&]() { controls.draw(painter, layout, theme); });
```

Convert a window cursor to normalized coordinates first, then call
`layout.logical(normalizedPointer)`. Route `pointerMove`, `pointerButton`,
`key` and `scroll` to the group. Positive scroll distances move down. Apply
returned `UiAction` values in the owning screen, then rebuild the snapshot.
Popup dismissal intentionally emits no action. The menu's existing input
routing consumes these events rather than forwarding them to flight controls.
Call `dismissPopup` before handling a screen-level Escape/back action.

For `Kind::TextInput`, supply `text` and `textLimit`; route GLFW character
events separately from key events to `textCharacter` or `textEditor()`. Editing
emits a `UiAction` with `text` on commit; Escape cancels. The owning screen
routes editing keys, clipboard operations and errors, and handles validation.
The current font supports English letters, digits, spaces and its punctuation
only; unsupported characters and over-limit insertions are rejected rather
than replaced. Unicode, IME composition, chat transport and browser clipboard
compatibility are not implemented.

Set `UiControl::tooltip` to add hover help; an empty string disables it. Advance
`update(deltaSec)` once per frame, even when the pointer is stationary, and call
`pointerLeave()` when the pointer leaves the window or the application loses
focus. The group handles control changes, clipping, disabled controls and
dismissal on clicks/navigation/scrolling. Help stays hidden during a drag or
dropdown, and only rearms after pointer motion following an input dismissal.
The standalone `UiTooltip` also exposes `hover`, `update`, `dismiss` and
`popup(viewport)` for other consumers without a graphics context. Layout uses
the same `UiFont::screenTextWidth` metrics as screen text, not estimated widths.

`MainMenu` is the integration example, including live appearance preferences and
explicit save/pending/failure feedback. Theme preferences use the existing
property loader and `SettingsStore`; saving preserves unrelated keys/groups.

## Retired voxel HUD

The old `Hudget` / `CircularHudget`, `HUDElements`, `HUDObjectDelegate`,
`ObjectHudget`, `CrossHair`, `AimHelperHudget`, `TextFieldHudget`, their
voxel geometry helpers and hide-animation hierarchy have been removed.
The unused `Letter` cluster class and `data/hud/` CSV meshes/fonts are removed
as well, along with `hud.arrowDistance`.

The surviving `HUD` is the local flight facade, not the old renderer. Its
screen-space replacements preserve aiming, local contact selection, lead
alignment, status labels and mission/Lua notifications. It no longer calls
`VoxelRenderer`; neither does the Conquest `CombatHud`.

Ship damage previews, strategic map models, station art and the ship viewer
remain: voxel ships are game data, not retired voxel UI widgets.
`UiFont`'s atlas-backed world text for loading/intro panels is also not voxel
geometry and remains supported.

## Validation

`test/ui/testhud.cpp` covers non-rendered aim, local selection/lead behavior,
stale target handles and timed notices. `test/ui/testcontactmarker.cpp`
covers projection and marker hit regions. `test/ui/testuicontrols.cpp` covers
theme validation, scale/DPI hit equivalence, capture, disabled controls, focus,
focus preservation when scaling/resizing, clipping/scrolling, dropdown
placement/dismissal and slider input. Settings tests
cover appearance persistence. Use the repository CMake harness;
see [build instructions](3_buildinstructions.md).
The same UI tests cover tooltip delay/reset, disabled controls, input suppression,
wrapping/truncation and viewport-edge placement at supported scales.

Visual acceptance still requires real frames of local scenarios, Contracts
and Conquest at supported sizes, including hidden HUD, menus and free camera.
Follow the UI screenshot skill and obtain approval before opening a game
window. Non-graphical tests do not establish visual spacing or readability.
