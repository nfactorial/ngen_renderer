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
- The modules are `ngen_platform`, `ngen_rhi`, `ngen_rhi_vulkan`, `ngen_renderer` and
  `ngen_material_reload`, each in a root folder of its target's name, added in that order; then `example`.
- The options are `NGEN_BUILD_TESTS` (default ON), `NGEN_BUILD_EXAMPLE` (default ON) and
  `NGEN_BUILD_MATERIAL_RELOAD`. A test target is built only when `NGEN_BUILD_TESTS` is on.
- Unit tests use GoogleTest and GoogleMock, fetched with `FetchContent` (tag `v1.17.0`), registered
  with `gtest_discover_tests`; checks of the build and its outputs are CMake scripts and tools
  registered with `add_test`. `ctest` runs both.
- The Android build uses the NDK's toolchain, the Vulkan headers and `libvulkan` of the NDK's
  sysroot, and the host's `slangc`; it builds no test target.

## Modules and interfaces

### Root project  (CMakeLists.txt, CMakePresets.json, cmake/dependencies.cmake)

Configures ngen as a whole. It owns the options, the package fetching and the list of modules.

**Requirements:**
- Every ngen target and CMake function a game calls is usable from the project that added ngen
  with `add_subdirectory`.

## Pending changes

### Folders by module  [ready]

**Blocked by:** [Platform](platform/platform.md)
**Milestone:** [One ngen repository](README.md)

**Brief:** The code moves into one folder for each module a game chooses between: `platform/` and
`graphics/`, the latter holding a folder for each graphics library. Build files stop naming one
another's folders, so a library can be moved without editing the others. Targets, include paths and
behaviour stay as they are.

**Changes:**
- **Replace** (Constraints and key decisions): "The modules are `ngen_platform`, `ngen_rhi`,
  `ngen_rhi_vulkan`, `ngen_renderer` and `ngen_material_reload`, each in a root folder of its target's name,
  added in that order; then `example`." with "A module is a root folder with a `CMakeLists.txt` that adds
  its libraries: `platform/` (`ngen_platform`, and `ngen_platform_sdl` in `platform/sdl/`), then
  `graphics/`, which adds `rhi/` (`ngen_rhi`), `rhi_vulkan/` (`ngen_rhi_vulkan`), `renderer/`
  (`ngen_renderer`) and `material_reload/` (`ngen_material_reload`), in that order. `example/` is added after
  the modules. A library's folder is its target's name without `ngen_`; the target keeps the prefix."
- **Add** (Constraints and key decisions): "The root project is named `ngen`."
- **Add** (Constraints and key decisions): "A build file or test script names only paths inside its own
  library's folder. What another library needs from it (shaders, private headers for tests, test shaders and
  scripts) is given by the library that owns it, as a target's usage requirement or one variable or
  property that the owner sets. A script run with `cmake -P` receives such paths as arguments. The only
  build paths naming another folder are the `add_subdirectory` and `include` calls of the
  `CMakeLists.txt` directly above it, because a library must be movable by editing its parent alone.
  Three places belong to no library and may be named through a variable: ngen's root, set once by the root
  `CMakeLists.txt`, for a test that adds ngen as a game does; the top project's source and build folders;
  and `graphics/cmake/`, set by `graphics/CMakeLists.txt`. No path to a library's folder is built from them."
- **Add** (Constraints and key decisions): "A CMake script sits with what it serves: material building and
  shader embedding in `graphics/renderer/cmake/`, Slang's libraries in `graphics/material_reload/cmake/`,
  shader compiling, which several graphics libraries and the examples use, in `graphics/cmake/`, and
  package fetching in the root `cmake/`."

**Migration:**
- Move with `git mv`, so history follows: `ngen_platform` → `platform`, `ngen_rhi` → `graphics/rhi`,
  `ngen_rhi_vulkan` → `graphics/rhi_vulkan`, `ngen_renderer` → `graphics/renderer`,
  `ngen_material_reload` → `graphics/material_reload`; `cmake/shaders.cmake` → `graphics/cmake/`;
  `cmake/material_reload.cmake` → `graphics/material_reload/cmake/`; `cmake/materials.cmake`, `embed_binary.cmake`,
  `material_block_check.cmake`, `material_layout_header.cmake` and `material_reflection_check.cmake` →
  `graphics/renderer/cmake/`.
