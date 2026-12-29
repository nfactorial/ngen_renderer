# Material reload — Spec

> - **Template:** v1 · **ID:** material-reload
> - **Status:** built
> - **Blocked by:** [Renderer](renderer/renderer.md), [Materials](renderer/material/material.md), [Material store](renderer/material_store/material_store.md), [Material build](renderer/material_build/material_build.md)
> - **Background (not needed to build):** Feature: [Graphics](README.md) · Design: [materials](../../design/materials.md) · Technical: [renderer](../../technical/renderer.md) · Inputs: none

## Goal

`MaterialReloader` changes what a running game's materials draw when their Slang source is saved. It watches the files each
material is compiled from, compiles a changed one in process, and gives the result to the material store behind the same
handles. An edit that fails to compile, or that changes the parameter layout, is reported and the old look stays. It is a
library of its own for desktop development builds, so a game ships without the compiler by not linking it.

## Scope

**In:**
- The library `ngen_material_reload`, its build option and the copying of Slang's libraries beside a program.
- Compiling a material from source in process, and comparing its layout with the one the game was built with.
- Watching files, and replacing the shaders of the materials whose files changed.

**Out (non-goals):**
- Android and iOS.
- Reloading what is not a material: a draw item's shader, the sprite shader, the tone mapper's.
- Changing a material's parameter values, resources or layout. A changed layout needs the game built again.
- Compiling on another thread, or keeping compiled modules between reloads.
- Reporting the warnings of a compile that succeeds.
- Catching an edit that keeps the parameter layout but changes what the game's C++ must supply: the element type of a
  texture or buffer, the type of a value of the same size, or the blocks and push constants of ngen's own modules. The build
  accepts these too, so they are the editor's responsibility in a reload as in a build.

## Constraints and key decisions

- It is the static library `ngen_material_reload`, alias `ngen::material_reload`, in the folder `ngen_material_reload/`,
  linking `ngen::renderer` publicly and Slang privately. Its C++ types are in namespace `ngen::renderer`. No public header
  names a Slang type, and `ngen_renderer` neither links nor names this library.
- It is built when the CMake option `NGEN_BUILD_MATERIAL_RELOAD` is on. The option defaults to on, and to off for Android
  and iOS.
- Slang's `slang.h` and `slang` library are those of the Vulkan SDK `slangc` comes from, found through `VULKAN_SDK` (the
  header in the `slang` folder of its include folder). When the option is on and either is not found, configure stops with a
  message naming the option and what is missing.
- `ngen_copy_slang_runtime(<target>)`, in `cmake/material_reload.cmake`, available to every project that adds ngen with
  `add_subdirectory`, makes a build of `<target>` on Windows copy `slang.dll`, `slang-compiler.dll` and `slang-glslang.dll`
  beside it when they differ. All three are needed, because without the last Slang gives unoptimised SPIR-V and no error.
  Elsewhere it does nothing: a program finds the libraries through its build's run path. With the option off it stops
  configure with a message, so a project that may be configured that way calls it only `if (TARGET ngen::material_reload)`.
- One Slang global session serves the reloader's life, because starting one takes over 100 ms. Each compile has a new
  session, because a session keeps the modules it has loaded and would not see an edit.
- Everything made from the global session is released before it.
- The SDK's `slang.lib` is a release build, so a Debug ngen uses it only through its COM interfaces and passes it no C++
  library type.
- Everything runs on the calling thread. A reload blocks it for about 0.1 s for each source.
- A material is compiled from source alone, ngen's own modules included, so an edit to any of them is seen.
- ngen's shader folders are the ones it is built from, `ngen_renderer/shaders/material` and `ngen_renderer/shaders/lighting`,
  given to the library as absolute paths by its build.
- Paths are UTF-8, as Slang takes and gives them, and are converted as such to and from `std::filesystem::path`. The
  library compiles with `/utf-8` on MSVC.

## Modules and interfaces

### MaterialReloader  (ngen_material_reload/include/ngen/renderer/material_reloader.h)

Owns which materials are watched, when their files are looked at, and the replacing of their shaders.

