# RHI command state — Spec

> - **Template:** v1 · **ID:** rhi-command-state
> - **Status:** built
> - **Blocked by:** [RHI binding state](rhi/binding_state/binding_state.md), [RHI barriers](rhi/barriers/barriers.md), [RHI descriptions](rhi/descriptions/descriptions.md), [Platform](../platform/platform.md)
> - **Background (not needed to build):** Feature: [ngen](../README.md) · Design: [renderer](../../design/renderer.md) · Technical: [renderer](../../technical/renderer.md) · Inputs: none

## Goal

What a command list tracks across one frame, and every rule of the RHI's `CommandList` contract
about it, in one class every command list shares: each method checks a command's rules and, on
success, updates the state, so every backend refuses the same commands with the same messages.

## Scope

**In:**
- `CommandState`: recording, the open pass, the tracked state of each barrier target, and the
  `BindingState` it holds.
- The transitions a pass and the end of a frame make for themselves.

**Out (non-goals):**
- Whether a handle names a live resource: the device's handle pools answer that.
- Recording commands.

## Constraints and key decisions

- It is in `ngen_rhi`, under namespace `ngen::rhi`; its checks return
  `std::expected<…, ngen::Error>` and are `[[nodiscard]]`.

## Modules and interfaces

### Command state  (ngen_rhi/include/ngen/rhi/command_state.h)

What a command list tracks across one frame, and every `CommandList` rule about it, for every
command list to share: each method checks a command's rules and, on success, updates the state;
the command list then records the command, or skips it and sends the error's message to its sink.

