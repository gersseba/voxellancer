---
type: development-guide
title: Build and test workflow
description: Documents native and browser builds, the platform-neutral validation harness, focused test suites, dependencies, content tooling and benchmark workflows.
tags: [build, cmake, vcpkg, testing, native-dependencies, web]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
sources:
  - id: openwiki-source-90318d329ff8f3e5b4839a99
    resource: repo://.github/workflows/deploy-web.yml
  - id: openwiki-source-68180d68a9748362b67ca1a4
    resource: repo://.vscode/tasks.json
  - id: openwiki-source-d44494ef3e497fea81240ef8
    resource: repo://CMakeLists.txt
  - id: openwiki-source-65ddf3f0d6898783c85c7e24
    resource: repo://doc/3_buildinstructions.md
  - id: openwiki-source-4b8e7dce368774e92d99ea30
    resource: repo://test/CMakeLists.txt
  - id: openwiki-source-25ecb69d3fced3bda7053f97
    resource: repo://test/loader/test_ship_designs.py
  - id: openwiki-source-be8274ea950aa85081fbda9f
    resource: repo://test/main.cpp
  - id: openwiki-source-2a7b1b76e628a2ebd926f118
    resource: repo://test/maketest.cmake
  - id: openwiki-source-d4939e4b14b37d83d28e6f47
    resource: repo://tools/agent-check.cmake
  - id: openwiki-source-f74a019dddc60c1ae18cdb65
    resource: repo://tools/ship-designs.py
  - id: openwiki-source-2d91624eff54e273af6563a8
    resource: repo://vcpkg.json
  - id: openwiki-source-0b4864f8b98013d73ea2ee48
    resource: repo://web/CMakeLists.txt
generated: { by: "openwiki/0.9.0", at: "2026-12-09T20:56:10.071Z" }
---

# Build and test workflow

Voxellancer requires CMake 3.21+, C++17 and a bootstrapped vcpkg checkout.
The root `vcpkg.json` pins the registry baseline. GLM, Lua and SFML Network
are shared dependencies; the default `client` feature adds GLEW, GLFW and
SFML Audio. CMake independently gates `VOXELLANCER_BUILD_CLIENT`,
`VOXELLANCER_BUILD_SERVER` and `VOXELLANCER_BUILD_TESTS`. Native runtime targets
need Lua 5.5 and OpenMP; a headless server omits client graphics/audio. See
[quickstart](../quickstart.md) for a first-time setup path.

Bandit 1.1.4 remains in `lib/lib.zip`, not vcpkg; CMake extracts its headers
when tests need them. Initialize the graphical `glow` submodule after cloning:

```sh
git submodule update --init
```

Platform prerequisites are in
[build instructions](../../doc/3_buildinstructions.md).

## Platform-neutral harness

Run from the repository root on Windows, macOS or Linux:

```sh
cmake -P tools/agent-check.cmake
```

The script discovers a bootstrapped vcpkg checkout, configures the build,
builds the selected test executable, and executes it from the repository root.
It defaults to Release and `build/macos` on macOS, otherwise
`build/agent-vcpkg-stable` (reusing an existing Visual Studio stable build on
Windows). It rejects an existing build directory configured with another
generator or vcpkg toolchain rather than reconfiguring it.

Options precede `-P`: `-DCONFIG=Debug`, `-DBUILD_DIR=<path>`,
`-DVCPKG_ROOT=<checkout>`, `-DGENERATOR=<name>` and `-DTEST_ARGS=--only=Shield`.
`VCPKG_ROOT` need not be set when an existing build or a standard checkout
(`~/vcpkg`, `%USERPROFILE%\vcpkg`, `C:\vcpkg`, `/opt/vcpkg`, a `vcpkg` on
`PATH`) can be discovered. The harness does not install the compiler or
bootstrap vcpkg for you. `tools/agent-check.ps1` is a compatibility wrapper
around the CMake script.

Test mode's `-DSUITE=` selector chooses which Bandit executable to build and
run: `all` (default) builds `all_tests`; `client`, `campaign` and `combat`
build the focused `client_tests`, `campaign_server_tests` and
`combat_server_tests` executables respectively.

## Focused targets and tests

`test/CMakeLists.txt` recursively collects Bandit sources (`*/*.cpp`) into
`all_tests` when the client is enabled. Alongside it, the same sources are
split into three independently buildable executables: `client_tests`
(rendering-side code: client networking, UI, input, display),
`campaign_server_tests` (conquest campaign: map, session, economy, commands,
host and lobby) and `combat_server_tests` (combat runner, arena, server,
simulation, AI, collision). `all_tests` still holds everything, including the
engine basics that are in none of the three. Networking sources the engine
does not already compile are added to the test executables so they can link.

`protocol_tests` is a separate executable that does not link graphics, audio
or networking libraries. `server_tests` is enabled with the server;
`menu_tests` is a lightweight client-enabled executable covering the main
menu state. `OPTION_CREATE_SUB_TEST` enables additional per-subsystem test
subdirectories under `test/`. All test executables compile the engine sources
once into a shared `voxellancer-test-objects` object library via
`test/maketest.cmake`, so new suites reuse the same compiled engine code.

For a headless configuration, disable both the default vcpkg client feature
and CMake's client:

```sh
cmake -S . -B build/server-headless -DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON \
  -DVOXELLANCER_BUILD_CLIENT=OFF \
  -DCMAKE_TOOLCHAIN_FILE="<vcpkg>/scripts/buildsystems/vcpkg.cmake"
cmake --build build/server-headless --target voxellancer-server server_tests protocol_tests
```

This configuration has no `all_tests`; run its focused executables from the
repository root. Python ship-tool coverage is independent:
`python3 -B test/loader/test_ship_designs.py`. Bandit does not automatically
run that suite. Every test executable stops a hung run after `VL_TEST_TIMEOUT`
seconds (default 600, 0 turns it off) so a stuck test fails the process.

Tests follow subsystem ownership: `test/combat`, `test/campaign`,
`test/server`, `test/simulation`, `test/equipment`, `test/loader` and the voxel,
damage-forwarding and splitting suites are useful entrypoints. See
[damage mechanics](../concepts/voxel-ships-and-damage.md).

## Runtime tasks and benchmarks

```sh
cmake -DMODE=Run -DRUN=StartServer -P tools/agent-check.cmake
cmake -DMODE=Run -DRUN=StartClient -P tools/agent-check.cmake
```

StartServer opens a two-pilot Conquest lobby on port 27801; start it before
two concurrent StartClient invocations. A second concurrent StartClient takes
the `client-2` benchmark identity via a per-slot process lock. Other selectors
include LocalServer, ShieldShowcase, AiComparison, WeaponRange,
LocalLargeCombat and MultiplayerLargeCombat. Run mode defaults to StartClient.

Large-combat selectors run a seeded 800-ship battle for 1,800 server intervals.
`LocalLargeCombat` runs one integrated client; `MultiplayerLargeCombat` starts
one server waiting for two clients through concurrent launchers, waits until
the server listens, staggers the two window/GL context creations, and verifies
the three `benchmark-results/large-combat-<run-id>-*.json` reports (run ID,
role, two players, 1,800 measured intervals). `-DSQUAD_SIZE=1` through `400`
applies only to MultiplayerLargeCombat. These measurements are diagnostics,
not hosting-capacity guarantees.

VS Code provides **start game** (CMake LocalServer), **start browser game**
and **start effect lab** (Python `tools/run-web.py`). These launch actual
windows/browsers rather than being test-only tasks. Build the graphical
`voxellancer-shipviewer` separately for content review.

## Browser and capture tooling

The separate `web/CMakeLists.txt` requires Emscripten, GLM and Lua, builds the
`voxellancer-web` target for WebGL 2, preloads `data/`, and enables browser
filesystem persistence via `-sFORCE_FILESYSTEM=1 -lidbfs.js`. It must be
configured through `emcmake`. Use `python3 tools/run-web.py` or follow the
manual `emcmake` steps in the
[browser build instructions](../../doc/3_buildinstructions.md#browser-build).
Serve HTML, JS, Wasm and data together over HTTP; file URLs do not work.
The browser build runs the single-player conquest simulation locally in
WebAssembly; it does not need a hosted game server.

The `Deploy browser game` workflow
([deploy-web.yml](../../.github/workflows/deploy-web.yml)) builds the web
target on pushes to `master` with the pinned Emscripten SDK and deploys the
generated HTML/JS/Wasm/data to GitHub Pages.

The effect lab isolates the production combat-effect model/renderer. Its capture
tool requires Node.js 22+ and Chrome/Chromium, writes fixed-step PNGs and a
manifest, and cleans up its own browser/server. See
[combat effects](combat-effects.md) for reproducible capture commands and
[ship creation](../workflows/ship-creation.md) for reference-driven asset review.

## Auxiliary tools

- `tools/agent-check.ps1` — Windows compatibility wrapper; prefer the CMake
  harness directly.
- `tools/conquest-ui-test.sh` — runs the real client against a UI script
  (default `test/ui-scripts/conquest-smoke.txt`), saves frames as PNG under
  `$VL_SHOT_DIR` and prints a PASS/FAIL log; needs a display and takes window
  focus.
- `tools/capture-effects.mjs` — headless effect-frame capture for the browser
  effect lab (fixed simulation steps, manifest, contact sheet).
- `tools/gun-impact-gallery.py` — renders the `VL_GUN_GALLERY` dump of
  `all_tests` as PNG panels for gun-impact comparison.
- `tools/ship-designs.py` — standard-library-only voxel-model tools to
  `convert` legacy CSVs to the typed format, `pack` CSVs into compact `.vxl`,
  and `unpack` `.vxl` back to CSV; also validates layout rules and renders
  reference PNGs. See [content authoring](../workflows/content-authoring.md)
  and [ship creation](../workflows/ship-creation.md).
- `tools/pngtodds.py` — converts PNG images to single-mip DXT1 DDS files
  without third-party packages.
- `tools/run-web.py` — builds and serves the browser game or effect lab.
- `tools/generateluadoc.py` — generates Lua API documentation from C++ headers.
- `tools/compilemarkdown.py` — converts Markdown to styled HTML.
- `tools/run-local-macos.sh` — thin wrapper for
  `cmake -DMODE=Run -DRUN=LocalServer -P tools/agent-check.cmake`.