**Interface:**
- `struct MaterialReload { std::string material; std::expected<void, ngen::Error> result; }`: one source `update` tried:
  the path of the material's source, and whether every material watched with it now draws with it.
- `class MaterialReloader`, move-only (a moved-from one may only be destroyed or assigned to):
  - `static std::expected<MaterialReloader, ngen::Error> create()`: starts Slang; `Internal` when it cannot be started.
  - `std::expected<void, ngen::Error> watch(MaterialHandle, const MaterialSource &, const MaterialLayout &)`: watches a
    material built from that source, with that layout: `kSource` and `kLayout` of its layout header. Both are copied.
    Of materials that share a shader, one is watched. `InvalidArgument` naming `material` for a null handle, or `source`
    for one with no material path. Watching a handle again replaces what it was watched with.
  - `std::vector<MaterialReload> update(MaterialStore &, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now())`:
    called between frames, typically before each; looks at the files when a check is due and reloads what changed. It
    returns one entry for each source it tried, in the order first watched, and is empty when it tried none. The store is
    the one the handles are of.

**Requirements:**
- Materials watched with an equal source and an equal layout share one entry, compiled once for all of them.
- `watch` loads the source, for a source not watched yet, to learn which files it reads, and generates no code. It succeeds
  even when the source does not load; the first check at which the source has a live material then returns that failure as
  the source's entry, and does not also reload it.
- For a source not reloaded yet, what a material draws is left as it was built until a file changes: `watch` does not compare
  the source with the build.
- A source's files are every path its last load or compile asked for, whether or not the file exists, with the sources of
  the material and of `forward.slang`. After one that failed, they also keep the files from before it, with their
  times at the check that led to it. So creating a missing import, or mending a broken one, is a change.
- `update` makes a check when 250 ms or more have passed since the last one, by `now`, and the first `update` always makes
  one. Between checks it reads no file and, in an optimised build, allocates nothing.
- A check reads each file's modification time, a file that is not there having none. A file whose time differs from what it
  was just before the file was last read for that source is opened, and one that cannot be opened has none, so a file that
  becomes unreadable with its time unchanged counts as unchanged. A file has changed when its
  time differs from what it was just before the file was last read for that source, and has settled when its time is the same
  as at the check before. A source is reloaded when at least one of its files has changed and every one that has changed has
  settled, so nothing is compiled while a file is still being written. The check before the first is the source's `watch`.
- Watching a material with a source that `update` has already reloaded successfully makes the source due at the next check,
  with no file changed, so that the material catches up with the others. Every changed file must still have settled. All the
  source's materials are then replaced again, and a failure is reported as any other. A source has been reloaded
  successfully once a reload of it has replaced at least one material's shader, even if another's failed, and stays so. A
  handle watched again with such a source makes it due too.
- A failed source is not tried again until one of its files changes again, or a material watched with it makes it due as
  above.
- A check first forgets each material the store says it does not contain (`contains`). A source is remembered for the
  reloader's life, with its files and their times, but one with no material left is neither checked nor compiled until a
  material is watched with it again.
- A reload compiles the source, then calls `replaceShader` for each of its materials. When one fails it keeps its
  old pipelines, the rest are still tried, and the entry holds the first error. When the compile fails or its layout is
  refused, no material is touched.
