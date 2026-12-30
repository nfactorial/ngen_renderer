# Build — Spec

> - **Template:** v1 · **ID:** build
> - **Status:** built
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [ngen](README.md) · Design: [renderer](../design/renderer.md) · Technical: none · Inputs: none

## Goal

The build is ngen's root CMake project: the one a developer configures to build and test ngen, and
the one a game adds with `add_subdirectory`. It sets the language and options every module builds
with, gets the third-party packages, and adds the modules.

## Scope

**In:**
- The root `CMakeLists.txt`, its options and its presets.
- Where modules sit in the repository, and the order they are added in.
- Fetching the packages, the test framework among them.

**Out (non-goals):**
- What a module's own targets hold and link.
- Install rules and packages for `find_package`: a game adds ngen's source.

## Constraints and key decisions

- The whole project builds as C++23 (`CMAKE_CXX_STANDARD 23`, required, no extensions).
- The Windows configure preset, `windows`, uses the "Visual Studio 17 2022" generator, x64, and builds in
  `build/windows`; the macOS preset, `macos`, uses Ninja, Debug, and builds in `build/macos`. Both
  platforms are supported.
- The root project is named `ngen`.
- A module is a root folder with a `CMakeLists.txt` that adds its libraries: `platform/` (`ngen_platform`,
  and `ngen_platform_sdl` in `platform/sdl/`), then `graphics/`, which adds `rhi/` (`ngen_rhi`),
  `rhi_vulkan/` (`ngen_rhi_vulkan`), `renderer/` (`ngen_renderer`) and `material_reload/`
  (`ngen_material_reload`), in that order. `example/` is added after the modules. A library's folder is its
  target's name without `ngen_`; the target keeps the prefix.
- A build file or test script names only paths inside its own library's folder. What another library needs
  from it (shaders, private headers for tests, test shaders and scripts) is given by the library that owns
  it, as a target's usage requirement or one variable or property that the owner sets. A script run with
  `cmake -P` receives such paths as arguments. The only build paths naming another folder are the
  `add_subdirectory` and `include` calls of the `CMakeLists.txt` directly above it, because a library must
  be movable by editing its parent alone. Three places belong to no library and may be named through a
  variable: ngen's root, set once by the root `CMakeLists.txt`, for a test that adds ngen as a game does;
  the top project's source and build folders, which a check over the whole of ngen's own build uses; and
  `graphics/cmake/`, set by `graphics/CMakeLists.txt`. No path to a library's folder is built from them.
- A CMake script sits with what it serves: material building and shader embedding in
  `graphics/renderer/cmake/`, Slang's libraries in `graphics/material_reload/cmake/`, shader compiling, which
  several graphics libraries and the examples use, in `graphics/cmake/`, and package fetching in the root
  `cmake/`.
- `graphics/CMakeLists.txt` includes the material reload script whether or not that library is built, so
  `ngen_use_material_reload` can always be called.
- The options are `NGEN_BUILD_TESTS` (default ON), `NGEN_BUILD_EXAMPLE` (default ON) and
  `NGEN_BUILD_MATERIAL_RELOAD`. A test target is built only when `NGEN_BUILD_TESTS` is on.
- Unit tests use GoogleTest and GoogleMock, fetched with `FetchContent` (tag `v1.17.0`), registered
  with `gtest_discover_tests`; checks of the build and its outputs are CMake scripts and tools
  registered with `add_test`. `ctest` runs both.
- The Android build uses the NDK's toolchain, the Vulkan headers and `libvulkan` of the NDK's
  sysroot, and the host's `slangc`; it builds no test target.

## Modules and interfaces

### Root project  (CMakeLists.txt, graphics/CMakeLists.txt, CMakePresets.json, cmake/dependencies.cmake)

Configures ngen as a whole. It owns the options, the package fetching and the list of modules.

**Requirements:**
- Every ngen target and CMake function a game calls is usable from the project that added ngen
  with `add_subdirectory`.

## Pending changes

### Graphics examples  [ready]

**Blocked by:** none
**Milestone:** [One ngen repository](README.md)

**Brief:** The examples all draw through the graphics module, so they move into it: `example/` becomes
`graphics/examples/`. The option that builds them takes the plural name every module's examples share.

