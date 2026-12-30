# ngen_rhi
The rendering hardware interface: a backend-neutral API for creating GPU resources, recording
draw commands and presenting frames, with a `FakeDevice` for tests. Its handles are [core's](../../core/README.md).

- **Spec:** [documents/specs/rhi/README.md](../documents/specs/rhi/README.md), the module's definition.
- **Target:** `ngen_rhi` (alias `ngen::rhi`). Public headers are in `include/ngen/rhi/`.
- **Tests:** `ngen_rhi_tests`, run with the root readme's `ctest` command.