- A returned error's message begins `update: <the material's path>: `.

**Acceptance (against `FakeDevice`, on copies of test materials in a folder of the test's own, times passed as `now` and
files' modification times set by the test):**
- With an unedited source, `update` at 0, 250 and 500 ms returns nothing and creates nothing on the device.
- After an edit to a material's colour just after `update` at 0 ms, `update` at 100 ms and at 250 ms returns nothing, and at
  500 ms one entry with that path and no error. `find` then gives a new pipeline and the group it gave before. `update` at
  750 ms returns nothing.
- A file whose time changes again between the checks at 250 and 500 ms is not reloaded at 500 ms, and is at 750 ms.
- With a material and its helper both changed before 250 ms, and the helper's time changed again between 250 and 500 ms, 500 ms
  returns nothing and 750 ms one entry.
- An edit to a helper that the material's helper imports reloads the material, and so does one to a game's shading model
  given by path, and one to a helper of that model.
- An edit that does not compile gives one entry whose `InvalidArgument` holds the material's path and Slang's message with
  the line, `find` gives the old pipeline, and later checks return nothing. Mending it reloads.
- An edit that imports a helper that does not exist gives one failed entry; creating that helper, with nothing else touched,
  reloads. So does mending a new helper that did not compile.
- Two materials created from one source are both replaced by one entry; with a second source watched and unedited, its
  material keeps its pipeline.
- With one of the two destroyed the other is still reloaded; with both destroyed an edit returns nothing. A new
  material then watched with that source is reloaded, once the edit has settled.
- A material created from the build's SPIR-V and watched after its source was reloaded is reloaded by the next check, with no
  file touched, and the check after that returns nothing. One watched before any reload waits for an edit.
- With the store's pipeline creation failing, the entry holds the device's error and `find` gives the old pipeline. With it
  failing for the first of two materials of one source alone, the entry holds that error, `find` gives the first its old
  pipeline and the second a new one.
- In an optimised build, an `update` between checks, with materials watched, allocates nothing.
- A source that does not load when it is watched makes the first `update` return its failure, once.
- `watch` with a null handle, and with an empty source, returns `InvalidArgument` naming `material` and `source`.

**Acceptance (a `gpu` test that reads the image back):** an `Unlit` material that draws its block's colour, edited to draw
half of it and reloaded, draws half the colour within 2 of 255, with no `Warning` or `Error` message.

### MaterialCompiler  (ngen_material_reload/source/material_compiler.h)

Compiles one material from its Slang source to the SPIR-V a material is created from, says which files that read, and
refuses a layout other than the expected one. Internal to the library, and the only code in it that uses Slang.

**Interface:**
- `class MaterialCompiler`, move-only, with `static std::expected<MaterialCompiler, ngen::Error> create()`, which makes the
  global session.
- `struct SourceFile { std::filesystem::path path; std::optional<std::filesystem::file_time_type> time; }`: a file asked
  for, and its modification time read just before the file was; empty for a file that could not be read.
- `struct Compilation { std::expected<std::vector<std::byte>, ngen::Error> spirv; std::vector<SourceFile> files; }`, and
  `Compilation compile(const MaterialSource &, const MaterialLayout &expected)`.
- `struct Loading { std::expected<void, ngen::Error> result; std::vector<SourceFile> files; }`, and
  `Loading load(const MaterialSource &)`: loads the modules `compile` would, and goes no further.
- `std::optional<std::filesystem::file_time_type> modificationTime(const std::filesystem::path &)`: when a file was last
  written; empty when there is no file of that path.

**Requirements:**
- The program is what `ngen_compile_material` links: `forward.slang` and the material, with entry points `vertexMain` and
  `fragmentMain`, to SPIR-V 1.3 with the entry points under their own names. The shading model is the one the material
  imports. Matrices are column-major unless a source says otherwise, as `slangc` has them, which is set on the session because
  Slang's API takes them as row-major by default. The import path is ngen's material folder, its lighting folder, the material's folder and, when the source gives
  a model, the model's folder.
- The material is loaded under the module name `<material>`, which is not an identifier and no Windows file can have,
  because Slang refuses a second module of one name and a material may be called `mesh.slang`, as one of ngen's modules is.
- Slang reads files only through the compiler's own file system, which records each path asked for once, and answers that a
  `.slang-module` does not exist, because Slang would use one without checking that it is current. Such a path is not
  recorded. An empty file is given to Slang as one newline.
- The linked program's layout is read before its code is generated, and is refused unless it equals `expected`:
  - Its global parameters, other than ngen's own, are at most one `ParameterBlock`, at set 2. ngen's own are recognised
    by name, kind and place together, as the [Material build](renderer/material_build/material_build.md) spec's reflection
    check does: `frame` (set 0, binding 0), `lightPool` (set 0, binding 1), `camera` (set 1, binding 0), the push constants
    `meshConstants`, and the specialization constants `alphaTest`, `alphaCutoff` and `alphaFades` (ids 0, 1 and 2).
  - The block's value size, and its fields' names, order, offsets, sizes, bindings, kinds, counts and dimensions, are
    `expected`'s. A field is read as that check reads it: one that holds nothing is left out, and a block of something other
    than a struct is one field, named as the block is. Names count because two fields of one type can trade places with every
    offset unchanged.
- Errors are `InvalidArgument`, except `Internal` when Slang fails without a diagnostic:
  - For a material's source or `forward.slang` that cannot be read, the message is `cannot read '<path>'`.
  - For a source that does not load, link or generate code, the message is Slang's diagnostics.
  - For a changed layout, it is `the parameter layout changed: '<name>' <problem>; build the game again to use it`, for the
    first difference: `is new`, `is gone`, `has moved or changed type`, or `is outside the ParameterBlock at set 2`. A
    parameter outside the block is looked for first, then new names, then gone ones, then moved or changed fields, because
    a field added or removed moves the others; a renamed field reads as `is new`. `is gone` is for a removed field that
    nothing uses, and removing one the shader still uses gives Slang's diagnostics. When only the size of the block's
    values differs, `<name>` is the block's own, with `has moved or changed type`.
- A failed or refused compile gives the files it asked for, as a good one does.

**Acceptance:**
- For a test material of each of `Unlit`, `Standard` and a game's model given by path, unedited, `compile` with its header's
  `kLayout` gives SPIR-V that is valid for Vulkan 1.1 (`spirv-val`) and has both entry points.
- So it does for the test material with a field of every readable resource, for one with resources and no values, for one
  with a field that holds nothing, for one whose block is a texture and for one with no block.
- For a material whose block holds an unqualified `float3x4` and then a `float4`, `compile` with its header's `kLayout`
  succeeds: the `float4` is at offset 64, as the build places it.
- A copy of a `Standard` material named `mesh.slang` compiles.
- With a stale `.slang-module` beside a helper, the helper's source is what is compiled.
- Each of these edits is refused, the message naming the field and the problem: a `float4` added; one removed that nothing
  uses; two of one type traded; a `Texture2D` made a `Texture3D`; an array of 2 made one of 3; a resource declared outside the block, at set 0
  binding 0 included.
- A material's files include its own source, `forward.slang`, `lighting.slang`, its model, its helper and its helper's
  helper, and no `.slang-module`.

## Pending changes

### Build record with project paths  (in [Material build](renderer/material_build/material_build.md))

### One-call material reload  [ready]

**Blocked by:** [Material build](renderer/material_build/material_build.md) › `Build record with project paths`, [Material store](renderer/material_store/material_store.md), [Renderer](renderer/renderer.md), [RHI](rhi/rhi.md)
**Milestone:** [Simple material reload](../README.md)

**Brief:** A game that links the reload library makes one call, `enableMaterialReload`, and its materials reload. Each
material's description names its build, the store remembers it, the reloader finds the materials there, and the renderer
calls the reloader before each frame. Linking the library defines `NGEN_MATERIAL_RELOAD`, and `ngen_use_material_reload`
links it in every configuration but the release ones.

**Changes:**
- **Replace** (Scope › In): "The library `ngen_material_reload`, its build option and the copying of Slang's libraries
  beside a program." becomes: "The library `ngen_material_reload`, its build option, linking it to a program and copying
  Slang's libraries beside it."
- **Add** (Constraints and key decisions): "A target that links the library is compiled with `NGEN_MATERIAL_RELOAD`
  defined, in the configurations that link it, so a game puts its reloading code under `#if defined(NGEN_MATERIAL_RELOAD)`
  and sets no definition of its own."