**Changes:**
- **Replace** (Constraints and key decisions): "`example/` is added after the modules." with "`graphics/` then
  adds `examples/`, its examples. A module's examples are in its own `examples/` folder; an example that
  combines modules belongs in a root `examples/`."
- **Replace** (Constraints and key decisions): "`NGEN_BUILD_EXAMPLE` (default ON)" with "`NGEN_BUILD_EXAMPLES`
  (default ON)".

**Migration:**
- Move with `git mv`, so history follows: `example` → `graphics/examples`, the Android project included.
- The untracked `example/android/local.properties` moves with it by hand, where the machine has one.
- At the fold, the main session rewrites `example/` paths, the examples' build output path and
  `NGEN_BUILD_EXAMPLE` in every spec outside this file's pending changes, the readmes and `CLAUDE.md`, with
  one script that changes nothing else, and repairs relative links the move breaks.

**Read first:** `CMakeLists.txt`, `graphics/CMakeLists.txt`, `example/CMakeLists.txt`,
`example/android/app/build.gradle`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `example/` | modify | code |
| `CMakeLists.txt`, `graphics/CMakeLists.txt` | modify | code |
| `example/android/app/build.gradle`: the path of the root `CMakeLists.txt` | modify | code |
| `.gitignore`: the Android project's paths | modify | config |
| `.clang-tidy`: its header filter no longer names `example/` | modify | config |
| `cmake/dependencies.cmake`: the comment naming the Android project | modify | code |
| The test scripts that set `NGEN_BUILD_EXAMPLE` | modify | code |

**Fixed:** target names (`example_mesh` and the others), test names, the C++ namespace `example`, the Android
application ID.
**Free:** nothing beyond private CMake names.
**Guardrails:**
- `graphics/CMakeLists.txt` adds the examples last, because they link every graphics library.
- An example's shader paths stay relative to its program's folder, so each still runs from there.

**Done when:**
- *Agent-checkable:* `ctest -N` lists the same tests as before the change, and all pass, the `allocation` ones
  included · the Android APK builds · no tracked file outside Markdown names `example/` as a root folder or
  `NGEN_BUILD_EXAMPLE` without its `S`
- *Human check:* run `example_mesh` from `build/windows/graphics/examples/Debug/`; it looks as it did before.

**Delegation:** Sonnet implementer, full review. A folder move with one option renamed, but it touches the build
every example shares.

### Modules as projects  [ready]

**Blocked by:** [Build](build.md) › `Graphics examples`, [Android example](example_android.md)
**Milestone:** [One ngen repository](README.md)

**Brief:** Each module becomes a CMake project of its own. Someone who wants one module adds or configures that
module's folder; someone who wants the whole engine uses the root, which only combines the modules.

**Changes:**
- **Replace** (Goal): "The build is ngen's root CMake project: the one a developer configures to build and test ngen, and
  the one a game adds with `add_subdirectory`. It sets the language and options every module builds
  with, gets the third-party packages, and adds the modules." with "The build is how ngen's modules are
  configured, one alone or all together. A game that wants one module adds that module's folder with
  `add_subdirectory`; one that wants the whole engine adds the root. A developer configures the same folders to build
  and test them."
- **Replace** (Scope): "The root `CMakeLists.txt`, its options and its presets." with "The root `CMakeLists.txt` and each
  module's, their options and their presets."
- **Replace** (Scope): "Fetching the packages, the test framework among them." with "Fetching the test framework, and
  which module gets each other package."
- **Replace** (Constraints and key decisions): "The Windows configure preset, `windows`, uses the "Visual Studio 17 2022"
  generator, x64, and builds in `build/windows`; the macOS preset, `macos`, uses Ninja, Debug, and builds in
  `build/macos`." with "The root and each module have the same two configure presets, each building in the `build/` of the
  folder configured: `windows` uses the "Visual Studio 17 2022" generator, x64, and builds in `build/windows`;
  `macos` uses Ninja, Debug, and builds in `build/macos`."
- **Replace** (Constraints and key decisions): "The root project is named `ngen`." with "The root project is named `ngen`, and a
  module's is named after its folder: `ngen_platform`, `ngen_graphics`."