- At the fold, the main session rewrites the old folder paths and the moved scripts' paths
  (`cmake/materials.cmake` → `graphics/renderer/cmake/materials.cmake`, and so on) in every spec outside this
  file's pending changes, `documents/design`, `documents/technical`, the readmes and `CLAUDE.md`, with one
  script that changes nothing else. No tracked Markdown file then names an old folder or script path.

**Read first:** `CMakeLists.txt`, `cmake/`, `ngen_renderer/CMakeLists.txt`, `ngen_renderer/tests/CMakeLists.txt` and the
`.cmake` scripts beside it, `ngen_material_reload/tests/CMakeLists.txt` and the scripts beside it,
`example/CMakeLists.txt`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CMakeLists.txt` | modify | code |
| `graphics/CMakeLists.txt` | create | code |
| The moved folders and scripts in *Migration* | modify | code |
| `.clang-tidy`: `HeaderFilterRegex` matches headers under `core/`, `platform/`, `graphics/`, `audio/` and `example/`, whatever the checkout is named, and its comment says so | modify | config |
| `graphics/rhi_vulkan/tests/CMakeLists.txt`: a target giving the private and test headers other libraries' tests use | modify | code |
| `graphics/renderer/tests/CMakeLists.txt`, `material_build.cmake`, `material_layout.cmake`, `material_layout/CMakeLists.txt`, `material_parent.cmake`, `module_usage.cmake` | modify | code |
| `graphics/material_reload/tests/CMakeLists.txt`, `reload_parent.cmake`, `use_reload.cmake`, `missing_slang.cmake`, `layout_header_paths.cmake` | modify | code |

**Fixed:** target names and aliases, public include paths, option names, preset names, the names and
arguments of the CMake functions a game calls (`ngen_compile_material`, `ngen_compile_slang_module`,
`ngen_use_material_reload`, `ngen_copy_slang_runtime`), test names; `graphics/CMakeLists.txt` opens with
`# Spec: build. Behaviour changes go through it.`
**Free:** the names of the variables, properties and test support targets that carry paths; how the test
scripts take their arguments.
**Guardrails:**
- A test script that copies part of ngen to edit it keeps working on a copy, never on the source.
- A folder found from a script's own location uses `CMAKE_CURRENT_LIST_DIR`, because the material functions
  are called from a game's directories.
- The main build passes the `material_layout` test project its include folders, read from the `ngen_renderer`
  target with what it links, so a library added beneath it needs no edit there.
- `ngen_shared_slang_modules`' rules stay defined in exactly one directory.

**Done when:**
- *Agent-checkable:* `ctest -N` lists the same tests as before the change, and all pass, the `allocation`
  ones included · the Android APK builds · `git grep -E "ngen_(platform|rhi|rhi_vulkan|renderer|material_reload)/"`
  over `*.cmake`, `CMakeLists.txt` and Gradle files finds nothing · `git grep -nE "PROJECT_SOURCE_DIR|SOURCE_ROOT|NGEN_ROOT"` over build files
  and scripts shows only the uses the paths rule allows · `git log --follow` on a moved file reaches its earlier history
- *Human check:* run `example_mesh` and `example_materials` from `build/windows/example/Debug/`; both look as they
  did before.

**Delegation:** deep implementer, full review. Every graphics test script changes how it finds its files.

### Documents by module  [ready]

**Blocked by:** [Build](build.md) › `Folders by module`, [Platform](platform/platform.md)
**Milestone:** [One ngen repository](README.md)

**Brief:** Each module holds its own documents and agent instructions, so a session started in the module's
folder has what it needs.

**Changes:**
- **Add** (Constraints and key decisions): "A module's documents live in its own `documents/` folder, with
  the same roles as the root's, and its `CLAUDE.md` holds the checks and rules that are its alone. The root
  `documents/specs/` holds this spec and an index linking to each module's, with the milestones and later
  work that belong to no one module. The root `CLAUDE.md` holds the rules every module shares."