**Interface:**
- `class CommandState`:
  - `void beginFrame()`: recording, no pass open, the swap chain image and depth image `Undefined`,
    every texture in `ShaderRead`, and `bindings().beginFrame()`.
  - `std::expected<void, ngen::Error> require(const char *command, bool inPass) const`:
    fails with `<command> called after endFrame` when not recording, then, with `inPass`,
    with `<command>: called outside beginRendering and endRendering` when no pass is open.
  - `std::expected<ResourceState, ngen::Error> state(const BarrierTarget&, const ResourceLiveness&) const`:
    the state tracked for the target; for a `TestImage`, `barrier: a TestImage is a test-only
    target with no image behind it`; for a `TextureHandle`, `barrier: the texture handle is null or
    stale` or `barrier: the texture is not a render target` when it is. Tracked states change only
    through `CommandState`'s own methods.
  - `std::expected<void, ngen::Error> barrier(const Barrier&, const ResourceLiveness&)`: recording, no
    pass open (`barrier: called inside beginRendering and endRendering`), a tracked target, for a
    texture a `before` and an `after` its format takes, then `validate(Barrier, trackedState)`; on
    success the target's state is `after`.
  - `struct PassBegin { PassTarget target; std::optional<Barrier> color; std::optional<Barrier> depth; }`:
    what a pass draws to, and the transitions it makes for itself, colour first.
  - `std::expected<PassBegin, ngen::Error> checkBeginRendering(const ColorTarget&, const DepthTarget*, const ResourceLiveness&) const`:
    recording, no pass open (`beginRendering: already rendering`), a valid depth target
    (`beginRendering: ` and `validate`'s message), then the textures' rules, colour first, each error
    naming the colour or depth target and the rule; returns the pass's `PassTarget` and its
    transitions without making them.
  - `void beginRendering(const PassBegin&)`: makes them, opens the pass and calls
    `bindings().beginPass` with its `target`.
  - `std::expected<void, ngen::Error> bindGroup(BindingSlot, const BindGroupDescription*, const ResourceLiveness&)`:
    `bindings().bindGroup`'s checks, once every render target texture the group names is found in
    `ShaderRead` (`bindGroup: binding <n>'s texture is drawn to in this frame and not back in
    ShaderRead`).
  - `std::expected<void, ngen::Error> endRendering()`: recording, then a pass open
    (`endRendering: not rendering`).
  - `std::expected<void, ngen::Error> setScissor(int32_t x, int32_t y) const`: recording,
    then x and y not negative (`setScissor: x and y must not be negative`).
  - `struct FrameEnd { std::optional<ngen::Error> openPass; std::optional<Barrier> present; std::vector<Barrier> textures; }`
    and `FrameEnd endFrame(const ResourceLiveness&)`, called only while recording: closes an open pass,
    giving `openPass`, an `InvalidArgument` error with the message `endFrame: beginRendering has no
    matching endRendering` (the command list sends it); moves the swap chain image to `Present`
    unless it is there, giving that transition; and moves each live texture not in `ShaderRead` back
    to it, giving those in the order of each one's first transition in the frame; recording ends.
  - `void abandonFrame()`: ends recording and closes any open pass, with no error and no
    transition, for a frame whose end fails.
  - `BindingState &bindings()`, and its `const` overload.

**Requirements:**
- Every misuse message of the RHI's `CommandList` comes from `CommandState` or its `BindingState`,
  but for a backend's own failures and a null or stale pipeline or buffer handle, so every command list sends the same text.
- Whether a pipeline, buffer or group handle names a live resource is each command list's own check, because the handle
  pools are the device's: a null or stale handle skips the command with a message naming it,
  and both command lists send the same text for the same command.
- `state` visits the target with one case per alternative, as the barrier model requires of
  every visit.
- A failed `checkBeginRendering` changes nothing; a command list that then cannot begin
  the pass for a reason of its own does not call `beginRendering`, so no transition is made.

## Pending changes

### Reused frame end  [ready]

**Blocked by:** [Example application](../examples/example.md) › `Frame allocation test`, [RHI binding state](rhi/binding_state/binding_state.md)
**Milestone:** [Zero-allocation frames](../README.md)

**Brief:** Ending a frame that drew to a texture allocates a list of transitions. The command state keeps that storage
instead, and `BindingState` makes a draw's name only for an error.

**Changes:**
- **Replace** (Command state, Interface): "`struct FrameEnd { std::optional<ngen::Error> openPass; std::optional<Barrier> present; std::vector<Barrier> textures; }`"
  with "`struct FrameEnd { std::optional<ngen::Error> openPass; std::optional<Barrier> present; std::span<const Barrier> textures; }`"
- **Add** (Command state, Interface, `endFrame`): `textures` is the command state's own storage, reused every frame and
  valid until its next `endFrame`.
- **Add** (Command state, Requirements): Once frames have grown its storage, a frame of the same commands allocates
  nothing in `CommandState` or its `BindingState`, unless a command is refused.

**Read first:** `ngen_rhi/source/command_state.cpp` (`endFrame`), `ngen_rhi/source/binding_state.cpp` (`checkDraw`).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/include/ngen/rhi/command_state.h`, `ngen_rhi/source/command_state.cpp` | modify | code |
| `ngen_rhi/source/binding_state.cpp` `checkDraw` | modify | code |
| `ngen_rhi/source/fake_device.cpp`, `ngen_rhi_vulkan/source/command_list.cpp` (`finish`) | modify, if they need it | code |
| `ngen_rhi/tests/command_state_tests.cpp` | modify | code |
| `example/tests/allocation_tests.cpp` | modify | code |

**Fixed:** every message's text.
**Free:** the names of the members, and the tests.
**Guardrails:** `checkDraw` folds the command's name into each error's own `return`.

**Done when:**
- *Agent-checkable:* a second frame's `endFrame` gives that frame's transitions alone, by a test · the allocation test's
  mesh and post effects limits are lowered to the counts it measures · tests and build pass, existing ones each checking
  what it checked
- *Human check:* none: no picture or message changes, and the allocation test proves the rest.

**Delegation:** Sonnet implementer, light review. One return type inside the RHI, used by the two command lists.
