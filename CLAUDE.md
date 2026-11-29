# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

Fort Candle is a small low-poly strategy game (RWTH Aachen GameDev practical 2021) built on a custom engine that is tightly coupled to the game. C++23, OpenGL 4.5, CMake. The CMake project/executable name is `GameDevSS21`. All dependencies are vendored in `extern/` (glfw, glow, glow-extras, imgui, polymesh, typed-geometry, clean-core, openal, dr-lib); treat them as third-party. Prefer workarounds in the top-level `CMakeLists.txt` or the game; if a library must change, do it in a separate commit per library named `extern/<lib>: ...` (see [Vendored libraries](#vendored-libraries-extern)).

There are no tests, linters, or CI. "Verifying" a change means building and, where relevant, running the game. For performance work, use the built-in benchmark (see [Benchmarks](#benchmarks)).

This file is the same on every machine. Machine-specific setup (installed toolchains, WSL, how to call it from the agent shells) belongs in `CLAUDE.local.md` in the repo root, which is gitignored and also loaded by Claude Code.

## Build & run

```powershell
cmake -S . -B build
cmake --build build --config RelWithDebInfo --parallel
```

- Requires CMake ≥ 3.21 and is tested with CMake 4.4 and 4.5 and MSVC 19.52 (Visual Studio 2026). Every `extern/` CMake project declares at least 3.10 or a version range reaching past it (GLFW `3.16...3.28`, OpenAL's bundled fmt `3.8...3.28`), so CMake 4 configures them without warnings or a policy workaround.
- Single-config generators (Ninja, Makefiles) default to `CMAKE_BUILD_TYPE=RelWithDebInfo`. Multi-config generators (Visual Studio) pick the config at build time, and a plain `cmake --build build` builds **Debug**. Debug builds are *much* slower at runtime.
- The executable and `OpenAL32.dll` are written to `bin/<Config>/` (e.g. `bin/RelWithDebInfo/GameDevSS21.exe`). In Visual Studio, `GameDevSS21` is the startup project and its debugger working directory is already `bin/`.
- `bin/`, `build/`, and `build_vs/` are gitignored.
- The game target compiles with `/W3 /MP /utf-8` on MSVC (keep sources UTF-8) and `-Wall -Wno-unused-variable` elsewhere.
- C++23 is set globally (`CMAKE_CXX_STANDARD`, which glow and polymesh read), so the extern libraries build as C++23 too, except OpenAL, which pins its targets to C++17. On MSVC, CMake ≥ 4.5 passes `/std:c++23` (cl ≥ 19.52.37029). CMake < 4.5 passes `/std:c++latest`, i.e. the C++26 draft, so for MSVC ≥ 19.52 the top-level `CMakeLists.txt` overrides it with `/std:c++23` there (the Visual Studio generator gets `/std:c++23preview`, which it turns into `LanguageStandard=stdcpp23`, which MSBuild passes as `/std:c++23`). Remove that block once the minimum is CMake 4.5. C++20 module scanning is off (`CMAKE_CXX_SCAN_FOR_MODULES OFF`); nothing uses modules.
- Some extern flags are PUBLIC and therefore also apply to the game: clean-core adds `/fp:precise` and `/we4715 /we4477 /we4474` (missing return and printf format warnings are errors) on MSVC and `-ffp-contract=off` (no FMA contraction) elsewhere; glow adds `-msse4.2` on GCC/Clang.
- Linux (checked on Ubuntu 26.04 in WSL2 with GCC 15.2 / Clang 21.1 / CMake 4.2):
  - Packages: `libgl-dev`, `libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev`, and `libpulse-dev` and/or `libasound2-dev` (without one of them OpenAL has no audio backend). GLFW is built X11-only (`GLFW_BUILD_WAYLAND=OFF`); Wayland sessions use XWayland.
  - The top-level `CMakeLists.txt` sets `CC_LINKER_MOLD=OFF` and `GLOW_USE_MOLD_LINKER=OFF`: clean-core (which also configures typed-geometry and polymesh) and glow link with `-fuse-ld=mold` by default. It also sets `GLOW_ENABLE_MARCH_NATIVE=OFF` (portable binaries).
  - The game links `OpenGL::GL` with `--no-as-needed`. Without that, libGL is only loaded by GLFW's `dlopen`, `glfwTerminate()` unloads it, and `~Game()` then crashes (SIGSEGV) while deleting GL objects. glow still links the empty `${OpenGL_LIBRARIES}`, and glow-extras' `GlfwApp` still terminates GLFW before the app object is destroyed.
  - `glow`, `glow-extras` and `glad` are shared libraries on Linux; they land next to the executable in `bin/<Config>/` and are found via an absolute RUNPATH to that folder, so a copied executable still loads the libraries of the checkout it was built in.
  - `bin/<Config>/` is inside the source tree, so two build directories of one checkout (e.g. GCC and Clang) write to the same `bin/RelWithDebInfo/`. Use one clone per compiler.
  - The OpenAL JACK backend is off (`ALSOFT_BACKEND_JACK=OFF`); the game does not need it. With OpenAL 1.21.1 it failed to link (`undefined symbol: jack_error_callback`) because the vendored copy defaulted to `ALSOFT_DLOPEN=OFF`. The current version uses the upstream default (ON), which should fix that, but JACK was not tested.
  - The 2021 `extern/` snapshots (replaced in 2026, see below) needed six small fixes for GCC ≥ 14 and binutils ≥ 2.44. The current versions compile unpatched with GCC 15, Clang 21 and MSVC 19.52.

**Working directory matters.** `main.cc` aborts unless `../data` exists, and every asset path in the code is hard-coded relative (`../data/meshes/`, `../data/shaders/`, `../data/config/`, ...). Run the game from a direct subfolder of the repo root, e.g. from `bin/` (`./RelWithDebInfo/GameDevSS21`) or from `build/` (`../bin/RelWithDebInfo/GameDevSS21`).

### Benchmarks

`GameDevSS21 --benchmark <scenario>` plays a scripted scenario without input, writes the timings as JSON and exits; `--help` lists the scenarios and options. Run it from `bin/` like the game:

```powershell
./RelWithDebInfo/GameDevSS21 --benchmark waves
```

- Scenarios (`src/benchmark/Scenarios.cc`, calling the `GamelogicSystem`): `idle` (start camp, no waves: the baseline cost of the world and the renderer), `waves` (normal play), `stress` (60 monsters + 30 reinforcements at once: unit AI, collision and combat under load), `exercise` (building, recruiting, wall upgrades and repairs, supply routes, an 80-monster wave: the paths that create, re-parent and destroy entities).
- A run is reproducible: fixed RNG seed (`--seed`), straight into play, vsync off, no input, and a fixed time step per tick. It shows no dialogs (the HUD stays after a defeat or victory) and is muted (listener gain 0: sounds still play, nobody hears them). The same seed only reproduces a run with the same standard library (`std::uniform_real_distribution` is implementation-defined, so MSVC and libstdc++ differ). Win/lose is detected in `Game::gameUI` (UI code).
- Ticks run twice as fast as in a normal game (`--speed`, default 2: 120 ticks per real second). Each tick still advances the game by 1/60 s (`Game::kTickSeconds`), so a run plays the same game in half the time. If a machine cannot keep up, `GlfwApp` skips time (logged as a frame skip) and the run only takes longer. The per-frame zones (`render`, `gpu`, `frame`) depend on the tick rate (more ticks per frame), so results record `tick_rate`, and the comparison script warns when it differs (older results without it ran at 60).
- It records the profiler zones (see [Profiling](#profiling)) for `--ticks` ticks (default 3600) after `--warmup` ticks (default 120), plus the startup phases. Tick indices count from the first played tick, so `--warmup` shifts which part of a scenario is measured. With the defaults, a run takes about 35 s.
- Results go to `benchmarks/<scenario>-<UTC time>.json` in the working directory (`--output` overrides). Besides the zone statistics they record the setup (scenario, seed, ticks, warm-up, tick rate), the build (executable time, compiler, config), the renderer and window size, the game outcome and the instance counts. `tools/compare_benchmarks.py` (Python 3, standard library only) compares two files or folders of repeated runs: the median over runs, with their spread as noise estimate.
- Exit codes: 0 done, 1 bad command line or working directory, 2 window closed early, 3 result file not written.

#### Comparing two builds

A performance claim compares a baseline build against a candidate build, measured the same way:

1. Pick the scenarios the change affects: rendering `idle` and `waves`; unit AI, collision and combat `stress`; entity creation and destruction `exercise`. When unsure, run all four.
2. Build the baseline (the base commit, e.g. with the change stashed) as RelWithDebInfo and keep its binaries. On Windows, copy them in `bin/` with `Copy-Item RelWithDebInfo baseline -Recurse` (delete an old `baseline` first: into an existing folder, the copy nests). The copy keeps the executable's last-write time, which the results record as its build time. On Linux, the executable loads glow, glad and OpenAL through an absolute RUNPATH into its own `bin/<Config>/`, so a copy would load the candidate's libraries: build the baseline in a separate clone.
   Both sides load `../data` relative to the working directory, so a baseline run from the same `bin/` uses the candidate's shaders and assets. If the change touches `data/`, run the baseline from a folder with its own `data/` (e.g. `git archive <base> data` next to a `bin/` with the baseline binaries).
3. Build the candidate the same way: same machine, compiler and config.
4. Run each side at least 3 times, alternating baseline and candidate, with the same options. Write each side into its own new folder with `--output`: the script reads every `.json` in a folder, so older results would mix in.
   ```powershell
   foreach ($i in 1..3) {
       ./baseline/GameDevSS21 --benchmark waves --output benchmarks/my-change/baseline/waves-$i.json
       ./RelWithDebInfo/GameDevSS21 --benchmark waves --output benchmarks/my-change/candidate/waves-$i.json
   }
   python ../tools/compare_benchmarks.py benchmarks/my-change/baseline benchmarks/my-change/candidate
   ```
5. Resolve every `WARNING` the script prints (different setup, tick rate, renderer, window size or config, or a Debug build) instead of reading the numbers. A change smaller than its `spread` is noise. If the change should not alter gameplay, `outcome` and `instances` must match between the sides; otherwise the runs played different games.
6. Report the scenario, the runs per side and the zones that changed, with their spread, e.g. in the commit message ("3 runs of waves each: render -17%, gpu -6%"). Result files stay in `bin/benchmarks/` (gitignored).

Rules:
- **Benchmark at double speed.** Keep the default `--speed 2`: the game plays the same, and results come in half the time. Run at `--speed 1` (the 60 ticks per real second of a normal game) only with a reason, and state the reason with the results, e.g. to see the per-frame zones (`render`, `gpu`, `frame`) as a player sees them, or to check that a result does not depend on the speed. Never compare runs of different speeds.
- Keep `--seed`, `--ticks` and `--warmup` at their defaults unless the change needs other values, and use the same values on both sides.
- Measure RelWithDebInfo builds on an otherwise idle machine: no build (also not in WSL), no second benchmark and no other GPU application (a game in the background time-slices the GPU; check with `nvidia-smi`). Leave the window alone; minimizing or covering it can throttle rendering.
- Use the `gpu` zone only if the run is clearly CPU-bound (`frame` well above `gpu`). In GPU-bound runs, `GlfwApp`'s GPU timer can stall: while no result is ready, `GpuTimer::getResults` advances the query slot twice per frame, so only two of the four slots are used and reissued before their results arrive. The zone then repeats its last value until a result gets through, for hundreds or thousands of frames or a whole run (e.g. 16 ms for every frame of a 2 ms run). The min and max do not reveal this: two `idle` test runs had 48% and 60% stale frames but a normal min and max. `frame` and `render` (CPU) are not affected.
- Compare only results from the same machine, compiler and renderer. Results from different standard libraries play different games for the same seed, and a WSL renderer is not the Windows GPU driver.

### Profiling

`Game` owns a `profiling::Profiler` (`src/profiling/`) in every mode; the debug UI ("Performance (ms)") shows the latest value per zone, and benchmarks capture every sample. Systems do not time themselves: `Game` wraps each `Update` call in a zone. A new system gets a zone in `Game::ProfileZones`; the zone name is the key in benchmark results.

## Code style and documentation

Code style: `.clang-format` (Google-based, Allman braces, 4-space indent, 150 column limit). Engine code lives in `namespace gamedev`; members use an `m` prefix.

Library choice: C++23 `std` by default, hot paths included. Use clean-core (`cc::`) only where a library interface uses it or for what `std` lacks, such as `CC_ASSERT`/`CC_ASSERT_MSG`, which stay on in RelWithDebInfo while `assert()` does not (`NDEBUG`). Don't migrate `std` code to `cc`.

Documentation: Doxygen comments, written to be read in the code first (the generated docs come second). The top-level `Doxyfile` covers `src/` (without `dr_wav`) and lists only non-default settings. `cmake --build build --target docs` (defined only if CMake finds Doxygen) writes HTML to `build/docs/html`, as does `doxygen Doxyfile` from the repo root. Check that a docs change still builds without Doxygen warnings.
- Multi-line docs use `/** ... */` blocks with a ` * ` prefix per line; single-line docs use `///`, data members and enumerators a trailing `///<` (or `///` above the member if the line would exceed 150 columns). Align consecutive `///<` like clang-format's `AlignTrailingComments`.
- Line breaks follow the text, not the column limit. A paragraph, list item or tag description that fits in about 120 columns stays on one line. A longer one starts each sentence on a new line, and a sentence that does not fit in 150 columns breaks at a clause boundary (after a comma, semicolon or colon, or before a parenthesis), never mid-phrase.
- Within a block: if the first paragraph has more than one sentence and does not fit on one line, the first sentence becomes the summary line, followed by an empty ` *` line. Lists are written ` *  - item` / ` *  1. step`, with continuation lines aligned to the item text; `@param`/`@return` continuation lines align with the description. A `// Label` comment that heads a group of documented declarations is followed by an empty line.
- Class docs explain purpose, ownership and how the class fits into the ECS. Give them structure: a one-line summary, then short paragraphs and `-`/`1.` lists separated by empty ` *` lines.
- Function docs state intent and effect (side effects, ownership, units, coordinate spaces) in as few words as possible. They live at the declaration (header). Separate documented declarations by an empty line.
- Functions that are not plain getters, setters or operators get a `/** ... */` block: a brief line, short details if they help (each its own paragraph), then `@param` for every parameter (`@param[out]`/`@param[in,out]` for output parameters) and `@return` for a non-void result. Getters, setters, operators and parameterless functions whose brief says it all keep a one-line `///`.
- `.cc` files only get plain `//` comments for implementation details.
- Known bugs and quirks start with `TODO:`, in the doc block (as its own paragraph) and/or as `// TODO:` at the code site. Keep existing `TODO`/`ToDo` markers until resolved.
- Code that exists but never runs is marked `Unused:`. For a class, it is its own paragraph right after the summary (`Unused: <reason>.`). For a member, enumerator, function or parameter, its doc ends with `Unused.`, or `Unused: <reason>.` if the reason is not obvious. If a decision is pending (finish, wire up or remove), use `TODO:` instead, and `@deprecated` only for code that is going to be removed.
- Don't keep commented-out code; git history has it. Exceptions: the unfinished `QuadTree` (`utility/QuadTree.*`) and `GPUParticleSystem` (end of `ParticleSystem.*`), kept with a note.

## Vendored libraries (`extern/`)

Each library in `extern/` is an unmodified upstream tree: the committed files are byte-identical to upstream, line endings included. Local patches sit on top as separate `extern/<lib>: ...` commits. The arcana/Glow libraries have no maintained release tags (`develop` is their only active branch), so pin commits.

| Directory | Upstream | Version | Local differences |
|---|---|---|---|
| `clean-core` | https://github.com/project-arcana/clean-core | develop `08aa8fc` (2026-06-20) | `tests/` left out |
| `typed-geometry` | https://github.com/project-arcana/typed-geometry | develop `6eaf455` (2026-04-17) | `tests/` left out |
| `polymesh` | https://github.com/project-arcana/polymesh | develop `84b9a5d` (2026-05-28) | **OBJ reader patch** `35066b0` (below) |
| `glow` (bundles `extern/glad`) | https://gitlab.vci.rwth-aachen.de:9000/Glow/glow | develop `552a908` (2026-05-28) | none |
| `glow-extras` | https://gitlab.vci.rwth-aachen.de:9000/Glow/glow-extras | develop `20623d7` (2026-06-24) | **`GlfwApp::onFrameStart()` hook** `5d26a23` (below) |
| `imgui` | `imgui-lean` wrapper fork: https://gitlab.vci.rwth-aachen.de:9000/ptrettner/imgui-lean | master `f37145b` (2026-01-25) | none. Bundles imgui 1.91.2 WIP (ocornut `67cd4ead6`) with its GLFW/OpenGL3 backends, ImGuizmo 1.92.5 WIP and ImPlot 0.17 (not built: `IMGUI_USE_IMPLOT=OFF`) |
| `glfw` | https://github.com/glfw/glfw | tag `3.5.1` (`d9d6f0f1`, 2026-07-31) | none |
| `openal` | https://github.com/kcat/openal-soft | tag `1.24.3` (`dc7d7054a`, 2025-03-28) | none |
| `dr-lib` | https://github.com/mackron/dr_libs | dr_wav 0.12.19, dr_mp3 0.6.27, dr_flac 0.12.29 | not used by the build; the game compiles its own identical copy `src/utility/dr_wav.hh` |

History: `1d74651` (2022-01-19) imported 2021 snapshots as plain files, with a few course-framework patches. They were replaced by the versions above in `b2c9cee` (OpenAL), `87f741e` (arcana/Glow set and imgui) and `e745ea4` (GLFW). dr-lib is still from the original import.

The game depends on these local patches, so carry them over when updating a library:
- **glow-extras `GlfwApp`** (`5d26a23`, from the course framework): a `virtual void onFrameStart()` hook, called right after `updateInput()` in `mainLoop()`, which `Game` overrides to start the per-frame stats. The course framework also made `setCursorMode()` take effect immediately; that change was dropped, so a new cursor mode applies in the next `updateInput()`.
- **polymesh OBJ reader** (`35066b0`, from the course framework): `obj_reader::has_valid_texcoords()` / `has_valid_normals()`, used by `Mesh3D.cc`, and a reordered `l` (polyline) loop that adds no edge for a 2-index `l a b` record. Six meshes contain such records (`data/meshes/units/{person,person_artisan,person_soldier,creature}.obj`, `rock1.obj`, `nature/rock1.obj`). With upstream's loop, loading them asserts "vertex is already fully connected".

Updating `extern/`:
- clean-core, typed-geometry, polymesh, glow and glow-extras move together: the others stop at configure time without the `clean-core` target, so `add_subdirectory(extern/clean-core)` comes first. imgui-lean moves with glow-extras (glow-extras adapts to each imgui-lean update; older glow-extras does not compile against newer imgui).
- Import upstream trees as git objects (copy the objects of `<rev>^{tree}` into this repository, `git read-tree --prefix=extern/<lib>/ <tree>`, `git checkout -- extern/<lib>`), not by copying a checkout. With `core.autocrlf=true`, copied files get their line endings changed.
- Known blockers (2026-11): OpenAL 1.25.2 fails on MSVC 19.52 (C3889 in `alc.cpp`) and Clang 21 (`-Wfunction-effects`). imgui ≥ 1.92.7 removed the `Combo`/`ListBox` getter overload that glow-extras' `debugging/imgui-util.cc` still uses.
- typed-geometry's `tg::perspective_opengl` takes a `tg::horizontal_fov_t` since 2024 (it used to treat the angle as vertical FOV). The game converts its 60° vertical FOV in `RenderSystem::UpdateCamera` and in the editor gizmo (`Game::onGui`).
- The game still uses deprecated APIs that newer versions may remove: `tg::distance_sqr(vec, vec)` and `tg::length_sqr(pos)` (deprecation warnings), and the old imgui names `ImGuiCol_TabActive`/`TabUnfocused`/`TabUnfocusedActive` (renamed in 1.90.9, available while `IMGUI_DISABLE_OBSOLETE_FUNCTIONS` is not defined).
- `ImGuiCol_NavHighlight` and single-argument `ImGui::PushFont` are still current in the vendored imgui 1.91.2, but change in newer versions: 1.91.4 renames `NavHighlight` to `NavCursor` (the old name becomes obsolete), and 1.92 adds a font size parameter to `PushFont`.

## Architecture

### Entry point and main loop

`main.cc` (parses the command line with `app::ParseCommandLine`, see [Benchmarks](#benchmarks)) → `Game` (`src/Game.hh/.cc`), which subclasses glow-extras' `glow::glfw::GlfwApp`. `GlfwApp` drives the loop: `update()` runs fixed ticks of 1/60 s game time (`Game::kTickSeconds`), 60 per real second times `GameSettings::speed`, `render()` once per frame, and `onGui()` builds the ImGui UI (menus, HUD, debug and editor panels). `Game` owns everything: the ECS, every system and factory, the terrain, the camera, the render settings and the profiler. Most of the wiring lives in `Game::init()`.

Outside code controls a run only through two seams passed to the `Game` constructor: `GameSettings` (seed, vsync, input, straight into play, daily waves, dialogs, muted sound, speed, title) and an optional, non-owned `GameHooks*` observer (`OnStarted`, `OnTickEnd` after each played tick, `OnClosing`), which gets the profiler and the `GamelogicSystem`. `main` owns the `benchmark::Session` that implements it; `Game` does not know about benchmarks.

### ECS (`src/ecs/`)

The ECS is based on austinmorlan.com's ECS article. `EngineECS` (`ecs/Engine.hh`) is the facade the rest of the code talks to. It wraps the `ComponentManager`, `SystemManager`, `EventManager`, the `World`, and the spatial hash map (`Hash2D`).

- **Entities are `InstanceHandle`s**, managed by `World` (`advanced/World.hh`). An `Instance` is not a pure ID: it directly holds the render data (VAO, albedo/normal/ARM textures, `transform xform`, bounds, auxiliary models, a simple animation type) plus the component `Signature` bitset and a `destroy` flag. Instances live in a compact pool: destroying one moves the last instance into the freed slot, so `Instance&` references are only valid until the next destruction. Keep handles instead. A handle encodes the instance's pool slot and a generation; `World::SlotIndex` maps a live handle to its stable slot (unlike the packed index, it never changes).
- Components are stored by value in one fixed-size sparse set per type (`ComponentArray`): a dense component array plus a `World` slot -> index table, so lookups are two array reads and never allocate. Removing a component moves the last one into the gap, so don't keep component pointers across removals either. Lookups need the owner alive in the `World`, so `EngineECS::DestroyInstance` detaches systems, spatial hash and components before the `World` frees the slot.
- **Ownership:** `Game` owns `EngineECS` (`std::unique_ptr`), which owns the managers and, through the `SystemManager`, the systems. Systems, factories, `Terrain` and `AdvancedFeatures` keep a non-owning `EngineECS*` (`Init(EngineECS&)`). `Game::onClose()` destroys instances, factories, systems and the ECS while the GL context still exists; `GlfwApp` terminates GLFW right after it.
- **Limits** are in `Constants.hh`: `MAX_COMPONENTS = 32`, `MAX_INSTANCES = 2048`.
- **Components** (`src/components/`, all included through `Components.hh`) derive from `Component`, which stores the owner's `handle_value`. They must satisfy the `EcsComponent` concept (default-constructible, copyable). `Component` is not polymorphic; operations that must run on every component of an entity without naming its type belong on `IComponentArray` (like `TryRemoveData`, `CloneEntityComponent`). Several component structs can share one header, e.g. `UnitComp.hh` defines `Living`, `Mortal`, `Attacker`, etc. Each component type gets a process-wide `ComponentType` ID on first use (`ComponentManager::TypeId`), which indexes the component arrays directly; systems are looked up by `std::type_index`.
- **Systems** (`src/systems/`) derive from `System` and receive every entity whose signature contains the system's signature, collected in `mEntities` (a `std::set<InstanceHandle>`). Systems can override `AddEntity`/`RemoveEntity`/`RemoveAllEntities` (mark them `override`) to keep their own containers. Systems create and change entities while iterating `mEntities`, which `std::set` tolerates (a vector would not); never destroy the entity at the current iterator, use `MarkDestruction`.

Adding a new component or system requires matching edits in `Game.cc`/`Game.hh`:
1. `mECS->RegisterComponent<T>()` in `Game::init()`. Using a component before it is registered asserts.
2. `mECS->RegisterSystem<S, Required...>()`: the system receives every entity that has all `Required` components (none: every entity). Register systems before creating entities; existing entities are not re-checked.
3. Call the system's `Init(*mECS, ...)`, call its `Update(dt)` from `Game::update()`, and reset its `Game` pointer in `Game::onClose()`. Wrap the `Update` call in a profiler zone (see [Profiling](#profiling)).

Notes:
- **`Prototype` entities are never added to systems** (`EngineECS::UpdateSystems`). Factory presets carry this component, so they exist only as templates to clone.
- **Destruction is deferred.** Call `mECS->MarkDestruction(handle)`, and `CleanupSystem` destroys marked instances at the end of the update. That removes them from all systems, the spatial hash and all component arrays. The ECS asserts (`CC_ASSERT_MSG`) fire in Debug and RelWithDebInfo, e.g. on `GetComponent` for a missing component.
- **Events** (`ecs/Event.hh`) have a fixed `EventType` enum (collisions, hits, deaths, supply upgrades, ...). `SendFunctionalEvent` dispatches synchronously to listeners registered with `AddFunctionalListener(FUNCTIONAL_LISTENER(EventType::X, Class::Method))`. `SendEvent` only queues events into `GetPendingEvents()` for manual handling; nothing uses that path. All game events are functional: e.g. collision results go from `CollisionSystem` to the `GamelogicSystem` listener, deaths and hits to the `ParticleSystem`. `Supply1`, `Supply2` and `MoreWood` are sent but have no listeners. Moving, rotating or scaling an entity must be published, so that the ECS spatial hash and the `CollisionSystem` (shapes and hash maps, via `EventType::NewPosition`) see it. Set `Instance::new_position` (physics moves and collision pushes do): `EngineECS::PublishPositions`, which `Game` calls once per update right after the collision step (profiler zone `publish`), publishes every flagged instance and resets the flag. Code whose move must be visible at once calls `EngineECS::PublishPosition(handle)` (the factories, tower soldier placement, the editor gizmo).

### Systems

- `GamelogicSystem` is by far the largest file (~2.3k lines). It holds all gameplay: resources, building, unit AI and combat, enemy waves, and win/lose state. It also drives some render parameters (desaturation and vignette radius come from game state). It is initialized with references to the audio system and the unit, structure, and item factories.
- `CollisionSystem` handles 2D-only collision on the ground plane: oriented boxes (structures) and circles (units, some structures). It uses two `Hash2D`s (static and dynamic colliders) as broad phase and caches world-space shapes. Overlaps are resolved by moving positions only, in a few rounds per update: dynamic pairs share the push, static colliders win. It never changes velocities; units slide along obstacles because they are pushed back along the contact normal. It also answers segment queries against static colliders with `Collider::blocksArrows` (all but the campfires and the street lantern; extruded from their mesh bottom to top), which archers use to choose between a straight shot (when nothing is in the way; it sticks in the first structure it hits) and a lob (which flies through structures).
- `RenderSystem` (`AdvancedRenderSystem.cc`) is a multisampled forward renderer for low-poly meshes under a physically based sky. Pass order: atmosphere (sky-view LUT and constants, `atmo_*`) → point-light shadow cube map → directional shadow map (depth-only `depth_dir` program, fitted to the visible ground, see `RenderSystem::RenderDepthMap`) → planar water reflection (half resolution) → sky (`background`), scene (`poly`) and particles into the MSAA targets → resolve → water (`water`) → resolve → ambient occlusion and light shafts (`effects`, half resolution, `blur`) → `composite` → bloom mip chain (`bloom_down`/`bloom_up`) → `output` (exposure, AgX/ACES tone mapping, grading, desaturation, sepia, vignette) → outlines. The scene, reflection and shadow passes cull instances by bounding sphere (mesh bounds from `GameObjects`); the terrain has none and is always drawn.
  - The sky follows Hillaire 2020: transmittance and multiple-scattering LUTs (computed once), a sky-view LUT per frame. A tiny constants texture derived from them gives every shader the sun color, the sky irradiance (L1 spherical harmonics) and the fog light, so sun, sky, ambient and fog always match the sun direction (`Game::mSunTheta`/`mSunPhi`).
  - Fog is inline in all forward shaders (`scene.glsli`: a spectral haze and a ground fog layer, closed-form optical depth). The `effects` pass ray-marches the sun shadow map and the point lights through it: shafts subtract the sunlight the inline fog assumed where it is shadowed, and add the point lights' glow. The ambient occlusion only darkens the sky light (`fAmbient`, written separately by `poly`).
  - The water instance is not drawn as a mesh: `SetWater` builds a jittered grid over its rectangle, which `water.vsh` displaces into flat-shaded waves.
  - Artistic parameters live in `RenderSettings` (`types/RenderSettings.hh`), owned by `Game` and edited in the debug UI ("Lighting & Atmosphere", including debug views for AO, shafts and sky light).
  - Shaders are loaded from `data/shaders/` by base name: `Program::createFromFile("../data/shaders/poly")` picks up `poly.vsh` + `poly.fsh`. Shader includes use `.glsli`; `math.glsli` overloads `any()` for float vectors, which hides GLSL's `any(bvec)`. glow maps fragment outputs to attachments by name and sets the draw buffers on `bind()`. A framebuffer that was only bound during its creation (while still empty) keeps the draw buffer `GL_NONE`, and `glBlitNamedFramebuffer` into it silently skips the color: set the draw buffer explicitly first. Nothing loads `object*`, `transparency*`, `shadows_screenspace*`, `depth.gsh`, `compute_particles.csh` or the skybox textures.
- The other systems are `PhysicsSystem`, `LightSystem`, `ParticleSystem` (CPU-simulated, drawn instanced; `compute_particles.csh` belongs to an unfinished, commented-out GPU variant), `AnimationSystem` (non-skeletal; also points flying arrows along their ballistic flight, detects hits and landings, and keeps arrows stuck in units or the ground), `AudioSystem` (OpenAL 3D audio; sound files in `data/audio/`), and `CleanupSystem` (runs last). `EnvironmentSystem` (game clock and day counter, which triggers the daily enemy waves) is not ECS-registered; `Game` creates and updates it directly. `InputSystem` and `AISystem` exist but are not registered (unused).

### Assets and factories

- `GameObjects` (`SharedGameObjects`) is the asset manager. `scanMeshes()` recursively registers every `.obj` under `data/meshes/`, and assets can then be looked up by filename (without extension) or by full path. All models share one palette texture (`data/textures/BigPalette.png`, low-poly flat-color style), so a mesh has one `Material` (roughness, translucency), assigned by file name (`GameObjects::MaterialFromName`); the renderer looks it up with the mesh bounds by VAO (`getMeshInfo`). `models/` holds the Blender source files, which are not loaded at runtime.
- `Factory` (`src/Factory.hh`) manages named presets: prototype entities that `Create(name, pos, rot, scale)` clones. The subclasses `UnitFactory`, `StructureFactory`, `NatureFactory`, and `ItemFactory` override registration to attach the right components. In `Game::init()`, each factory auto-registers the meshes in its `data/meshes/<folder>/` (`units`, `structures`, `nature`, `items`) with a per-factory scale.
- **World layouts are `.fac` files** in `data/config/`. Each is a binary sequence of `[null-terminated preset name][vec3 translation][quat rotation][size3 scaling]` records. They are loaded at startup (`nature.fac`, `items.fac`, `startStructs.fac`) and by gameplay (e.g. the `supplyroute_*.fac` upgrades). They are written by the in-game editor (toggle with **F1**), which spawns presets and saves either all objects or only the newly created ones under a chosen filename. Don't hand-edit these files; regenerate them through the editor.

### Other directories

- `src/advanced/` contains the instance `World`, `transform`, the stats/debug helpers, and the editor. It originated from course framework code.
- `src/utility/` contains the spatial hash map (`Hash2D`: a dense grid of handle lists; `FindNear` returns the candidates sorted and deduplicated, into a caller-owned buffer or a new `std::vector`), a quadtree (fully commented out), RNG (seedable with `SeedRandom`), and WAV loading (`Sound.cc` with dr_wav; only `.wav` files are loaded).
- `src/app/` contains the command line; `src/profiling/` the profiler; `src/benchmark/` the benchmark mode (options, scenarios, session, report with statistics); `tools/` the result comparison script.
- `src/types/` contains plain data types shared across components (lights, materials, particles, unit and structure properties).
- `docs/` contains early design notes and a ToDo list from the start of the project. They are not authoritative about the current code.
