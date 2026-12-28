# Frame constants — Spec

> - **Template:** v1 · **ID:** frame-constants
> - **Status:** ready
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [Renderer](../README.md) · Design: [renderer](../../../../design/renderer.md) · Technical: [renderer](../../../../technical/renderer.md) · Inputs: none

## Goal

`FrameConstants` holds the constant bytes one frame's draws need, in memory of a fixed capacity allocated once.
Bytes are copied in one after another and all given back together when the frame is over, so nothing can leak or
fragment. What does not fit is an error, and the amounts used can be read at any time.

## Scope

**In:**
- Copying bytes in, reading them back through a small reference, and giving them all back.
- The capacity, and how much of it is and has been used.

**Out (non-goals):**
- GPU memory. Constants that outlive a frame.
- Giving back one allocation on its own. Growing, and wrapping to the start.

## Constraints and key decisions

- It is in namespace `ngen::renderer`, in the `ngen_renderer` target, and calls nothing on a device.
- Its memory is allocated when it is made, and no other call allocates but one that returns an error.
- A reference is an offset and a size with the number of the frame it was made in, so one kept past its frame is
  detected.

## Modules and interfaces

### FrameConstants  (ngen_renderer/include/ngen/renderer/frame_constants.h)

Owns the memory and hands out references to the bytes copied into it.

**Interface:**
- `struct ConstantsRef { uint32_t offset = 0; uint32_t size = 0; uint32_t frame = 0; }`, comparable with `==`: a
  `size` of 0 is no constants.
- `class FrameConstants`, movable and not copyable:
  - `explicit FrameConstants(uint32_t capacity)`: in bytes; 0 holds nothing.
  - `std::expected<ConstantsRef, ngen::Error> add(std::span<const std::byte> bytes)`: copies them in after those
    already there.
  - `std::optional<std::span<const std::byte>> bytes(ConstantsRef) const`: what the reference names, valid until
    `nextFrame`.
  - `void nextFrame()`: gives everything back.
  - `uint32_t capacity() const`, `uint32_t used() const` (in this frame so far), `uint32_t usedLastFrame() const` and
    `uint32_t mostUsed() const` (in any frame, this one included).

**Requirements:**
- The first `add` of a frame is at offset 0, and each other one starts where the one before it ended.
- An `add` that does not fit in what is left returns `InvalidArgument` naming the size asked for, the bytes in use and
  the capacity, and changes nothing. The check cannot overflow, whatever the size.
- An `add` of no bytes returns a reference of size 0 and uses nothing, even when the memory is full.
- `bytes` of a reference of size 0 is an empty span, whatever its frame. It is empty (no value) for a reference made in
  another frame, or whose range ends past what is in use.
- After `nextFrame`, `used()` is 0 and `usedLastFrame()` is what `used()` was.

**Acceptance:**
- With a capacity of 32: adding 16 bytes, then 12, gives offsets 0 and 16, and each reads back as given. A further 8
  returns `InvalidArgument` naming 8, 28 and 32, after which `used()` is 28, both read back as before, and 4 more fit.
- After `nextFrame`, those references have no value, an `add` is at offset 0, `usedLastFrame()` is 32, and `mostUsed()`
  stays 32 after a frame that uses 4.
- With a capacity of 0, `add` of no bytes succeeds and of 1 byte is an error.

## Build

**Milestone:** [Zero-allocation frames](../../../README.md)

**Read first:** `ngen_renderer/include/ngen/renderer/lighting.h` and `ngen_renderer/source/lighting.cpp`, for how a public
type of the module and its errors are written.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_renderer/include/ngen/renderer/frame_constants.h` | create | code |
| `ngen_renderer/source/frame_constants.cpp` | create | code |
| `ngen_renderer/tests/frame_constants_tests.cpp` | create | code |
| `ngen_renderer/CMakeLists.txt`, `ngen_renderer/tests/CMakeLists.txt` | modify | config |

**Fixed:** the interface above; each new file opens with `// Spec: frame-constants. Behaviour changes go through it.`
**Free:** how the memory is held, and the tests.
**Guardrails:** the first frame's number is above 0, so a `ConstantsRef` a caller filled in by hand with a size is not
taken for one of the first frame.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test · tests and build pass,
  existing ones each checking what it checked
- *Human check:* none: nothing uses it until the renderer's `Push constants from frame constants`, whose check shows it.

**Delegation:** Sonnet implementer, light review. A small class with stated requirements that nothing uses yet.
