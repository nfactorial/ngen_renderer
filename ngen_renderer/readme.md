# ngen_renderer
The renderer: what a game draws through, and the render graph beneath it. The renderer takes a render list of draw
items, mesh items, cameras and sprites and, each frame, builds a render graph with one pass per stage that has
something to draw, records it and presents. Its configuration can also hold named stage lists that draw to textures:
a frame's render-to-texture actions, each with a render list of its own, draw into textures the game owns before the
window is drawn, so a later action or the window can sample them. The render graph orders a frame's passes, works out their barriers and
load ops, and records the frame onto an RHI `CommandList`. `MaterialStore` makes each material's pipelines and bind group
from its SPIR-V, which `ngen_compile_material` (`cmake/materials.cmake`) builds from Slang with the shading models in
`shaders/material/`. An instance made from a material shares its pipelines and has its own bind
group.

- **Specs:** [documents/specs/graphics/renderer/renderer.md](../documents/specs/graphics/renderer/renderer.md), the renderer's definition, [documents/specs/graphics/renderer/render_graph/render_graph.md](../documents/specs/graphics/renderer/render_graph/render_graph.md), the render graph's, and [documents/specs/graphics/renderer/material/material.md](../documents/specs/graphics/renderer/material/material.md), materials'.
- **Target:** `ngen_renderer` (alias `ngen::renderer`). Public headers are in `include/ngen/renderer/`.
- **Tests:** `ngen_renderer_tests`, run with the root readme's `ctest` command.
