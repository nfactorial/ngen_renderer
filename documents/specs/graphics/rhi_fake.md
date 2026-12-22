# RHI fake device — Spec

> - **Template:** v1 · **ID:** rhi-fake
> - **Status:** built
> - **Blocked by:** [RHI](rhi/rhi.md), [RHI command state](rhi_command_state.md), [RHI handles](rhi/handles/handles.md), [Platform](../platform/platform.md)
> - **Background (not needed to build):** Feature: [ngen](../README.md) · Design: [renderer](../../design/renderer.md) · Technical: [renderer](../../technical/renderer.md) · Inputs: none

## Goal

`FakeDevice` is an implementation of the RHI's `Device` and `CommandList` that keeps resources in
retiring pools and records commands as values, so code built on the RHI can be tested without a
GPU. It keeps every rule of the RHI's contract, and lets a test finish frames, fail a frame and
rotate the surface on demand.

## Scope

**In:**
- `FakeDevice`, its command list and its recorded commands.
- Live-resource counts, frame completion, injected frame failures and the fake surface transform.

**Out (non-goals):**
- Buffer contents and texture pixels.
- Drawing anything.

## Constraints and key decisions

- It is in `ngen_rhi`, under namespace `ngen::rhi`, included as `<ngen/rhi/fake_device.h>`; its
  tests are in `ngen_rhi_tests`.
- `FakeDevice` and its command list derive from `Device` and `CommandList` directly, and are
  `final`.

## Modules and interfaces

### FakeDevice  (ngen_rhi/include/ngen/rhi/fake_device.h)

A `Device` that keeps resources in retiring pools and records commands as values, for testing
code built on the RHI.

**Interface:**
- `explicit FakeDevice(DeviceDescription = {})`
- `using RecordedCommand = std::variant<…>`: one struct per `CommandList` call, holding its
  arguments, each comparable with `==`.
- `const std::vector<std::vector<RecordedCommand>> &frames() const`: the commands of each frame
  ended so far, in order.
- `depthFormat()` is `D32Float`.
- Recorded commands `BeginRenderingCommand { ColorTarget target; std::optional<DepthTarget> depth; }`,
  `BindIndexBufferCommand { BufferHandle buffer; IndexType type; uint64_t offset; }`,
  `DrawIndexedCommand { uint32_t indexCount; uint32_t instanceCount; uint32_t firstIndex; int32_t vertexOffset; uint32_t firstInstance; }`,
  `BindGroupCommand { BindingSlot slot; BindGroupHandle group; }` and
  `PushConstantsCommand { std::vector<std::byte> data; }`.
- `size_t liveBuffers() const`, `liveShaders()`, `livePipelines()`, `liveTextures()`,
  `liveSamplers()`, `liveBindGroups()`: resources not yet freed.
- `void completeFrames()`: marks every submitted frame as finished on the "GPU". Until it is
  called, `FakeDevice` treats submitted frames as still executing, so deferred destruction can
  be tested; but a `beginFrame` that finds every frame slot busy finishes the oldest frame, as
  the GPU wait would. `waitIdle()` finishes every submitted frame.
- `void failNextBeginFrame(ngen::Error)`, `void failNextEndFrame(ngen::Error)`: the next call of
  that function returns the given error instead of doing its work. Each applies to one call and
  is then cleared.
- `void setSurfaceTransform(SurfaceTransform)`: the transform the fake surface reports,
  `Identity` until called. It takes effect at the next `beginFrame` that is not failed, while a
  window is attached and not suspended, as a resize does: from then `swapChainTransform()`
  returns it, and `swapChainSize()` is the window size with width and height exchanged for
  `Rotate90` and `Rotate270`.

**Requirements:**
- `FakeDevice` keeps every requirement of `Device` and `CommandList`, including the validation
  of descriptions, handles and call order.
- `attachWindow` accepts any `NativeWindow`; `beginFrame` returns `nullptr` before it.
- It records only the commands actually called (no default viewport or scissor), and keeps a
  buffer's size and usage but not its contents. It keeps a texture's description but not its
  pixels, a sampler's description, and a bind group's description (so the handles it was made
  from). `writeTexture` finishes every submitted frame, as the GPU wait would.
- Its command list checks every command with a `CommandState`.
- `barrier` is recorded as the `Barrier` it was given. The transition `beginRendering` makes for
  itself is recorded as a `Barrier` just before the `beginRendering` command, the colour image's
  first and then the depth image's. The transition `endFrame` makes is not recorded.
- A `beginFrame` failed through `failNextBeginFrame` begins no frame and returns no command
  list; it does none of its work, so it frees no finished resources and applies no pending
  resize. An `endFrame` failed through `failNextEndFrame` still ends the open frame, so the next
  `beginFrame` can begin one, but the frame is not added to `frames()`; it counts as submitted,
  so resources destroyed during it are freed once frames are completed. Neither sends a message
  to the sink. A pending failure is used by the next call even when that call is misuse (a
  `beginFrame` while recording, an `endFrame` with no open frame, which then ends nothing). A
  failure set again before it is used replaces the earlier one, and a pending failure affects no
  other call.