- **Replace** (Constraints and key decisions): the item that begins "A module is a root folder with a `CMakeLists.txt` that
  adds its libraries" with "A module is a root folder that is a CMake project. In the order the root adds them, they are
  `platform/` (`ngen_platform`, and `ngen_platform_sdl` in `platform/sdl/`), and `graphics/`, which adds
  `rhi/` (`ngen_rhi`), `rhi_vulkan/` (`ngen_rhi_vulkan`), `renderer/` (`ngen_renderer`) and `material_reload/`
  (`ngen_material_reload`), in that order, then `examples/`. `graphics/` needs `platform/`. A library's folder is its
  target's name without `ngen_`; the target keeps the prefix. A module's examples are in its own `examples/` folder; an
  example that combines modules belongs in a root `examples/`."
- **Add** (Constraints and key decisions): "A module's `CMakeLists.txt` adds each module it needs from the folder beside it
  (`../platform`), so every module works from a clone of the repository with no other step. A module already in the build is
  not added again, whichever of the root, a game and another module added it first."
- **Add** (Constraints and key decisions): "What every module's project sets up is in the root `cmake/`, which each includes:
  the language standard, adding a needed module, and GoogleTest."
- **Replace** (Constraints and key decisions): the item that begins "A build file or test script names only paths inside its
  own library's folder" with "A library's build files and test scripts name only paths inside that library's folder. What
  another library needs from it (shaders, private headers for tests, test shaders and scripts) is given by the library that
  owns it, as a target's usage requirement or one variable or property that the owner sets. A script run with `cmake -P`
  receives such paths as arguments. The only build paths naming another folder are the `add_subdirectory` and `include` calls
  of the `CMakeLists.txt` directly above it, and a module's `CMakeLists.txt` naming the modules it needs and the root
  `cmake/`, because a library must be movable by editing its parent alone. Four places belong to no library and may be named
  through a variable: the module's own folder, for a test that adds the module as a game does; the root `cmake/`; the top
  project's source and build folders, which a check over the whole of a build uses; and `graphics/cmake/`. No path to a
  library's folder is built from them."
- **Replace** (Constraints and key decisions): "and package fetching in the root `cmake/`." with "and what every module shares in
  the root `cmake/`."
- **Add** (Constraints and key decisions): "Each package is got by the module that needs it: SDL3 by `platform/`; Vulkan, `slangc`
  and VulkanMemoryAllocator by `graphics/`. GoogleTest is fetched only when tests are built."
- **Replace** (Constraints and key decisions): "The options are `NGEN_BUILD_TESTS` (default ON), `NGEN_BUILD_EXAMPLES` (default ON)
  and `NGEN_BUILD_MATERIAL_RELOAD`. A test target is built only when `NGEN_BUILD_TESTS` is on." with "The options are
  `NGEN_BUILD_TESTS` and `NGEN_BUILD_EXAMPLES`, each on by default only when the project configured is ngen's own (its root or
  a module), and `NGEN_BUILD_MATERIAL_RELOAD`. They apply to the root's modules, or to the one module configured or added: a module
  that is in the build only because another needs it builds neither its tests nor its examples. The root also has
  `NGEN_BUILD_GRAPHICS` (default ON); off, it adds neither `graphics/` nor `platform/`."
- **Replace** (Modules and interfaces): the heading "### Root project  (CMakeLists.txt, graphics/CMakeLists.txt, CMakePresets.json,
  cmake/dependencies.cmake)" and the text under it, "Configures ngen as a whole. It owns the options, the package fetching
  and the list of modules.", with "### Projects  (CMakeLists.txt, platform/CMakeLists.txt, graphics/CMakeLists.txt, cmake/)" and
  "Configures one module, or ngen as a whole. The root project owns the list of modules; a module's owns the modules and
  packages it needs, and its options."
- **Replace** (Modules and interfaces › Projects): "is usable from the project that added ngen with `add_subdirectory`." with "is
  usable from the project that added ngen, or the module that holds it, with `add_subdirectory`."