- **Add** (Constraints and key decisions): "`ngen_use_material_reload(<target>)`, in `cmake/material_reload.cmake`,
  available to every project that adds ngen with `add_subdirectory`, links the library to `<target>`, privately, in every
  configuration but `Release` and `MinSizeRel`, and in those configurations copies Slang's libraries beside it as
  `ngen_copy_slang_runtime` does, when it is an executable, a shared library or a module. With the option off it does
  nothing, so a project calls it with no condition. A game that wants reloading in a release configuration links
  `ngen::material_reload` itself and calls `ngen_copy_slang_runtime`."
- **Add** (Modules and interfaces › MaterialReloader › Interface): "`std::expected<void, ngen::Error>
  enableMaterialReload(Renderer &, rhi::MessageSink sink = {})`: makes a reloader and gives it to the renderer as its frame
  hook, so that every `render` first calls its `update` with the renderer's materials. The renderer owns it. An empty sink
  is `makeDefaultMessageSink()`. Each entry `update` returns goes to the sink: a failure as an `Error` holding its message,
  and a success as an `Info`, `reloaded <the material's path>`. It returns `create`'s error, leaving the renderer's hook as
  it was. Calling it again replaces the reloader."
- **Add** (MaterialReloader › Requirements): "A check, once it has forgotten the materials the store does not contain,
  watches each entry of the store's `builtMaterials()` whose handle is not watched yet, with its `build`, as `watch` does;
  one watched already keeps what it was watched with. So a material made with a `build` needs no `watch`, whenever it is
  made, and its source is reloaded until the last material sharing its shader is destroyed. When the handle that stood for
  a shader is destroyed, the one that takes its place is newly watched, so a source already reloaded is compiled once more."
