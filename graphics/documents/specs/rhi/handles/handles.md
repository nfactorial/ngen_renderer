# RHI handles — Spec

> - **Template:** v1 · **ID:** rhi-handles
> - **Status:** built
> - **Blocked by:** [Core](../../../../../core/documents/specs/core.md)
> - **Background (not needed to build):** Feature: [RHI](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

The RHI's handles name its GPU resources, one handle type for each kind. A retiring pool issues
them and tells a live handle from a stale one, as core's handle pool does, and it also keeps
destroyed values until the frames that may use them have finished.

## Scope

**In:**
- The RHI's handle types.
- `RetiringPool`.

**Out (non-goals):**
- `Handle<Tag>` and `HandlePool`, which are [core's](../../../../../core/documents/specs/core.md).
- Deciding when a frame has finished: the pool is told.

## Constraints and key decisions

- Both headers are in `ngen_rhi`, under namespace `ngen::rhi`, included as `<ngen/rhi/…>`.
- A pool holds no global or static state.

## Modules and interfaces

### Handles  (graphics/rhi/include/ngen/rhi/handle.h, retiring_pool.h)

Handles naming the RHI's resources, and the pool that issues and checks them and keeps destroyed
values until they are finished with.

**Interface:**
- `Handle` and `HandlePool` are core's, named in `ngen::rhi` too by using-declarations in
  `<ngen/rhi/handle.h>`.
- `using BufferHandle = Handle<struct BufferTag>`, `ShaderHandle`, `PipelineHandle`,
  `TextureHandle`, `SamplerHandle` and `BindGroupHandle` likewise.
- `template <typename Tag, typename T> class RetiringPool`:
  - `Handle<Tag> insert(T)`, `T *get(Handle<Tag>)` and `const T *get(Handle<Tag>) const`, as
    `HandlePool`'s.
  - `void retire(Handle<Tag>, uint64_t framesBegun)`: removes the value from the pool and
    keeps it, marked with `framesBegun`; a handle `get` would reject is ignored.
  - `void freeFinished(uint64_t finishedThrough)`: destroys every kept value marked at or
    below `finishedThrough`.
  - `size_t live() const`: values in the pool; `size_t retired() const`: values kept.
  - `void clear()`: destroys the kept values, then the pool's, and leaves the pool as new, so
    handles issued before it are not detected as stale; it is for destruction.

**Requirements:**
- A retired value is destroyed only by `freeFinished`, `clear` or the pool's destructor; its
  handle is stale from `retire` on.

**Acceptance:**
- Insert A and B in a `RetiringPool`, retire A at 1 and B at 2: `live()` is 0, `retired()` 2;
  `freeFinished(1)` leaves `retired()` 1; `freeFinished(2)` leaves 0.

## Pending changes

None.
