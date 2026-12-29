# Renderer

> - **Template:** v1
> - **Head:** [Renderer](renderer.md)
> - **Design:** [renderer](../../../design/renderer.md) · **Technical:** [renderer](../../../technical/renderer.md)

The renderer games draw through, and the render graph it records each frame with. Its
milestones and later work are listed in the [ngen index](../../README.md).

## Specs

- [Renderer](renderer.md): the renderer configuration and stages, the per-frame render list, and the frame it renders from them.
- [Render graph](render_graph/render_graph.md): one frame's passes, ordered, with their barriers and load and store ops inferred from what they write and read.
- [Materials](material/material.md): the Slang shading model and material interfaces, the built-in Unlit and Standard models, the mesh data module and the forward shader.
- [Material build](material_build/material_build.md): the CMake functions that compile Slang modules and link a material with its shading model into SPIR-V, checking where it declares its resources.
- [Material store](material_store/material_store.md): creating and destroying materials on an RHI device, each with its shader, pipelines, stored parameters and bind group, and instances that share a material's shader and pipelines.
- [Forward lighting](lighting/lighting.md): directional and point lights, the frame's light pool and light sets with their GPU layouts, and the Slang module that sums a set's lights at a surface.
- [Frame constants](frame_constants/frame_constants.md): the fixed memory one frame's push constants are copied into, given back together, with how much of it is used.
- [Device resources](device_resources/device_resources.md): the owner of the buffers, bind groups, pipelines, samplers and shaders created together on one device.

## Not yet planned

Renderer work is planned in the milestones of the [ngen index](../../README.md).