- **Add** (MaterialReloader › Requirements): "`watch` is for a material whose shader has no `build` in the store. Watching
  one that has is the caller's mistake, which the header says and nothing checks."
- **Add** (MaterialReloader › Requirements): "A material found through the store is watched from the check that finds it,
  the first one due after it is made. An edit saved before that check counts as part of what was built, as one before
  `watch` does, and shows with the next edit."
- **Add** (MaterialReloader › Acceptance): "With no `watch` call, a material created with a `build` is reloaded by an edit;
  so is one created after the first `update`, and an instance whose base is destroyed after it. One created without a
  `build` is not. An edit made after a material is created and before the check that finds it reloads nothing; the next one
  reloads it."
- **Add** (MaterialReloader › Acceptance): "After `enableMaterialReload` on a renderer on a `FakeDevice`, frames rendered
  after an edit has settled draw the material's mesh item with a new pipeline, and the sink has one `Info`,
  `reloaded <path>`. An edit that does not compile sends one `Error` holding the path and Slang's message, and `render`
  still returns `Presented`."
- **Add** (MaterialReloader › Acceptance): "In an optimised build, with `enableMaterialReload` called and a material found
  by a check, a `render` between checks that would allocate nothing without the reloader allocates nothing with it."
- **Add** (MaterialReloader › Acceptance, build): "A project that adds ngen, whose program calls `ngen_use_material_reload`
  and nothing else for reloading, has `NGEN_MATERIAL_RELOAD` defined in `Debug` and, on Windows, Slang's three libraries
  beside it; in `Release` it has neither and does not link the library. `RelWithDebInfo` is as `Debug` and `MinSizeRel` as
  `Release`, all four from one configure where the generator has several configurations, each with an output folder of its
  own. Where `NGEN_MATERIAL_RELOAD` is defined the program calls `enableMaterialReload`, and it links. So does a program
  whose call is in a static library, both targets being given to `ngen_use_material_reload`. With the option off the
  project configures and builds without the definition."
- **Add** (Material store › MaterialStore › Interface): "`MaterialDescription` has `MaterialBuild build`, after `spirv`:
  `kBuild` of the material's layout header, or empty for a material whose build is not known. What it views outlives the
  last material sharing the shader, instances included, as the header's constants do. `create` does not check it, and drawing does not use it."