- **Add** (Modules and interfaces › Projects, as acceptance):
  - "`platform/` configured alone, with Vulkan unfindable, builds, and its tests run."
  - "A project that adds only `graphics/` builds a program in the game's own folder that links `ngen::platform_sdl` and
    `ngen::rhi_vulkan`, with SDL3 found as an installed package (a stub serves)."
  - "A project that adds `graphics/` and then `platform/`, one that adds them the other way round, and one that adds a module
    and then the root, each configure, with each ngen target defined once."
  - "A project that adds the root, or a module, and sets no option gets no ngen test or example target and does not fetch
    GoogleTest."
  - "With `NGEN_BUILD_GRAPHICS` off, the root configures with Vulkan and SDL3 unfindable, and fetches neither SDL3 nor
    VulkanMemoryAllocator."
- **Replace** (example-android › Constraints and key decisions): "Its native build is the repository's root `CMakeLists.txt` with
  `NGEN_BUILD_TESTS` off" with "Its native build is the graphics module's `CMakeLists.txt` with `NGEN_BUILD_TESTS` off".

**Read first:** `CMakeLists.txt`, `CMakePresets.json`, `cmake/dependencies.cmake`, `platform/CMakeLists.txt`,
`platform/sdl/CMakeLists.txt`, `graphics/CMakeLists.txt`, `graphics/renderer/tests/CMakeLists.txt` and the `.cmake` scripts beside it,
`graphics/material_reload/tests/CMakeLists.txt` and the scripts beside it

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CMakeLists.txt`, `platform/CMakeLists.txt`, `graphics/CMakeLists.txt` | modify | code |
| `cmake/`: `dependencies.cmake` goes, its parts to the module that needs each; what the modules share | modify | code |
| `CMakePresets.json` | modify | config |
| `platform/CMakePresets.json`, `graphics/CMakePresets.json` | create | config |
| `graphics/renderer/tests/child_project.cmake` and the SDL3 stand-in: move to the root `cmake/`, where every module's tests reach them | modify | code |
| `graphics/renderer/tests/`, `graphics/material_reload/tests/`: the tests that build a project of their own | modify | code |
| `tests/` at the root: the projects that add ngen's root, and modules in either order | create | code |
| Each library's `CMakeLists.txt`, its tests', and the examples': the opening `# Spec:` line | modify | code |
| `graphics/examples/android/app/build.gradle` | modify | code |
| `readme.md`, `platform/readme.md`: how to use one module, and the whole engine | modify | config |
| `CLAUDE.md`: the checks (main session) | modify | config |

