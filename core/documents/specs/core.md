# Core — Spec

> - **Template:** v1 · **ID:** core
> - **Status:** built
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [ngen_core](README.md) · Inputs: none

## Goal

ngen_core gives every ngen module the same error value and the same handle types, so a module
reports failures and names its resources the way the others do, without depending on another
module.

## Scope

**In:**
- `ngen::Error`, `ngen::ErrorCode` and `ngen::makeError`.
- `ngen::Handle<Tag>` and `ngen::HandlePool<Tag, T>`.

**Out (non-goals):**
- Module-specific handle types (`BufferHandle`, a sound handle): each module declares its own.
- Keeping a removed value until something has finished with it.
- Clearing or iterating a `HandlePool`.

## Constraints and key decisions

- ngen_core depends on no third-party library; GoogleTest is fetched only for its own tests.
- Every public type is in namespace `ngen`. Headers live under `core/include/ngen/` and are included
  as `<ngen/error.h>` and `<ngen/handle.h>`.
- `ErrorCode` is one enum shared by every module, so an error can pass between modules unchanged.
  A new code is a change to this spec.
- The CMake target is `ngen_core`, with the alias `ngen::core`. It requires C++23 of whatever links it.
- Its tests (`ngen_core_tests`) are built when `NGEN_BUILD_TESTS` applies to it.
- A pool holds no global or static state.

## Modules and interfaces

### Error  (core/include/ngen/error.h)

The value every ngen operation returns on failure: what kind of failure, and a message saying
what failed and why.

**Interface:**
- `enum class ngen::ErrorCode { InvalidArgument, Unsupported, OutOfMemory, NotFound, SurfaceLost, DeviceLost, Internal }`
- `struct ngen::Error { ErrorCode code; std::string message; }`
- `ngen::Error ngen::makeError(ErrorCode, std::string message)`

**Requirements:**
- `message` is never empty: `makeError` with an empty message gives "unspecified <Code> error".

**Acceptance:**
- `makeError(NotFound, "no such thing")` keeps the code and the message.
- `makeError(Internal, "")` gives a non-empty message.

### Handles  (core/include/ngen/handle.h)

Small, freely copied values that name a resource, and the pool that issues them and tells a live
handle from a stale one.

**Interface:**
- `template <typename Tag> struct Handle { uint32_t index; uint32_t generation; }`, comparable
  with `==`; `bool isNull() const`. A default-constructed handle is null.
- `uint32_t nextGeneration(uint32_t generation)`: the generation a slot takes when its value is removed.
- `template <typename Tag, typename T> class HandlePool`:
  - `Handle<Tag> insert(T value)`
  - `T *get(Handle<Tag>)` and `const T *get(Handle<Tag>) const`: the value, or `nullptr` for a
    null, stale or out-of-range handle.
  - `std::optional<T> remove(Handle<Tag>)`: removes and returns the value; empty for a handle
    `get` would reject.
  - `size_t size() const`: live values.

**Requirements:**
- The null handle is `{0, 0}`; issued handles have a generation of 1 or more.
- Removing a value increments its slot's generation; a later `insert` may reuse the slot, and
  the earlier handle stays stale until the slot's generation, which wraps past 0 to 1, comes round
  to its own.

**Acceptance:**
- Insert A then B, remove A, insert C: C reuses A's index with a higher generation; `get` on A's
  handle returns `nullptr`; `get` on C returns C; `size()` is 2.
- `remove` called twice on one handle returns the value the first time and empty the second.
- `get` and `remove` reject a null handle, an out-of-range index, and a live slot's wrong generation.
- `nextGeneration(1)` is 2, and `nextGeneration(UINT32_MAX)` is 1.

## Pending changes

None.
