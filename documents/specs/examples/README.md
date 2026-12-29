# Example application

> - **Template:** v1
> - **Head:** [Example application](example.md)
> - **Design:** [renderer](../../design/renderer.md) · **Technical:** none

The examples: small executables that each draw one scene through ngen, as its visual checks. Their
milestones and later work are listed in the [ngen index](../README.md).

## Specs

- [Example application](example.md): what every example shares: the `Scene` interface, `run` with its start-up, frame loop and shutdown, failure reporting, and the geometry, projection and material helpers.
- [Triangle example](triangle/triangle.md): `example_triangle`, a vertex-coloured triangle.
- [Sprites example](sprites/sprites.md): `example_sprites`, three textured sprites.
- [Mesh example](mesh/mesh.md): `example_mesh`, a lit, turning die with glowing spots and the sprites over it.
- [Materials example](materials/materials.md): `example_materials`, a tile of each material setting to compare, in front of a wall.
- [Instances example](instances/instances.md): `example_instances`, a grid of cubes that are instances of one material.
- [Post effects example](post_effects/post_effects.md): `example_post_effects`, a high-dynamic-range scene with bloom and tone mapping in the example's own code.
- [Photometric example](photometric/photometric.md): `example_photometric`, a die in sunlight and by a bulb, lit in real units, each at its own exposure.
- [Upscaled example](upscaled/upscaled.md): `example_upscaled`, a die drawn at up to a given resolution and stretched to fill the window, under sprites at the window's own.

## Not yet planned

Example work is planned in the milestones of the [ngen index](../README.md).
