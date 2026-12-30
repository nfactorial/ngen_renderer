# ngen

> - **Template:** v1
> - **Area:** the ngen package: core types, platform layer, audio, RHI, Vulkan backend and renderer
> - **Design:** [renderer](../../graphics/documents/design/renderer.md) · **Technical:** [renderer](../../graphics/documents/technical/renderer.md)

ngen is rendering and audio infrastructure for smaller games, layered as core, platform, RHI (with its Vulkan
backend) and renderer, with audio on core alone. Each module's specs and later work are in its own `documents/specs/`; this index links to them, and holds
the milestones and later work that belong to no one module.

## Specs

- [Build](build.md): how ngen's modules are configured, one alone or all together: the module folders, options, presets and package fetching.
- [Core](../../core/documents/specs/README.md): the error value and the handle types every module shares.
- [Platform](../../platform/documents/specs/platform.md): the window interface (native handles, pixel size, resize and suspend events) and its SDL3 implementation.
- [Audio](../../audio/documents/specs/README.md): the output device, mixer, sound banks and streaming.
- [Graphics](../../graphics/documents/specs/README.md): the RHI, its Vulkan backend, the renderer, material reload, the tone mapper and the examples.

## Not yet planned

### Milestone: One ngen repository

Check: from `audio/`, configure, build and test with the commands in `audio/CLAUDE.md`, and see no Vulkan or SDL in the output; do the same from `graphics/` and run `example_mesh`; then do the same from the root for the whole engine. Repeat all three on the Mac.

### Later

- `ngen_scene` (new spec): scene management built on the renderer.
- `ngen_assets` (new spec): asset management.
- Light assignment (new spec, or part of `ngen_scene`): chooses each mesh's light set from the scene's lights.
- Material standards importer (part of `ngen_assets`): other material standards mapped onto Standard, accepting what doesn't fit.
- macOS line in the root readme (concerns no spec): `readme.md` says macOS support has not been tested yet, while `CLAUDE.md` says it has been verified on a Mac; decided keep by the answerer for Material hot reload item 3.F2.
