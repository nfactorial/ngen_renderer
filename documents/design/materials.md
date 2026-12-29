# ngen materials

Part of the [renderer design](renderer.md). Technical choices: [../technical/renderer.md](../technical/renderer.md)

## What it is

A material says how a surface looks. It is a small Slang function that, for a point on an
object, fills in the inputs of a **shading model**: albedo, normal, roughness and the like. The
shading model turns those inputs into light. Materials describe surfaces; they never do the
lighting themselves.

The material system lives in `ngen_renderer`, above the RHI. It never sees a Vulkan type. It
takes in-memory data only: compiled SPIR-V and a C++ description. Reading material files, if a
game wants a text format, belongs to `ngen_assets`.

The renderer's built-in shading models are a starting set, good enough to test with and to build
small games on. They are not the limit: the system is shaped so a game can add shading models of
its own.

## What it is not

- **Not a lighting system.** Lighting lives in shading models, and the renderer's own lighting is
  basic.
- **Not a file format.** The renderer parses no material files.
- **Not a node graph.** Materials are Slang code. A graph editor, if one comes, generates that code.
- **Not, for now:**
  - materials that move vertices
  - decal, post-process or UI materials
  - per-object parameter overrides
  - bindless textures as the default

  Each is a later addition, named at the end.

## The pieces

**Shading model.** A Slang module that owns lighting for a family of surfaces.

- It declares its **surface**: the struct of inputs it takes, as an associated type, so each model
  has its own inputs and the compiler checks every material against them.
- It declares the interface its materials implement.
- It has a small integer **ID**, which a deferred G-buffer can store.
- It says whether it can be **deferred** or is **forward-only**. A model whose surface cannot fit
  the G-buffer, or that does custom lighting, is forward-only.
- ngen ships **Unlit** (ID 0) and **Standard** (ID 1). A game adds a model by writing a module of
  the same shape.

**Material.** A Slang module, written for one shading model, that fills that model's surface.

- It declares its parameters, values and resources alike, as one `ParameterBlock` at
  descriptor set 2.
- It may import helper modules of its own.

**Pass shaders.** ngen's shaders for each pass a material can take part in: forward-lit, depth,
shadow, and later the G-buffer pass. A material and its shading model are linked into each pass
shader at build time, so one surface function serves every pass.

**Material description.** The C++ value a game hands the renderer to make a material: the
compiled SPIR-V, the parameter values and resources, and the state below.

**Material instance.** A material with its own parameter values and resources. It shares its base
material's shaders and pipelines, which live until the base and every instance are destroyed, in
any order.

## What a material declares

The description states everything that decides a material's pipelines, so they can all be made
when it is created:

- **Domain:** surface. It is the only domain for now, and it is a field so that others can be
  added beside it.
- **Blend mode:**
  - **opaque**
  - **masked:** alpha-tested against a cutoff that defaults to 0.5, with alpha-to-coverage as an
    explicit switch, off by default
  - **premultiplied transparent:** alpha fades the diffuse, not the specular; the shading model
    does the fading, so a material outputs plain colours
  - **additive**
  - **multiply**

  Masked is a mode of its own because discarding pixels costs early depth rejection, so opaque
  materials must not pay for it.
- **Cull mode and front face**, so a material can be two-sided.
- **Depth test and write.**
- **Shadows:** whether it casts and receives them.
- **Passes** it takes part in.
- **Vertex permutations** it is used with: static, and later skinned or morphed. Skinning and
  morphing are engine vertex code, never material code; a material only opts in to them.

## Parameters and binding

Descriptor sets follow update frequency. The engine owns sets 0 (frame: rotation, lights) and 1
(pass: camera). The material owns set 2.

- **Set 2 is the material's ParameterBlock.**
  - Plain values sit in a uniform block at binding 0, and resources follow in declaration order.
  - The block may hold any kind of resource a shader reads: textures of any dimension, texture
    arrays, samplers, storage buffers, texel buffers, and fixed-size arrays of these. The engine
    cannot foresee every binding a game will find useful, so it doesn't restrict them further.
  - For now a material only reads its resources. Storage images and buffers that materials write
    come later, with the barriers their writes need.
  - Unbounded arrays need descriptor indexing, and come with the bindless path.
- **No resources outside the block.** A resource declared outside it is unchecked and can land in
  an engine set. The build reads the material's reflection and fails if any material resource is
  not in set 2.
- **The C++ side can write every kind the block can hold.** A game describes its parameters as a
  C++ struct and its resources as a list. A build test checks the struct's offsets, and each
  resource's binding, against the material's reflection, so a field added in Slang but not in
  C++ fails the build instead of shifting every binding after it. A build step that generates the
  C++ struct from reflection may be offered as well.
- **Parameter storage:** each material's uniform block is carved, at a fixed offset, from a few
  large buffers, aligned as the device requires. Each material's set is written once, when it is
  created.
- **Textures and samplers:** a sampler is a resource of its own, and textures may share one. A
  material has at most 16 samplers per stage, less what the engine binds, because that is the
  guaranteed minimum on Apple devices and the Android baseline.
