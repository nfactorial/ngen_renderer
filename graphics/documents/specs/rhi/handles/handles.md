# RHI handles — Spec

> - **Template:** v1 · **ID:** rhi-handles
> - **Status:** built
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [RHI](../README.md) · Design: [renderer](../../../design/renderer.md) · Technical: [renderer](../../../technical/renderer.md) · Inputs: none

## Goal

Handles are small, freely copied values that name a GPU resource. A handle pool issues them and
tells a live handle from a stale one. A retiring pool does the same, and it also keeps destroyed
values until the frames that may use them have finished.

## Scope

**In:**
- `Handle<Tag>` and the RHI's handle types.
- `HandlePool` and `RetiringPool`.

**Out (non-goals):**
- Clearing or iterating a `HandlePool`.
- Deciding when a frame has finished: the pool is told.

## Constraints and key decisions

- Both headers are in `ngen_rhi`, under namespace `ngen::rhi`, included as `<ngen/rhi/…>`.
- A pool holds no global or static state.

## Modules and interfaces

### Handles  (graphics/rhi/include/ngen/rhi/handle.h, retiring_pool.h)

Handles naming resources, the pool that issues and checks them, and the pool that also keeps
destroyed values until they are finished with.

**Interface:**
- `template <typename Tag> struct Handle { uint32_t index; uint32_t generation; }`, comparable
  with `==`; `bool isNull() const`. A default-constructed handle is null.
- `using BufferHandle = Handle<struct BufferTag>`, `ShaderHandle`, `PipelineHandle`,
  `TextureHandle`, `SamplerHandle` and `BindGroupHandle` likewise.
- `template <typename Tag, typename T> class HandlePool`:
  - `Handle<Tag> insert(T value)`
  - `T *get(Handle<Tag>)` and `const T *get(Handle<Tag>) const`: the value, or `nullptr` for a
    null, stale or out-of-range handle.
  - `std::optional<T> remove(Handle<Tag>)`: removes and returns the value; empty for a handle
    `get` would reject.
  - `size_t size() const`: live values.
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
- The null handle is `{0, 0}`; issued handles have a generation of 1 or more.
- Removing a value increments its slot's generation; a later `insert` may reuse the slot, and
  the earlier handle stays stale until the slot's generation, which wraps past 0 to 1, comes round to its own.
- A retired value is destroyed only by `freeFinished`, `clear` or the pool's destructor; its
  handle is stale from `retire` on.

**Acceptance:**
- Insert A then B, remove A, insert C: C reuses A's index with a higher generation; `get` on A's
  handle returns `nullptr`; `get` on C returns C; `size()` is 2.
- `remove` called twice on one handle returns the value the first time and empty the second.
- Insert A and B in a `RetiringPool`, retire A at 1 and B at 2: `live()` is 0, `retired()` 2;
  `freeFinished(1)` leaves `retired()` 1; `freeFinished(2)` leaves 0.

## Pending changes

### Core in the repository  (in [Build](../../../../../documents/specs/build.md))
