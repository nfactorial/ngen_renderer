# ngen_core

> - **Template:** v1
> - **Area:** the shared types every ngen module builds on

ngen_core is the small library the ngen modules (renderer, audio) share. Other modules fetch it with
CMake's `FetchContent`, pinned to a tag.

## Specs

- [Core](core.md): `ngen::Error`, `Handle<Tag>` and `HandlePool`, and how other modules consume the library.

## Not yet planned

- Renderer moves to ngen_core (change to `core`, done in the renderer): the renderer fetches ngen_core
  and drops its own `error.h` and `HandlePool`, keeping `ngen::rhi` names as aliases where it wants them.
