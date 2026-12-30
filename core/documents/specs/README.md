# ngen_core

> - **Template:** v1
> - **Area:** the shared types every ngen module builds on
> - **Design:** none · **Technical:** none

ngen_core is the small library every ngen module shares, in the module `core/`.

## Specs

- [Core](core.md): `ngen::Error`, `Handle<Tag>` and `HandlePool`.

## Not yet planned

- `HandlePool` clear or iteration (change to `core`): let a pool be cleared or iterated, so a backend can free its live resources without resetting the pool.
- One `invalid` helper (change to `core`): the eight identical `invalid(std::string)` helpers in `ngen_rhi`, `ngen_renderer` and `ngen_rhi_vulkan` become one function beside `makeError`; decided keep by the answerer for Render to texture item 4.F1.
- Exact default message in the error test (change to `core`): `core/tests/error_tests.cpp` checks that an empty message becomes "unspecified <Code> error", not only that it isn't empty; from Core in the repository item F1.
