# RHI

> - **Template:** v1
> - **Head:** [RHI](rhi.md)
> - **Design:** [renderer](../../../design/renderer.md) · **Technical:** [renderer](../../../technical/renderer.md)

ngen's backend-neutral rendering hardware interface: the device and command-list contract a
graphics backend implements, and the values and rules it is written in. Its milestones and later
work are listed in the [ngen index](../../README.md).

## Specs

- [RHI](rhi.md): the abstract device and command list, frames in flight, deferred destruction and the message sink.
- [RHI handles](handles/handles.md): generational handles, the handle pool and the retiring pool.
- [RHI descriptions](descriptions/descriptions.md): the resource, pipeline and render-target descriptions, their value types and shared validation, and the depth convention.
- [RHI barriers](barriers/barriers.md): resource states, barrier targets, the barrier value and its shared validation.
- [RHI binding state](binding_state/binding_state.md): what a command list has bound in a frame, and the binding and draw rules about it.

## Not yet planned

RHI work is planned in the milestones of the [ngen index](../../README.md).
