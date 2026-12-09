---
type: development-guide
title: Build and test workflow
description: Documents native and browser builds, the platform-neutral validation harness, focused suites, dependencies and benchmark workflows.
tags: [build, cmake, vcpkg, testing, native-dependencies, web]
verified:
  - by: openwiki/0.9.0
    at: 2026-12-09T20:56:10.071Z
---

# Build and test workflow

Voxellancer requires CMake 3.21+, C++17 and a bootstrapped vcpkg checkout.
The root `vcpkg.json` pins the registry baseline. GLM, Lua and SFML Network
are shared dependencies; the default `client` feature adds GLEW, GLFW and
SFML Audio. CMake independently gates `VOXELLANCER_BUILD_CLIENT`,
`VOXELLANCER_BUILD_SERVER` and `VOXELLANCER_BUILD_TESTS`. Native runtime targets
need Lua 5.5 and OpenMP; a headless server omits client graphics/audio.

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

The script discovers bootstrapped vcpkg, configures the build, checks the
combat/campaign include boundary, builds `all_tests`, and executes it from
the repository root. It defaults to Release and `build/macos` on macOS,
otherwise `build/agent-vcpkg-stable` (reusing an existing Visual Studio stable
build on Windows). It rejects incompatible existing generators/toolchains.

Options precede `-P`: `-DCONFIG=Debug`, `-DBUILD_DIR=<path>`,
`-DVCPKG_ROOT=<checkout>` and `-DTEST_ARGS=--only=Shield`. `VCPKG_ROOT` need
not be set when an existing build or standard checkout can be discovered.
The harness does not install the compiler or bootstrap vcpkg for you.
`tools/agent-check.ps1` is a compatibility wrapper.

## Focused targets and tests

`test/CMakeLists.txt` recursively collects Bandit sources into `all_tests`
when the client is enabled. `protocol_tests` is separate and does not link
graphics, audio or networking libraries. `server_tests` is enabled with
the server; `menu_tests` is a lightweight client-enabled target.
`OPTION_CREATE_SUB_TEST` enables additional subsystem targets.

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
run that suite.

Tests follow subsystem ownership: `test/combat`, `test/campaign`,
`test/server`, `test/simulation`, `test/equipment`, `test/loader` and the voxel,
damage-forwarding and splitting suites are useful entrypoints. See
[damage mechanics](../concepts/voxel-ships-and-damage.md).

## Runtime tasks and benchmarks

```sh
cmake -DMODE=Run -DRUN=StartServer -P tools/agent-check.cmake
cmake -DMODE=Run -DRUN=StartClient -P tools/agent-check.cmake
```

StartServer opens a two-pilot Contracts lobby on port 27801; start it before
two concurrent StartClient invocations. Other selectors include LocalServer,
LocalContracts, ShieldShowcase, AiComparison, WeaponRange, LocalLargeCombat
and MultiplayerLargeCombat. Run mode defaults to StartClient.

Large-combat selectors run a seeded 800-ship battle for 1,800 server intervals.
The two-client harness waits for readiness and verifies reports under
`benchmark-results/`, including IDs and completed interval counts.
`-DSQUAD_SIZE=1` through `400` applies only to MultiplayerLargeCombat.
These measurements are diagnostics, not hosting-capacity guarantees.

VS Code provides **start game** (CMake LocalServer), **start browser game**
and **start effect lab** (Python `tools/run-web.py`). These launch actual
windows/browsers rather than being test-only tasks. Build the graphical
`voxellancer-shipviewer` separately for content review.

## Browser and capture tooling

The separate `web/CMakeLists.txt` requires Emscripten, GLM and Lua, builds for
WebGL 2, preloads `data/`, and enables browser filesystem persistence.
Use `python3 tools/run-web.py` or follow the manual `emcmake` steps in the
[browser build instructions](../../doc/3_buildinstructions.md#browser-build).
Serve HTML, JS, Wasm and data together over HTTP; file URLs do not work.
Browser Contracts uses an in-process authoritative server, not a hosted backend.

The effect lab isolates the production combat-effect model/renderer. Its capture
tool requires Node.js 22+ and Chrome/Chromium, writes fixed-step PNGs and a
manifest, and cleans up its own browser/server. See
[combat effects](combat-effects.md) for reproducible capture commands and
[ship creation](../workflows/ship-creation.md) for reference-driven asset review.