- **Add** (Constraints and key decisions): "A module's checks are commands run from the module's folder,
  given in its `CLAUDE.md`. A change to `platform/`, the root build or anything several modules use runs
  every module's checks."

**Migration:**
- `documents/specs/platform/platform.md` → `platform/documents/specs/platform.md`, a one-file feature that holds its own
  *Not yet planned*; `documents/specs/graphics/` → `graphics/documents/specs/`; `documents/design/` and
  `documents/technical/` → `graphics/documents/`; `documents/specs/examples/` →
  `example/documents/specs/examples/` and `documents/specs/example_android.md` →
  `example/documents/specs/example_android.md`, with a new area index `example/documents/specs/README.md`.
- Every line under the root index's *Later* moves to the index, or one-file spec, of the module whose spec
  it names; a line naming specs of two modules goes to the first named. Lines about new things, about this
  spec or about no spec stay at the root. The sub-indexes' pointers to the root index name their module's.
- `CLAUDE.md` splits: the Vulkan, MoltenVK, allocation and Android checks, the `gpu` test label, the
  frame allocation rules and the Android `/nfx:health` exclusion go to a new `graphics/CLAUDE.md`,
  its commands rewritten to run from `graphics/` (`cmake -S .. --preset windows`,
  `cmake --build ../build/windows --config Debug`, `ctest --test-dir ../build/windows -C Debug`). The C++
  guidelines stay at the root, which also says that sessions start in a module's folder, that all modules
  share one branch, so two worked on at once use a `git worktree` each, and where documents live.
- `platform/CLAUDE.md` is new: it says a change there runs every module's checks, and gives the commands to run
  them from `platform/`.
- `readme.md` describes ngen and links to each module's readme; a new `graphics/readme.md` takes what
  is about graphics.
- `documents/exploration/` stays where it is: it is untracked.

**Read first:** `CLAUDE.md`, `readme.md`, `documents/specs/README.md`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CLAUDE.md`, `readme.md`, `documents/specs/README.md` | modify | config |
| `graphics/CLAUDE.md`, `platform/CLAUDE.md`, `graphics/readme.md`, `example/documents/specs/README.md` | create | config |
| The documents in *Migration* | modify | config |

**Fixed:** every spec keeps its ID and its text, links and later-work lines apart.
**Free:** the order and wording of the readmes.

**Done when:**
- *Agent-checkable:* the spec lint finds no error in any spec folder · every relative link in a tracked
  Markdown file resolves · every *Later* line of the old root index is in exactly one index or spec · the
  commands in `graphics/CLAUDE.md` and `platform/CLAUDE.md` pass when run from their folders
- *Human check:* start Claude Code in `graphics/` and run `/nfx:spec status`; it lists the graphics later work.

**Delegation:** main session only, light review. Moves specs and rewrites agent instructions, which an
implementer never edits.

### Core in the repository  [ready]

**Blocked by:** [Build](build.md) › `Documents by module`, [Platform](platform/platform.md), [RHI handles](graphics/rhi/handles/handles.md)
**Milestone:** [One ngen repository](README.md)

**Brief:** ngen_core joins as the module `core/`, and the renderer's libraries take `ngen::Error`, `Handle` and
`HandlePool` from it in place of their own copies.

**Changes:**
- **Replace** (Constraints and key decisions): in the modules' line, "`platform/` (`ngen_platform`" with
  "`core/` (`ngen_core`), `platform/` (`ngen_platform`".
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
- **Remove** (core › Scope and Constraints): the lines on fetching ngen_core with `FetchContent`, its tag,
  its local checkout, `NGEN_CORE_BUILD_TESTS` and its own presets. (The core spec arrives with the
  import, so it has no pointer to this change until then.)
- **Add** (core › Constraints and key decisions): "Its tests (`ngen_core_tests`) are built when
  `NGEN_BUILD_TESTS` is on."

**Migration:**
- Before the implementer starts, the main session imports the module on the milestone branch with
  `git subtree add --prefix=core ../ngen_core master`, which commits.
- What the root already provides is deleted from `core/`: `CMakePresets.json`, `cmake/`, `.clang-tidy`,
  `.gitignore`, `license.txt`. `core/CLAUDE.md` keeps only what is core's own: it holds nothing
  backend-specific, and a change to it runs every module's checks.
- The line in core's index about the renderer moving to ngen_core goes.

**Read first:** `core/CMakeLists.txt`, `core/include/ngen/`, `graphics/rhi/include/ngen/rhi/handle.h`, `platform/CMakeLists.txt`,
`graphics/renderer/tests/material_layout.cmake`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CMakeLists.txt`, `core/CMakeLists.txt`, `core/tests/CMakeLists.txt` | modify | code |
| `platform/include/ngen/error.h`, `platform/source/error.cpp`, `platform/tests/error_tests.cpp` | delete | code |
| `platform/CMakeLists.txt`, `platform/tests/CMakeLists.txt` | modify | code |
| `graphics/rhi/include/ngen/rhi/handle.h`, `graphics/rhi/CMakeLists.txt`, `graphics/rhi/tests/handle_tests.cpp` | modify | code |
| `core/README.md`, `platform/readme.md`, `graphics/rhi/readme.md` | modify | config |
| `core/CLAUDE.md`, and `documents/specs/README.md`, which links core's index and no longer says platform defines `ngen::Error` (main session) | modify | config |