- **Per-mesh data:** the world transform and the mesh's light set are 112 bytes of push
  constants. That size is frozen, and shaders reach the data through one accessor, so its storage
  can move to uniform blocks if measurement on Android devices favours them.

## Variants and pipelines

A material is compiled once for each combination of pass and vertex permutation it declares.

- **Specialization constants:** a small, fixed set of ngen's own switches are specialization
  constants: how a blend mode uses alpha, and later global features (fog, say). The same SPIR-V
  serves them all.
- **No preprocessor switches.** Materials have no preprocessor keywords.
- **Pipelines at creation:** every pipeline a material needs is made when the material is created,
  never when it is first drawn.
- **Diagnostic:** a pipeline that does have to be made at draw time is reported as a diagnostic.
- **Pipeline cache:** ngen gives the game the device's pipeline cache as bytes to save, and starts
  from them on the next run.
- **Shared depth pipeline:** opaque materials that don't need their own depth shader share the
  engine's.

## Building materials

Materials are compiled ahead of time, by CMake through `slangc`.

- **Helper modules:** a material and its shading model may import helper modules. The build finds
  them by import, compiles them, and rebuilds the material whenever any module it imports,
  directly or indirectly, changes.
- **Shared modules:** ngen's own modules are compiled once and shared by every material.
- **Hot reload (desktop development builds):** a library beside the renderer watches the files each
  material is compiled from, and recompiles the material in process when one is saved. The frame
  waits for it.
  - **What a game does:** link the library, name each material's build in its description, and make one call. The
    renderer then runs the reloader before each frame, and the reloader finds the materials itself, those made later
    included.
  - **What is watched:** the material, its helpers, its shading model and ngen's own modules.
  - **When it fails, or changes the layout:** an edit that does not compile, or that
    changes the parameter layout, is rejected with an error, and the old pipelines stay in use.
    When the device refuses one of several materials made from the source, that one keeps its old
    pipelines and the others are replaced.
  - **What is not caught:** an edit that keeps the layout but changes an element type, or ngen's
    own shader interfaces. The build does not catch these either.
  - **When it succeeds:** the new ones replace them behind the same handle. The old ones are freed
    once no frame in flight uses them.
- **Shipping builds** contain only compiled SPIR-V, never the compiler: the reload library
  is linked in every configuration but the release ones, unless the game asks for it there. A material names its
  sources relative to the project, so a shipped game holds no path of the machine it was built on from them.

## The Standard model

Standard is a metallic-roughness model compatible with glTF 2.0, so glTF assets map onto it
directly.

- **Dielectric reflectance:** it is set by an index of refraction and a specular weight and
  colour, with defaults that give glTF's 4%.
- **Emission:** emissive colour has a strength.
- **UV sets:** one or two. A material is made for meshes with one or with two, and a mesh keeps all
  its vertex data in one buffer, so a mesh with one set never carries a second.
- **Precision:** its BRDF is written to be safe at 16-bit precision (roughness clamped at 0.089,
  values saturating before 65504), with positions and UVs kept at full precision. It is compiled
  at 32-bit for now. Mobile GPUs run 16-bit fragment work markedly faster, and the clamps are
  cheap to write once and costly to retrofit.
- **Other material standards:** importers for them can map onto it later, accepting what doesn't
  fit.

## Deferred lighting, later

Deferred is an additional path; forward stays, and transparent materials always use it.

- **Which materials:** only materials whose shading model can be deferred take the G-buffer pass.
- **Shading model ID:** stored in four stencil bits, so the lighting pass selects each model by
  stencil test without spending G-buffer payload.
- **On tile-based GPUs:** the G-buffer stays in tile memory through a render pass with subpasses,
  and fits about 128 bits per pixel: a light target and three attachments.
- **On Apple devices:** how deferred runs there is decided when deferred is designed, because
  MoltenVK cannot yet keep a G-buffer in tile memory.

## Platform floor

Everything here works on Vulkan 1.1 within the **Android Vulkan Profile 2022**, and on MoltenVK.

- **Within that floor:**
  - four descriptor sets
  - 128 bytes of push constants
  - 16 samplers per stage
  - 64 KB uniform ranges
- **Above it:** features beyond the floor, such as descriptor indexing, pipeline libraries and
  16-bit shader types, are optional accelerators, each with a floor path behind it.

## Later

- **Ambient occlusion:** Standard takes an occlusion value, which a material can read from a
  texture as glTF does, and it darkens ambient light only.
- **Fade blend mode:** alpha attenuates specular too.
- **Transparent depth and shadows:** a depth strategy for transparent self-overlap, and
  transparent shadows.
- **Per-object parameters:** a small block of values a draw can override without a new material.
- **Vertex deformation:** materials that move vertices, which needs their code in depth and shadow
  passes, previous-frame positions and wider bounds.
- **More domains:** decal and post-process materials, each its own contract.
- **Bindless:** an optional bindless texture path where descriptor indexing exists, with unbounded
  arrays in a material's block.
- **Shader writes:** storage images and read-write buffers in a material's block.
- **Per-mesh data:** where per-mesh data lives on Android, decided by measurement on Mali and
  Adreno devices.
- **Standards:** an importer from other material standards onto Standard.