**Fixed:** target names and aliases, include paths, option and preset names, the CMake functions a game calls and their
arguments, package versions, existing test names; the root keeps its `windows-allocation` build preset, and `graphics/` has one too;
a new build file, and a module's own `CMakeLists.txt`, open with `# Spec: build. Behaviour changes go through it.`
(`platform/CMakeLists.txt`, its library's too, names `build` and `platform`), and a library's or the examples' name the spec of
that library or of the examples.
**Free:** the names and split of the files in the root `cmake/`; whether the presets share one included file; how a module is kept
from being added twice; how the test projects are laid out.
**Guardrails:**
- The main session edits `CLAUDE.md` and the specs, after the build and before the review; the implementer reports the commands they
  should hold.
- An imported target a module finds (`Vulkan::Vulkan`, an installed SDL3) is visible to every directory that links that module, the
  game's included, because an imported target is otherwise local to the directory that found it.
- A needed module is added with a build folder of its own named explicitly, because its source folder is outside the one adding it.
- An explicit `-D` value for an option always wins over its default.
- ctest runs from the build folder of whichever project was configured, so each project that builds tests enables testing itself.
- The tests that add ngen's graphics functions to a game add `graphics/`, because they also run when it is the project configured.
- The generator and tool arguments a child-project test passes come from one list beside `child_project.cmake`, whose opening comment
  says it serves any module's tests, and `material_parent.cmake` configures and builds with its helpers.
- The new tests use the packages this build already has, so they need no network. A test outside the folder that fetches a package gets
  its source folder with `FetchContent_GetProperties`, and configure stops if it is empty, because an empty override downloads silently.
- A test that a package is not fetched gives the child project no override for it, and checks that the child's `_deps` holds no folder
  of that package.
- Each new test's work folder is added to the names `layout_header_paths.cmake` skips.

**Done when:**
- *Agent-checkable:* every acceptance criterion in Changes is covered by a test · built and tested from the root, from `platform/` and
  from `graphics/`, everything passes, the `allocation` tests included · the root's `ctest -N` lists every test it listed before ·
  the Android APK builds · every `CMakeLists.txt` that builds an ngen library, its tests or the examples opens with a `# Spec:` line
- *Human check:* from `graphics/`, run `cmake --preset windows` and `cmake --build --preset windows`, then `example_mesh` from
  `graphics/build/windows/examples/Debug/`; it looks as it did before.

**Delegation:** deep implementer, full review. Changes how every game and developer adds ngen.

### Documents by module  [ready]

**Blocked by:** [Build](build.md) › `Modules as projects`, [Platform](platform/platform.md)
**Milestone:** [One ngen repository](README.md)

**Brief:** Each module holds its own documents and agent instructions, so a session started in the module's
folder has what it needs.

**Changes:**
- **Add** (Constraints and key decisions): "A module's documents live in its own `documents/` folder, with
  the same roles as the root's, and its `CLAUDE.md` holds the checks and rules that are its alone. The root
  `documents/specs/` holds this spec and an index linking to each module's, with the milestones and later
  work that belong to no one module. The root `CLAUDE.md` holds the rules every module shares."
- **Add** (Constraints and key decisions): "A module's checks are commands run from the module's folder, with
  that module's presets, given in its `CLAUDE.md`. A change to a module others need, the root build or the root
  `cmake/` runs the root's checks and every module's."

**Migration:**
- `documents/specs/platform/platform.md` → `platform/documents/specs/platform.md`, a one-file feature that holds its own
  *Not yet planned*; `documents/specs/graphics/` → `graphics/documents/specs/`; `documents/specs/examples/` →
  `graphics/documents/specs/examples/` and `documents/specs/example_android.md` →
  `graphics/documents/specs/example_android.md`, both listed in the graphics index; `documents/design/` and
  `documents/technical/` → `graphics/documents/`.
- Every line under the root index's *Later* moves to the index, or one-file spec, of the module whose spec
  it names; a line naming specs of two modules goes to the first named. Lines about new things, about this
  spec or about no spec stay at the root. The sub-indexes' pointers to the root index name their module's.
- `CLAUDE.md` splits: the Vulkan, MoltenVK, allocation and Android checks, the `gpu` test label, the
  frame allocation rules and the Android `/nfx:health` exclusion go to a new `graphics/CLAUDE.md`,
  with commands run from `graphics/` (`cmake --preset windows`, `cmake --build --preset windows`,
  `ctest --test-dir build/windows -C Debug`). The C++ guidelines and the root build's checks stay at the root,
  which also says that sessions start in a module's folder, that all modules share one branch, so two worked on
  at once use a `git worktree` each, and where documents live.
- `platform/CLAUDE.md` is new: it gives platform's own checks, run from `platform/`, and says a change there runs
  the root's and graphics' too.
- `readme.md` describes ngen, how to use one module or the whole engine, and links to each module's readme; a new
  `graphics/readme.md` takes what is about graphics.
- `documents/exploration/` stays where it is: it is untracked.

**Read first:** `CLAUDE.md`, `readme.md`, `documents/specs/README.md`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CLAUDE.md`, `readme.md`, `documents/specs/README.md` | modify | config |
| `graphics/CLAUDE.md`, `platform/CLAUDE.md`, `graphics/readme.md` | create | config |
| The documents in *Migration* | modify | config |

**Fixed:** every spec keeps its ID and its text, links and later-work lines apart.
**Free:** the order and wording of the readmes.

**Done when:**
- *Agent-checkable:* the spec lint finds no error in any spec folder · every relative link in a tracked
  Markdown file resolves · every *Later* line of the old root index is in exactly one index or spec · the
  commands in `CLAUDE.md`, `graphics/CLAUDE.md` and `platform/CLAUDE.md` pass when run from their folders
- *Human check:* start Claude Code in `graphics/` and run `/nfx:spec status`; it lists the graphics later work.

**Delegation:** main session only, light review. Moves specs and rewrites agent instructions, which an
implementer never edits.

### Core in the repository  [ready]

**Blocked by:** [Build](build.md) › `Documents by module`, [Platform](platform/platform.md), [RHI handles](graphics/rhi/handles/handles.md)
**Milestone:** [One ngen repository](README.md)

**Brief:** ngen_core joins as the module `core/`, and the platform and graphics modules take `ngen::Error`, `Handle` and
`HandlePool` from it in place of their own copies.

**Changes:**
- **Replace** (Constraints and key decisions): in the modules' line, "they are `platform/` (`ngen_platform`" with
  "they are `core/` (`ngen_core`), `platform/` (`ngen_platform`".
- **Replace** (Constraints and key decisions): "`graphics/` needs `platform/`." with "`core/` needs no other module; `platform/`
  needs `core/`, and `graphics/` needs both."
- **Replace** (Constraints and key decisions): "(`../platform`)" with "(`../core`)".
- **Replace** (Constraints and key decisions): "`NGEN_BUILD_GRAPHICS` (default ON); off, it adds neither `graphics/` nor
  `platform/`." with "`NGEN_BUILD_GRAPHICS` (default ON); off, it adds neither `graphics/` nor `platform/`. `core/` is always
  added."
- **Remove** (platform › Goal): "It also holds `ngen::Error`, the error type every ngen module returns."
- **Remove** (platform › Scope): "`ngen::Error`, the shared error value."
- **Remove** (platform › Modules and interfaces): the *Error* module, and every mention of `error.h`
  in *Constraints and key decisions*.
- **Replace** (platform › Constraints and key decisions): "holds `Error`, `Window` and `FakeWindow`" with
  "holds `Window` and `FakeWindow`". The exception for `ngen::Error` and `ngen::ErrorCode` in the namespace
  constraint goes too.
- **Add** (platform › Constraints and key decisions): "`ngen_platform` links `ngen::core` publicly, for
  `ngen::Error`." Its *Blocked by* gains Core.
- **Remove** (rhi-handles › Modules and interfaces): the declarations of `Handle` and `HandlePool`, the
  first two *Requirements* and the first two *Acceptance* items. The RHI's handle types and `RetiringPool` stay.
- **Add** (rhi-handles › Modules and interfaces): "`Handle` and `HandlePool` are core's, named in
  `ngen::rhi` too by using-declarations in `<ngen/rhi/handle.h>`." Its *Blocked by* gains Core.
- **Add** (core › Handles, in its stale-handle requirement): a stale handle stays stale "until the slot's
  generation, which wraps past 0 to 1, comes round to its own".
- **Remove** (core › Scope and Constraints): the lines on modules fetching ngen_core with `FetchContent`, its tag, its
  local checkout and `NGEN_CORE_BUILD_TESTS`. (The core spec arrives with the import, so it has no pointer to this
  change until then.)
- **Add** (core › Constraints and key decisions): "Its tests (`ngen_core_tests`) are built when
  `NGEN_BUILD_TESTS` applies to it."

**Migration:**
- Before the implementer starts, the main session imports the module on the branch the change is built on with
  `git subtree add --prefix=core ../ngen_core master`, which commits and keeps its history.
- What the root already provides is deleted from `core/`: `cmake/`, `.clang-tidy`, `.gitignore`, `license.txt`. Its
  presets stay, brought in line with the other modules'. `core/CLAUDE.md` keeps only what is core's own: its checks, run
  from `core/`, that it holds nothing backend-specific, and that a change to it runs every module's checks and the root's.
- The line in core's index about the renderer moving to ngen_core goes.

**Read first:** `core/CMakeLists.txt`, `core/include/ngen/`, `graphics/rhi/include/ngen/rhi/handle.h`, `platform/CMakeLists.txt`,
`graphics/CMakeLists.txt`, the root `cmake/`, `graphics/renderer/tests/material_layout.cmake`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CMakeLists.txt`, `core/CMakeLists.txt`, `core/tests/CMakeLists.txt` | modify | code |
| `core/CMakePresets.json` | modify | config |
| `platform/include/ngen/error.h`, `platform/source/error.cpp`, `platform/tests/error_tests.cpp` | delete | code |
| `platform/CMakeLists.txt`, `platform/tests/CMakeLists.txt`, `graphics/CMakeLists.txt` | modify | code |
| `graphics/rhi/include/ngen/rhi/handle.h`, `graphics/rhi/CMakeLists.txt`, `graphics/rhi/tests/handle_tests.cpp` | modify | code |
| `core/README.md`, `platform/readme.md`, `graphics/rhi/readme.md` | modify | config |
| `core/CLAUDE.md`, and `documents/specs/README.md`, which links core's index and no longer says platform defines `ngen::Error` (main session) | modify | config |

**Fixed:** `<ngen/error.h>` and `<ngen/rhi/handle.h>` stay includable; code naming `ngen::rhi::Handle`,
`ngen::rhi::HandlePool` or an RHI handle type compiles unchanged; target `ngen_core`, alias `ngen::core`; `core/CMakeLists.txt`
opens with `# Spec: build, core. Behaviour changes go through them.`
**Free:** which of two duplicate tests is kept, so long as each thing checked still is.
**Guardrails:**
- The main session edits the `CLAUDE.md` files and the specs, after the build and before the review; the
  implementer reports the commands they should hold.
- `ngen_rhi` links `ngen::core` itself, because its public header includes core's, so `graphics/` adds `core/` itself too.
- The RHI's tag types (`BufferTag` and the others) stay in `ngen::rhi`, so a handle's type is unchanged.

**Done when:**
- *Agent-checkable:* `git grep` finds one definition each of `makeError`, `struct Handle` and `class HandlePool` · core's tests
  run from `core/` and in the root build · tests and build pass from the root and from each module, existing ones each checking what
  they checked, the `allocation` ones included · the Android APK builds
- *Human check:* none; the tests cover it.

**Delegation:** Sonnet implementer, full review. Small, but it is shared code every library includes.

### Audio in the repository  [ready]

**Blocked by:** [Build](build.md) › `Core in the repository`
**Milestone:** [One ngen repository](README.md)

**Brief:** ngen_audio joins as the module `audio/`, with its history. It takes core from the folder beside it, and works alone
without anything of the platform or graphics modules.

**Changes:**
- **Replace** (Constraints and key decisions): in the modules' line, "`platform/` (`ngen_platform`, and `ngen_platform_sdl` in
  `platform/sdl/`), and `graphics/`" with "`platform/` (`ngen_platform`, and `ngen_platform_sdl` in `platform/sdl/`), `audio/`
  (`ngen_audio`), and `graphics/`".
