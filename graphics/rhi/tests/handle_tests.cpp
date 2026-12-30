// Spec: rhi-handles. Behaviour changes go through it.
#include <ngen/rhi/handle.h>

#include <gtest/gtest.h>

#include <string>
#include <type_traits>

// How a handle and a pool behave is tested in core; this checks that the RHI's names are core's.
TEST(Handle, RhiNamesAreCoresHandleAndPool)
{
    using TestTag = struct TestTag;
    static_assert(std::is_same_v<ngen::rhi::Handle<TestTag>, ngen::Handle<TestTag>>);
    static_assert(std::is_same_v<ngen::rhi::HandlePool<TestTag, std::string>, ngen::HandlePool<TestTag, std::string>>);

    static_assert(std::is_same_v<ngen::rhi::BufferHandle, ngen::Handle<ngen::rhi::BufferTag>>);
    static_assert(std::is_same_v<ngen::rhi::ShaderHandle, ngen::Handle<ngen::rhi::ShaderTag>>);
    static_assert(std::is_same_v<ngen::rhi::PipelineHandle, ngen::Handle<ngen::rhi::PipelineTag>>);
    static_assert(std::is_same_v<ngen::rhi::TextureHandle, ngen::Handle<ngen::rhi::TextureTag>>);
    static_assert(std::is_same_v<ngen::rhi::SamplerHandle, ngen::Handle<ngen::rhi::SamplerTag>>);
    static_assert(std::is_same_v<ngen::rhi::BindGroupHandle, ngen::Handle<ngen::rhi::BindGroupTag>>);
}
