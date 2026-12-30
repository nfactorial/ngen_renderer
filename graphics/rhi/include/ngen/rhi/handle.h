// Spec: rhi-handles. Behaviour changes go through it.
#pragma once

#include <ngen/handle.h>

namespace ngen::rhi
{
    using ngen::Handle;
    using ngen::HandlePool;

    using BufferHandle = Handle<struct BufferTag>;
    using ShaderHandle = Handle<struct ShaderTag>;
    using PipelineHandle = Handle<struct PipelineTag>;
    using TextureHandle = Handle<struct TextureTag>;
    using SamplerHandle = Handle<struct SamplerTag>;
    using BindGroupHandle = Handle<struct BindGroupTag>;
} // namespace ngen::rhi