**Fixed:** `<ngen/error.h>` and `<ngen/rhi/handle.h>` stay includable; code naming `ngen::rhi::Handle`,
`ngen::rhi::HandlePool` or an RHI handle type compiles unchanged; target `ngen_core`, alias `ngen::core`.
**Free:** which of two duplicate tests is kept, so long as each thing checked still is.
**Guardrails:**
- The main session edits the `CLAUDE.md` files and the specs, after the build and before the review; the
  implementer reports the commands they should hold.
- `ngen_rhi` links `ngen::core` itself, because its public header includes core's.
- The RHI's tag types (`BufferTag` and the others) stay in `ngen::rhi`, so a handle's type is unchanged.

**Done when:**
- *Agent-checkable:* `git grep` finds one definition each of `makeError`, `struct Handle` and `class HandlePool` · core's tests
  run in the root build · tests and build pass, existing ones each checking what it checked, the
  `allocation` ones included · the Android APK builds
- *Human check:* none; the tests cover it.

**Delegation:** Sonnet implementer, full review. Small, but it is shared code every library includes.

### Audio in the repository  [ready]

**Blocked by:** [Build](build.md) › `Core in the repository`
**Milestone:** [One ngen repository](README.md)

**Brief:** ngen_audio joins as the module `audio/`, with its history, behind an option.

**Changes:**
- **Replace** (Constraints and key decisions): in the modules' line, "`example/` is added after the modules"
  with "then `audio/` (`ngen_audio`). `example/`, the graphics examples, is added after the modules; audio's own are in
  `audio/examples/`".