- **Replace** (Constraints and key decisions): "`platform/` needs `core/`, and `graphics/` needs both." with "`platform/` and `audio/`
  need `core/`, and `graphics/` needs `core/` and `platform/`."
- **Replace** (Constraints and key decisions): "`core/` is always added." with "`NGEN_BUILD_AUDIO` (default ON) does the same for
  `audio/`. `core/` is always added."
- **Replace** (Constraints and key decisions): "SDL3 by `platform/`;" with "SDL3 by `platform/`; miniaudio by `audio/`;".
- **Add** (Modules and interfaces › Projects, as acceptance):
  - "A project that adds only `audio/` configures and builds a program linking `ngen::audio` with Vulkan and SDL3 unfindable, and
    fetches neither SDL3, VulkanMemoryAllocator nor GoogleTest."
  - "A project that adds only `graphics/`, or the root with `NGEN_BUILD_AUDIO` off, has no `ngen::audio` target and fetches no
    miniaudio."
  - "A project that adds `audio/` and `graphics/` has `ngen_core` defined once."

**Migration:**
- Before the implementer starts, the main session imports the module on the branch the change is built on with
  `git subtree add --prefix=audio ../ngen_audio main`, which commits and keeps its history.
- What the root already provides is deleted from `audio/`: `.clang-tidy`, `.gitignore`, `license.txt`, and the ngen_core and
  GoogleTest parts of `cmake/dependencies.cmake`. Its presets stay, brought in line with the other modules'.