**Acceptance:**
- A buffer destroyed during frame 1 is still counted by `liveBuffers()` after `endFrame`; after
  `completeFrames()` and the next `beginFrame`, it is not.
- A frame that records `beginRendering`, `bindPipeline(p)`, `bindVertexBuffer(0, b)`, `draw(3)`,
  `endRendering` appears in `frames()` as exactly `Barrier{SwapChainImage, Undefined, ColorAttachment}`
  then those five commands, with those arguments.
- A frame recording `barrier({SwapChainImage, Undefined, ColorAttachment})`, a pass,
  `barrier({SwapChainImage, ColorAttachment, ColorAttachment})` and a second pass records both
  barriers and no other.
- `barrier({SwapChainImage, ColorAttachment, Present})` at the start of a frame records nothing
  and sends one `Error` message naming `Undefined` and `ColorAttachment`.
- `barrier({TestImage{1}, Undefined, ShaderRead})` records nothing and sends one `Error`
  message naming the test-only target.
- `draw(3)` before `beginRendering` records nothing and sends one `Error` message to the sink.
- After `onSuspended`, `beginFrame` returns `nullptr`; after `onResumed`, it returns a command list.
- `createPipeline` with an attribute naming binding 1 when only binding 0 exists returns
  `InvalidArgument`.
- A 4 × 2 texture accepts a 32-byte `writeTexture`; 31 or 33 bytes return `InvalidArgument`.
- A texture of width 0, or of width 4097, makes `createTexture` return `InvalidArgument` naming
  `width`.
- A texture and a sampler destroyed during frame 1 are still counted by `liveTextures()` and
  `liveSamplers()` after `endFrame`; after `completeFrames()` and the next `beginFrame`, they are
  not. A bind group destroyed during frame 1 is counted by `liveBindGroups()` likewise.
- With a pipeline whose `Material` layout is `{0: SampledTexture, 1: Sampler}` and
  `pushConstantSize` 8, a pass recording `bindPipeline`, `bindGroup(Material, g)`,
  `pushConstants(8 bytes)`, `draw(4)` records those four commands with those arguments.
- In that pass, `draw(4)` with no group bound records nothing and sends one `Error` message; so
  does `bindGroup(Material, g)` after the texture `g` was made from is destroyed.
- With that pipeline bound, `pushConstants` of 4 bytes records nothing and sends one `Error`
  message.
- `createBindGroup` with layout `{0: SampledTexture}` and an entry giving a `SamplerHandle` at
  binding 0 returns `InvalidArgument` naming binding 0.
- A bind group created after `beginFrame` is accepted by `bindGroup` in that frame's pass.
- A pipeline with 13 `UniformBuffer` bindings across its layouts makes `createPipeline` return
  `InvalidArgument`.
- With a window of 640 × 480 attached, after `setSurfaceTransform(Rotate90)` and a `beginFrame`,
  `swapChainTransform()` is `Rotate90`, `swapChainSize()` is 480 × 640 and
  `swapChainWindowSize()` is 640 × 480; before that `beginFrame` they are `Identity`, 640 × 480
  and 640 × 480. With no window attached, `swapChainTransform()` is `Identity` and both sizes are
  `{0, 0}`.
- A pass recording `bindPipeline(p)`, `bindVertexBuffer(0, v)`, `bindIndexBuffer(i, Uint16)`,
  `drawIndexed(6)` records those four commands with those arguments; `drawIndexed(6)` in a new
  pass with no `bindIndexBuffer` records nothing and sends one `Error` message;
  `bindIndexBuffer(i, Uint32, 2)` records nothing and sends one `Error` message;
  `bindIndexBuffer(v, Uint16)` on a buffer made with only `BufferUsage::Vertex` records nothing and
  sends one `Error` message naming the usage.
- A frame recording `beginRendering(color, &depth)` with a default `DepthTarget` records
  `Barrier{SwapChainImage, Undefined, ColorAttachment}`, `Barrier{SwapChainDepth, Undefined, DepthAttachment}`,
  then the `beginRendering` command with that depth target. A second pass with depth in the same
  frame records no depth barrier.
- A pipeline with `DepthState{true, true}` bound in a pass without depth, and a pipeline with the
  default `DepthState` bound in a pass with depth, each record nothing and send one `Error`
  message; a `draw(3)` after either records nothing.
- `createPipeline` with `DepthState{false, true}` returns `InvalidArgument`.
- `barrier({SwapChainDepth, Undefined, ColorAttachment})` and
  `barrier({SwapChainImage, Undefined, DepthAttachment})` each record nothing and send one
  `Error` message.
- `beginRendering(color, &depth)` with a NaN `clearDepth` records nothing (no barrier and no
  `beginRendering` command) and sends one `Error` message.
