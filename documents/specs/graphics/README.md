# Graphics

> - **Template:** v1
> - **Area:** ngen's graphics layer: the RHI, its backends and the renderer
> - **Design:** [renderer](../../design/renderer.md) · **Technical:** [renderer](../../technical/renderer.md)

The graphics layer, above the platform layer. Its milestones and later work are listed in the
[ngen index](../README.md).

## Specs

- [RHI](rhi/README.md): the backend-neutral device and command list, with its handles, descriptions, barrier model and binding rules.
- [RHI command state](rhi_command_state.md): the frame state and command rules every command list shares.
- [RHI fake device](rhi_fake.md): the recording `Device` for tests without a GPU.
- [RHI Vulkan backend](rhi_vulkan/README.md): the Vulkan implementation of the RHI, with its context, swap chain and rendering.
- [Renderer](renderer/README.md): the renderer games draw through, with its stages, render list and render graph.
- [Material reload](material_reload.md): the desktop development library that watches materials' Slang sources, recompiles a changed one in process and replaces its shader.
- [Tone mapper](tone_mapper.md): the optional pass that turns a high-dynamic-range texture into display colours with an ACES filmic curve.

## Not yet planned

Graphics work is planned in the milestones of the [ngen index](../README.md).