- `audio/CLAUDE.md` keeps its checks, run from `audio/`, the real-time thread rules, the `device` test label and any C++ rule the
  root lacks that is about audio alone; what it says of fetching ngen_core goes. A shared rule the root lacks (the type with
  identity only) moves to the root.

**Read first:** `audio/CMakeLists.txt`, `audio/cmake/dependencies.cmake`, `audio/tests/CMakeLists.txt`, `core/CMakeLists.txt`,
the root `cmake/` and `tests/`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CMakeLists.txt`, `audio/CMakeLists.txt`, `audio/cmake/dependencies.cmake`, `audio/tests/CMakeLists.txt` | modify | code |
| `audio/CMakePresets.json` | modify | config |
| `tests/` at the root: the projects that add ngen | modify | code |
| `readme.md`, `audio/README.md` | modify | config |
| `CLAUDE.md`, `audio/CLAUDE.md`, and `documents/specs/README.md`, which links audio's index (main session) | modify | config |

**Fixed:** target `ngen_audio`, alias `ngen::audio`, include paths, the `first_sounds` target and its tests' names;
miniaudio's pinned version; `audio/CMakeLists.txt` opens with `# Spec: build. Behaviour changes go through it.`
**Free:** how audio's build file is arranged.
**Guardrails:**
- The main session edits the `CLAUDE.md` files and the specs, after the build and before the review; the
  implementer reports the commands they should hold.