- **Replace** (Constraints and key decisions): "The options are `NGEN_BUILD_TESTS` (default ON), `NGEN_BUILD_EXAMPLE`
  (default ON) and `NGEN_BUILD_MATERIAL_RELOAD`." with "The options are `NGEN_BUILD_AUDIO` (default ON),
  `NGEN_BUILD_TESTS` (default ON), `NGEN_BUILD_EXAMPLE` (default ON, every module's examples) and
  `NGEN_BUILD_MATERIAL_RELOAD`. With `NGEN_BUILD_AUDIO` off, `audio/` is not added and miniaudio is not fetched."
- **Replace** (Constraints and key decisions): "package fetching in the root `cmake/`" with "fetching shared
  packages in the root `cmake/`, and miniaudio in `audio/cmake/`".
- **Add** (Constraints and key decisions): "The Android example's build has `NGEN_BUILD_AUDIO` off."
- **Replace** (audio-example › Constraints and key decisions): "`NGEN_BUILD_EXAMPLES` (default ON)" with
  "`NGEN_BUILD_EXAMPLE`". (The audio specs arrive with the import, so they have no pointer to this
  change until then.)

**Migration:**
- Before the implementer starts, the main session imports the module on the milestone branch with
  `git subtree add --prefix=audio ../ngen_audio main`, which commits and keeps its history.
- What the root already provides is deleted from `audio/`: `CMakePresets.json`, `.clang-tidy`, `.gitignore`,
  `license.txt`, and the ngen_core and GoogleTest parts of `cmake/dependencies.cmake`.
- `audio/CLAUDE.md` keeps its checks, rewritten to run from `audio/` as graphics' are, the real-time
  thread rules, the `device` test label and any C++ rule the root lacks that is about audio alone. A
  shared rule the root lacks (the type with identity only) moves to the root.

**Read first:** `audio/CMakeLists.txt`, `audio/cmake/dependencies.cmake`, `audio/tests/CMakeLists.txt`, `cmake/dependencies.cmake`,
`example/android/app/build.gradle`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CMakeLists.txt`, `audio/CMakeLists.txt`, `audio/cmake/dependencies.cmake`, `audio/tests/CMakeLists.txt` | modify | code |
| `example/android/app/build.gradle` | modify | code |
| `graphics/renderer/tests/`, `graphics/material_reload/tests/`: the projects that add ngen turn audio off | modify | code |
| `readme.md`, `audio/README.md` | modify | config |
| `CLAUDE.md`, `audio/CLAUDE.md`, and `documents/specs/README.md`, which links audio's index (main session) | modify | config |

**Fixed:** target `ngen_audio`, alias `ngen::audio`, include paths, the `first_sounds` target and its tests' names;
miniaudio's pinned version.
**Free:** how audio's build file is arranged.
**Guardrails:**
- The main session edits the `CLAUDE.md` files and the specs, after the build and before the review; the
  implementer reports the commands they should hold.
- Audio takes its paths from its own folder: `PROJECT_SOURCE_DIR` is the root's in this build.
- `ngen_audio` links `ngen::core` and no graphics or platform library.

**Done when:**
- *Agent-checkable:* every test audio had in its own repository runs in the root build and passes ·
  configuring with `NGEN_BUILD_AUDIO` off gives no `ngen_audio` target and no miniaudio folder in
  `_deps` · existing tests still pass, each checking what it checked · the Android APK builds ·
  `git merge-base --is-ancestor` finds ngen_audio's `main` commit at the import in `HEAD`'s
  history, and `git blame audio/source/mixer/mixer.cpp` names audio's own commits
- *Human check:* run `first_sounds <music.ogg> <effect.wav>` from the build folder with files of yours; the
  music plays and space plays the effect.

**Delegation:** Sonnet implementer, full review. A build merge with stated requirements.

### Optional modules  [ready]

**Blocked by:** [Build](build.md) › `Audio in the repository`, [Platform](platform/platform.md)
**Milestone:** [One ngen repository](README.md)

**Brief:** A game that adds ngen builds, finds and downloads only what the modules it chose need, and a
developer can configure one module alone.

**Changes:**
- **Replace** (Constraints and key decisions): in the options' line, "`NGEN_BUILD_AUDIO` (default ON), `NGEN_BUILD_TESTS`
  (default ON), `NGEN_BUILD_EXAMPLE` (default ON, every module's examples)" with "`NGEN_BUILD_GRAPHICS` (default ON),
  `NGEN_BUILD_AUDIO` (default ON), `NGEN_BUILD_TESTS` and `NGEN_BUILD_EXAMPLE` (every module's examples), both on by
  default only when ngen is the top-level project".
- **Add** (Constraints and key decisions): "`core/` is always built. `platform/`, `graphics/` and `example/` are
  added only when `NGEN_BUILD_GRAPHICS` is on. `NGEN_BUILD_MATERIAL_RELOAD` has no effect when it is off."
- **Replace** (Constraints and key decisions): "fetching shared packages in the root `cmake/`, and miniaudio
  in `audio/cmake/`" with "getting packages in the module that needs them: SDL3 in `platform/`, Vulkan,
  `slangc` and VulkanMemoryAllocator in `graphics/`, miniaudio in `audio/`. The root gets only GoogleTest, and
  only when `NGEN_BUILD_TESTS` is on".
- **Replace** (Scope): "Fetching the packages, the test framework among them." with "Fetching GoogleTest."
- **Replace** (Modules and interfaces › Root project): "It owns the options, the package fetching and the list
  of modules." with "It owns the options, GoogleTest and the list of modules."
- **Add** (Constraints and key decisions): "The presets `windows-graphics`, `windows-audio`, `macos-graphics` and
  `macos-audio` are `windows` and `macos` with the other module off, each building in `build/<preset name>`. A module's
  checks use its own preset; `windows` and `macos` build everything."
- **Add** (Modules and interfaces › Root project, as acceptance):
  - "A project that adds ngen with only audio on configures and builds a program linking `ngen::audio` with
    Vulkan and SDL3 unfindable, and fetches neither SDL3, VulkanMemoryAllocator nor GoogleTest."
  - "A project that adds ngen with only graphics on has no `ngen::audio` target and fetches no miniaudio, and a
    program in the game's own folder linking `ngen::platform_sdl` and `ngen::rhi_vulkan` configures and generates
    with SDL3 found as an installed package (a stub serves)."
  - "A project that adds ngen and sets no option gets no ngen test or example target."

**Read first:** `CMakeLists.txt`, `CMakePresets.json`, `cmake/dependencies.cmake`, `platform/sdl/CMakeLists.txt`, `graphics/CMakeLists.txt`,
`graphics/renderer/tests/material_parent.cmake` and `child_project.cmake` (how a test configures a project that adds ngen)

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `CMakeLists.txt`, `platform/CMakeLists.txt`, `graphics/CMakeLists.txt`, `audio/CMakeLists.txt` | modify | code |
| `cmake/dependencies.cmake` | modify or split | code |
| `CMakePresets.json` | modify | config |
| `tests/` at the root: the projects that add ngen with chosen modules, and `child_project.cmake`, moved from the renderer's tests; the root gives its path to every module's tests | create | code |
| `graphics/renderer/tests/` and `graphics/material_reload/tests/`: the scripts that include `child_project.cmake`, and `layout_header_paths.cmake` | modify | code |
| `readme.md` | modify | config |
| `CLAUDE.md` and each module's (main session) | modify | config |

**Fixed:** the option and preset names above; `windows`, `macos` and `windows-allocation` keep building what they built;
package versions; each new build file opens with `# Spec: build. Behaviour changes go through it.`
**Free:** how the test projects are laid out.
**Guardrails:**
- The main session edits the `CLAUDE.md` files and the specs, after the build and before the review; the
  implementer reports the commands they should hold.
- An imported target a module finds (`Vulkan::Vulkan`, an installed SDL3) is visible to every directory that
  links that module, `example/` and the game's included, because an imported target is otherwise local to
  the directory that found it.
- An explicit `-D` value for an option always wins over its default.
- The new tests use the packages this build already has, so they need no network. A test outside the folder
  that fetches a package gets its source folder with `FetchContent_GetProperties`, and configure stops if it is
  empty, because an empty override downloads silently.
- A test that a package is not fetched gives the child project no override for it, and checks that the
  child's `_deps` holds no folder of that package.
- The audio-only test is registered when `NGEN_BUILD_AUDIO` is on, the graphics-only test when
  `NGEN_BUILD_GRAPHICS` is on, and the no-options test when both are.
- VulkanMemoryAllocator is fetched by `graphics/CMakeLists.txt` itself, so every graphics library's tests see
  its source folder.
- Each new test's work folder is added to the names `layout_header_paths.cmake` skips.

**Done when:**
- *Agent-checkable:* every acceptance criterion in Changes is covered by a test · tests and build pass, existing
  ones each checking what it checked · the commands in each module's `CLAUDE.md` pass from that module's
  folder · the Android APK builds
- *Human check:* from `audio/`, run `cmake -S .. --preset windows-audio`; it finishes with no mention of Vulkan or SDL.

**Delegation:** deep implementer, full review. Changes how every game finds ngen's packages.