- `setScissor(-1, 0, 4, 4)` records nothing and sends one `Error` message.
- `draw(3)` in a pass with no pipeline bound in the frame records nothing and sends one `Error`
  message; with a pipeline reading bindings 0 and 1 and only binding 0 bound, `draw(3)` records
  nothing and sends one `Error` message naming binding 1; `bindVertexBuffer(16, v)` records
  nothing and sends one `Error` message; a vertex buffer bound in one pass still satisfies a draw
  in the next pass of that frame.
- With a pipeline of one per-vertex binding of stride 12 and one `R32G32B32Float` attribute at
  offset 0, and a 36-byte vertex buffer bound at offset 0, `draw(3)` is recorded, `draw(4)` and
  `draw(3, 1, 1)` each record nothing and send one `Error` message naming binding 0, and `draw(0)`
  is recorded; bound at offset 12, `draw(2)` is recorded and `draw(3)` is not. With a 12-byte
  `Uint16` index buffer, `drawIndexed(6)` is recorded and `drawIndexed(6, 1, 1)` and
  `drawIndexed(7)` each record nothing and send one `Error` message. A per-instance binding of
  stride 16 over a 32-byte buffer accepts `draw(3, 2)` and refuses `draw(3, 3)`.

## Pending changes

### Suspend and resume while recording  [ready]

**Blocked by:** [RHI](rhi/rhi.md)

**Brief:** `onSuspended` and `onResumed` called while a frame is being recorded follow one rule on
every device. A suspend waits for the frame's `endFrame`, and a resume is refused as misuse. The RHI
states the rule, and `FakeDevice` keeps it, so a test on the fake catches the misuse a GPU backend
refuses.

**Changes:**
- **Add** (RHI › Device, Requirements, after the item beginning "After `onResized`, the next
  `beginFrame`"): "- `onSuspended` while a frame is being recorded takes effect once `endFrame` has
  ended that frame, so the frame's command list and the swap chain's sizes and transform stay as they
  are until then. `onResumed` while a frame is being recorded sends an `Error` message to the sink,
  returns `InvalidArgument` and changes nothing."
- **Add** (FakeDevice, Requirements, after the item beginning "`attachWindow` accepts any"): "- A
  suspend waiting for `endFrame` also takes effect when that `endFrame` fails through
  `failNextEndFrame`, because the frame has ended."
- **Add** (FakeDevice, Acceptance, after the item beginning "After `onSuspended`"): "- With a window
  of 640 × 480 attached and a frame being recorded, after `onSuspended` `swapChainSize()` is still
  640 × 480 and the frame's commands are still recorded. After `endFrame` the frame is in `frames()`,
  `swapChainSize()` is `{0, 0}` and `beginFrame` returns `nullptr`. The same holds after an `endFrame`
  failed through `failNextEndFrame`, but for the frame, which is not in `frames()`."
- **Add** (FakeDevice, Acceptance, after the item above): "- `onResumed` with 320 × 200 while a frame
  is being recorded returns `InvalidArgument`, sends one `Error` message and leaves `swapChainSize()`
  as it was. When `onSuspended` came earlier in that frame, `beginFrame` returns `nullptr` after
  `endFrame`, until an `onResumed` between frames succeeds."

**Read first:** `ngen_rhi/source/fake_device.cpp` (`onSuspended`, `onResumed`, `endFrame`,
`swapChainWindowSize`), `ngen_rhi_vulkan/source/device_impl.cpp` (`onSuspended`, `onResumed`,
`endFrame`: the behaviour to match).

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| `ngen_rhi/source/fake_device.cpp` `FakeDevice::onSuspended`, `onResumed`, `endFrame` | modify | code |
| `ngen_rhi/include/ngen/rhi/fake_device.h` (the waiting suspend's state) | modify | code |
| `ngen_rhi/include/ngen/rhi/device.h` (a comment on `onSuspended` and `onResumed` stating the rule) | modify | code |
| `ngen_rhi/tests/fake_device_tests.cpp` | modify | code |

**Fixed:**
- `onResumed` with no window attached is checked first, and returns `InvalidArgument` with the message
  it has. The refusal while recording has the message
  `onResumed: called while a frame is being recorded`, the Vulkan backend's.
- The public signatures of `Device` and `FakeDevice`.

**Free:** how the waiting suspend is held, and the tests.

**Guardrails:**
- Outside a frame, `onSuspended` takes effect at once and `onResumed` works as it does.
- An `endFrame` with no open frame suspends nothing.
- The Vulkan backend already keeps the rule, so its code stays as it is.

**Done when:**
- *Agent-checkable:* every requirement and criterion above is covered by a test · CLAUDE.md's checks
  pass for the machine in use, and the Android APK builds, existing tests each checking what they
  checked.
- *Human check:* none by eye. The fake is seen only through tests, which prove it.

**Delegation:** Sonnet implementer, full review: small, but it adds a rule to the RHI's contract.