- `ngen_audio` links `ngen::core` and no graphics or platform library.
- A test project that adds the root with audio on is given the miniaudio source this build already has.

**Done when:**
- *Agent-checkable:* every acceptance criterion in Changes is covered by a test · every test audio had in its own repository
  passes, run from `audio/` and in the root build · existing tests still pass from the root and from each module, each checking
  what it checked · the Android APK builds · `git merge-base --is-ancestor` finds ngen_audio's `main` commit at the import in
  `HEAD`'s history, and `git blame audio/source/mixer/mixer.cpp` names audio's own commits
- *Human check:* from `audio/`, run `cmake --preset windows`, which finishes with no mention of Vulkan or SDL, then build and run
  `first_sounds <music.ogg> <effect.wav>` with files of yours; the music plays and space plays the effect.

**Delegation:** Sonnet implementer, full review. A build merge with stated requirements.

### Repository named ngen  [ready]

**Blocked by:** [Build](build.md) › `Audio in the repository`
**Milestone:** [One ngen repository](README.md)

**Brief:** The repository takes the name `ngen`, and the working copy becomes a fresh clone of it in place of the separate
renderer, core and audio folders.

**Changes:**
- **Add** (Constraints and key decisions): "The repository is `ngen`. One clone holds every module, because a module finds the
  modules it needs, and the shared CMake files, beside it."

**Migration:** the user does the steps marked *user*; nothing is deleted before the fresh clone is checked.
1. The main session renames what still calls the repository `ngen_renderer` (`CLAUDE.md`'s title among them; the library
   `ngen_renderer` keeps its name), and pushes.
2. The main session lists what git doesn't hold in the renderer, core and audio folders: ignored and untracked files, stashes,
   and branches, tags and commits not on GitHub. The user says what to keep.
3. *User:* rename the GitHub repository `ngen_renderer` to `ngen`, and archive `ngen_core` and `ngen_audio`, or leave them.
4. *User:* clone `ngen` into a new folder beside `E:\dev\ngen`, and copy into it what step 2 kept (`documents/exploration/` and
   `graphics/examples/android/local.properties` are the likely ones).
5. The checks run in the fresh clone.
6. *User:* delete the old folders, and move the clone to `E:\dev\ngen`. Claude Code's saved sessions belong to the old
   folder's path, so they are not listed in the new one.

**Read first:** `CLAUDE.md`, `readme.md`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CLAUDE.md`, `readme.md` | modify | config |

**Guardrails:**
- `ngen_core`'s local branch tracks no remote, so step 2 compares its commits with `core/`'s history before its folder is
  counted as safe to delete.

**Done when:**
- *Agent-checkable:* no tracked file calls the repository `ngen_renderer` · in the fresh clone, the root's checks and each
  module's pass
- *Human check:* open the fresh clone, see `core/`, `platform/`, `audio/` and `graphics/` at its root, and run `example_mesh` from
  `graphics/build/windows/examples/Debug/`.

**Delegation:** main session only, light review. Mostly steps only the user can take.
