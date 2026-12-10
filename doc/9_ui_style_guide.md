# UI style guide

## Direction and existing evidence

Keep the current flat, dark flight-console style: square panels, restrained cyan
accents, thin borders, bright atlas text and compact, clearly grouped information.
Do not bring the retired voxel letter/mesh widgets back as decoration.

This guide is grounded in `MainMenu`, `CombatHud`, Contracts' `StationOutfitter`
and Conquest's station/map screens. They already share this visual language, but
have slightly different hard-coded colors, text sizes and input implementations.
The tokens and interaction rules below standardize those conventions; they do
not describe a completed migration of every screen.

## Color and hierarchy

| Token | Default RGB | Use |
|---|---|---|
| Background | `0.025, 0.045, 0.075` | Full-screen backdrop |
| Panel | `0.035, 0.065, 0.10` | Grouped information |
| Surface | `0.055, 0.105, 0.15` | Interactive rows and inset controls |
| Accent | `0.30, 0.83, 0.90` | Focus, section headings and active controls |
| Text | `0.90, 0.97, 1.0` | Primary labels and values |
| Muted | `0.48, 0.63, 0.71` | Supporting information |
| Disabled | `0.40, 0.47, 0.53` | Unavailable controls, never hidden |
| Danger | `1.0, 0.32, 0.22` | Hostiles, errors and destructive actions |
| Target | `1.0, 0.82, 0.30` | Selected combat target |
| Hull | `0.45, 0.95, 0.45` | Hull integrity |
| Energy | `0.65, 0.65, 1.0` | Energy |

Use the accent sparingly; it is not the text color for every row. Keep semantic
colors independent of the cosmetic accent. Labels, borders, brackets, check
marks and numeric values must convey meaning without relying on color alone.
Never recolor authored ship voxels when changing the UI theme.

Keep the primary action and current section obvious. Put state/value beside its
label, and put errors beside the affected flow rather than only in a log.
Full-screen backdrops stay opaque. Panel opacity affects control surfaces, not
text, focus outlines or error labels.

## Typography and spacing

Continue using `UiFont` and `data/ui/fonts/voxellancer-flight.dds`. No second font
renderer or asset generation is needed. Use uppercase for brands, section
captions and compact status labels, not every long description.

New library layouts use logical pixels referenced to 1280 x 800:

| Role | Logical size |
|---|---|
| Brand/title | 42 |
| Section heading | 20 |
| Control/body | 18 |
| Hints/status | 14 |
| Standard button height | 52 |
| Dense/settings row height | 44 |
| Control padding | 12 |
| Dense row gap | 8 |

These are consolidated tokens, not a requirement to immediately rewrite all
existing normalized HUD coordinates. Existing HUD text spans approximately
0.012-0.027 screen height; the main-menu brand is approximately 0.052.

Align related labels and values, use consistent inset padding, and reserve space
for status/hints below scrollable content. Do not solve overflow by repeatedly
shrinking text. Scroll long settings/options lists and reveal keyboard focus.
Keep projected contact markers anchored to the target, not a scaled UI canvas.

## Component interaction contract

| Component | Required behavior |
|---|---|
| Button | Visible default, focused, pressed and disabled states; release activates only the enabled control that captured the press |
| Toggle | Persistent checked indicator and On/Off label; pointer, Enter and Space operate identically |
| Select/dropdown | Explicit current value and disclosure indicator; arrows select options; Enter/Space commits; Escape/outside click cancels |
| Slider | Label and numeric value, visible track/thumb; drag capture; Left/Right steps and Home/End reach limits |
| Focus group | Up/Down and Tab/Shift+Tab skip disabled controls; keyboard focus is visible and scrolls into view |
| Scroll region | Same clipping and offset for drawing and hit testing; wheel scroll; focused controls remain reachable |
| Hover tooltip | Supplementary help after 0.5 seconds over a control, including disabled controls; passive, wrapped, viewport-clamped and suppressed during input/dropdowns |

Only one dropdown may be open in a control group. Its popup stays inside the
viewport and may open above the field. An outside click dismisses it without
activating an obscured control. Dismissal restores focus to its field. Closing
the popup must not also close the menu. Page changes cancel pointer capture and
popups; disabling/removing a control cannot leave it activatable.

Focus is not gameplay authority: components emit actions, and the owning screen
validates and applies them. Campaign/session logic remains outside the library.

Tooltips use an opaque dark panel, accent border and small text. Keep them brief
and explanatory; they must not replace labels or required instructions. Wrap
words and explicit newlines at the normal font size, split overlong words, and
mark vertical overflow with an ellipsis. Prefer placement below/right of the
pointer, flipping above/left near an edge. Clicks, navigation, scrolling, focus
loss and layout/page changes dismiss help. Hovering a new control or changing its
help text restarts the delay; ordinary pointer motion within a control does not.

## Configuration policy

Expose a small set of coherent settings instead of individual widget colors:

| Setting | Policy |
|---|---|
| Base/accent color | Cyan default; a few readable presets in Settings; RGB hex override in the saved INI. Changes focus/active decoration, not semantic colors |
| UI scale | 75-150%, 100% default; scale geometry, spacing, text and hit areas together |
| Panel opacity | 60-100%, 88% default; keep labels and outlines opaque |
| Font, border radius and individual spacing | Shared style tokens, not user preferences |
| Danger/hull/energy colors | Fixed semantic tokens for now; a future accessibility palette must be coordinated and tested |
| World projection, aiming and ship visuals | Never changed by UI settings |

Store these under `[ui]` in the existing user `settings.ini`: `accent` is six hex
digits without `#`, `scale` is a multiplier and `panelOpacity` is a fraction.
Invalid/non-finite values must produce an explicit configuration error rather
than silently clamping or silently using defaults. Defaults apply only when the
setting is absent. Live changes become persistent through **Save settings**.
Custom accents must retain at least 3:1 sRGB contrast against the control
surface; too-dark colors are rejected instead of hiding focus indicators.

The initial library consumer is the main menu, including scenario/mode/settings
pages. Theme settings apply to migrated controls; existing campaign screens and
HUD layouts retain their current presentation until they are explicitly migrated.
Do not claim global scaling while those screens still use normalized geometry.

## Layout/rendering contract

Convert logical pixels to normalized `UiPainter` coordinates in one place. The
base resolution factor is `min(framebufferWidth / 1280,
framebufferHeight / 800)`; multiply it by the requested UI scale. The logical
viewport is the framebuffer size divided by this factor. Center/adapt layouts
within that viewport and scroll overflow rather than scaling a fixed canvas off
screen. Convert window-space cursor input through normalized coordinates into
the same logical space, so Retina and standard-density hit regions agree.

Render through `UiPainter`/`UiFont`; clip scroll contents and preserve surrounding
OpenGL state. Controls must be testable without a GL context. Do not open a
game window for visual checks without the user's approval.

## Adoption

See the [component inventory](8_ui_elements.md) for the complete HUD list and
remaining toolkit gaps. Prioritize shared controls and one real screen over an
unused showcase. Text editing, dialogs, tabs and tables can follow as
real consumers are migrated; do not pretend a drawing primitive implements their
focus, input and accessibility behavior.