- **Add** (Material store › MaterialStore › Interface): "`struct BuiltMaterial { MaterialHandle material; MaterialBuild
  build; }` and `std::vector<BuiltMaterial> builtMaterials() const`: for each shader whose material was created with a
  `build`, in the order created, that build and one live material that uses the shader: the base while it lives, then the
  oldest instance left. Empty on a moved-from store."
- **Add** (Material store › MaterialStore › Acceptance): "With a base with a `build` and two instances, and a material
  without one, `builtMaterials()` has one entry, naming the base; with the base destroyed it names the first instance, and
  with all three destroyed it is empty. It is as it was after `replaceShader`."
- **Add** (Renderer › Renderer › Interface): "`class FrameHook`, in `ngen/renderer/frame_hook.h`, an interface with
  `virtual void beforeFrame(MaterialStore &) = 0`, and `void Renderer::setFrameHook(std::unique_ptr<FrameHook>)`: the one
  hook `render` calls, replacing the one before it; null, as at first, is none. The renderer owns it and destroys it before
  its materials, those of a renderer that is assigned to included."
- **Add** (Renderer › Renderer › Requirements): "`render` first calls the hook's `beforeFrame` with the renderer's
  materials, before it checks anything, so a shader the hook replaces is the one the frame draws with. It is called once by
  every `render`, whatever that returns. The hook does not call the renderer."
- **Replace** (Renderer › Renderer › Requirements): "`render` runs, in order: the budget's checks," becomes: "`render` runs,
  in order: the frame hook, the budget's checks,".
- **Add** (Renderer › Renderer › Acceptance): "A hook that replaces a material's shader has the frame of that `render` draw
  with the new pipeline. It is called once for a presented frame, a skipped one and one refused for its budget, and not
  after `setFrameHook` with null. After the renderer is moved, the moved-to one calls it.
  A renderer with a hook and a live material, when another is move-assigned to it, destroys its hook while that material is
  still live, and then calls the other's hook."
- **Add** (Renderer › Constraints and key decisions, after "So a `render` allocates nothing on the heap in the renderer"):
  "What the frame hook allocates is the hook's."

**Read first:** `ngen_material_reload/include/ngen/renderer/material_reloader.h`,
`ngen_material_reload/source/material_reloader.cpp`, `ngen_renderer/source/material.cpp`,
`ngen_renderer/source/renderer.cpp`, `cmake/material_reload.cmake`, `example/support/material_reload.cpp` (the reporting
this takes over), `readme.md`

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| ngen_renderer/include/ngen/renderer/frame_hook.h `FrameHook` | create | code |
| ngen_renderer/include/ngen/renderer/renderer.h, ngen_renderer/source/renderer.cpp | modify | code |
| ngen_renderer/include/ngen/renderer/material.h, ngen_renderer/source/material.cpp | modify | code |
| ngen_material_reload/include/ngen/renderer/material_reloader.h, ngen_material_reload/source/material_reloader.cpp | modify | code |
| ngen_material_reload/CMakeLists.txt, cmake/material_reload.cmake `ngen_use_material_reload` | modify | code |
| ngen_material_reload/tests/, ngen_renderer/tests/ | modify | code |
| readme.md, ngen_material_reload/readme.md | modify | code |

**Fixed:** the public names above. `MaterialReloader`'s `create`, `watch` and `update` keep their signatures. `frame_hook.h`
opens with `// Spec: renderer. Behaviour changes go through it.` The readmes show the short use alone: the CMake call,
`description.build`, and `enableMaterialReload` under `#if defined(NGEN_MATERIAL_RELOAD)`; paths in them are relative.
**Free:** how the store finds a shader's oldest material, and the hook class inside the library.
**Guardrails:**
- `ngen_renderer` names neither Slang nor the reload library: it knows only `FrameHook`.
- `render` with no hook allocates what it did before: nothing, but for an error and a sprite pair's new group. A reloader
  adds nothing to that between two checks in an optimised build: `builtMaterials()` is called only when a check is due.
- With a multi-configuration generator one configure serves every configuration, so the link, the definition and the copy
  are each conditional on the configuration built, not on `CMAKE_BUILD_TYPE`.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion in Changes is covered by a test · tests and build pass,
  existing ones each checking what it checked, `example_allocation_tests` included
- *Human check:* read *Reloading materials while a game runs* in `readme.md` and judge whether adding it to a game looks
  simple

**Delegation:** deep implementer, full review. Public interfaces of three libraries, and ownership between them.
