# Renderer

> - **Template:** v1
> - **Head:** [Renderer](renderer.md)
> - **Design:** [renderer](../../../design/renderer.md) · **Technical:** [renderer](../../../technical/renderer.md)

The renderer games draw through, and the render graph it records each frame with. Its
milestones and later work are listed in the [ngen index](../../README.md).

## Specs

- [Renderer](renderer.md): the renderer configuration and stages, the per-frame render list, and the frame it renders from them.
- [Render graph](render_graph/render_graph.md): one frame's passes, ordered, with their barriers and load and store ops inferred from what they write and read.
- [Materials](material/material.md): the Slang shading model and material interfaces, the built-in Unlit and Standard models, building a material with its model into SPIR-V, and the material store.
- [Forward lighting](lighting/lighting.md): directional and point lights, the frame's light pool and light sets with their GPU layouts, and the Slang module that sums a set's lights at a surface.

## Not yet planned

Renderer work is planned in the milestones of the [ngen index](../../README.md).
