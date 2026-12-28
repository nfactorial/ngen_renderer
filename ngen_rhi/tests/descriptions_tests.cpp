// Spec: rhi-descriptions, rhi-barriers. Behaviour changes go through them.
#include <ngen/rhi/descriptions.h>

#include "allocation_counter.h"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using namespace ngen::rhi;

namespace
{
    void expectInvalidNaming(const std::expected<void, ngen::Error> &result, const std::string &field)
    {
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_NE(result.error().message.find(field), std::string::npos) << result.error().message;
    }

    GraphicsPipelineDescription validPipeline()
    {
        GraphicsPipelineDescription description;
        description.vertex = {ShaderHandle{0, 1}, "main"};
        description.fragment = {ShaderHandle{1, 1}, "main"};
        return description;
    }
} // namespace

TEST(BufferDescription, ZeroSizeIsInvalid)
{
    expectInvalidNaming(validate(BufferDescription{0, BufferUsage::Vertex}), "size");
}

TEST(BufferDescription, EmptyUsageIsInvalid)
{
    expectInvalidNaming(validate(BufferDescription{16, static_cast<BufferUsage>(0)}), "usage");
}

TEST(BufferDescription, UsageFlagsCombine)
{
    EXPECT_TRUE(validate(BufferDescription{16, BufferUsage::Vertex}).has_value());
    EXPECT_TRUE(validate(BufferDescription{16, BufferUsage::Uniform}).has_value());
    EXPECT_TRUE(validate(BufferDescription{16, BufferUsage::Vertex | BufferUsage::Uniform}).has_value());
    EXPECT_TRUE(validate(BufferDescription{16, BufferUsage::Index}).has_value());
    EXPECT_TRUE(validate(BufferDescription{16, BufferUsage::Vertex | BufferUsage::Index}).has_value());
    EXPECT_EQ(static_cast<uint32_t>(BufferUsage::Index), 4u);
}

TEST(BufferDescription, UsageBitsBeyondTheKnownFlagsAreInvalid)
{
    expectInvalidNaming(validate(BufferDescription{16, static_cast<BufferUsage>(32)}), "usage");
    expectInvalidNaming(validate(BufferDescription{16, static_cast<BufferUsage>(5 | 32)}), "usage");
}

TEST(ShaderDescription, EmptyBytecodeIsInvalid)
{
    expectInvalidNaming(validate(ShaderDescription{}), "bytecode");
}

TEST(ShaderDescription, NonEmptyBytecodeIsValid)
{
    const std::array<std::byte, 4> code{};
    EXPECT_TRUE(validate(ShaderDescription{code}).has_value());
}

TEST(GraphicsPipelineDescription, DuplicateBindingNumberIsInvalid)
{
    GraphicsPipelineDescription description = validPipeline();
    description.bindings = {{0, 12}, {0, 24}};
    expectInvalidNaming(validate(description), "bindings[1].binding");
}

TEST(GraphicsPipelineDescription, VertexBindingAtOrPastKMaxVertexBindingsIsInvalidNamingBindings)
{
    GraphicsPipelineDescription description = validPipeline();
    description.bindings = {{0, 12}, {kMaxVertexBindings, 12}};
    expectInvalidNaming(validate(description), "bindings[1].binding");

    description.bindings = {{kMaxVertexBindings - 1, 12}};
    description.attributes.clear();
    EXPECT_TRUE(validate(description).has_value());
}

TEST(GraphicsPipelineDescription, EmptyEntryPointsAreInvalid)
{
    GraphicsPipelineDescription description = validPipeline();
    description.vertex.entryPoint.clear();
    expectInvalidNaming(validate(description), "vertex.entryPoint");

    description = validPipeline();
    description.fragment.entryPoint.clear();
    expectInvalidNaming(validate(description), "fragment.entryPoint");

    EXPECT_TRUE(validate(validPipeline()).has_value());
}

TEST(GraphicsPipelineDescription, RepeatedConstantIdInOneEntryIsInvalidNamingThatEntrysConstants)
{
    GraphicsPipelineDescription description = validPipeline();
    description.fragment.constants = {{1, 0}, {1, 7}};
    expectInvalidNaming(validate(description), "fragment.constants");

    description.fragment.constants.clear();
    description.vertex.constants = {{4, 0}, {2, 0}, {4, 0}};
    expectInvalidNaming(validate(description), "vertex.constants");
}

TEST(GraphicsPipelineDescription, TheSameConstantIdInTheVertexAndFragmentEntriesIsValid)
{
    GraphicsPipelineDescription description = validPipeline();
    description.vertex.constants = {{1, 0}, {2, 0}};
    description.fragment.constants = {{1, 1}, {2, 0}};
    EXPECT_TRUE(validate(description).has_value());
}

TEST(GraphicsPipelineDescription, ByDefaultItDrawsToTheSwapChain)
{
    EXPECT_EQ(GraphicsPipelineDescription{}.targets, (std::vector<PipelineTarget>{SwapChainTarget{}}));
}

TEST(GraphicsPipelineDescription, NoTargetsOrARepeatedOneIsInvalidNamingTargets)
{
    GraphicsPipelineDescription description = validPipeline();
    description.targets.clear();
    expectInvalidNaming(validate(description), "targets");
    description.targets = {SwapChainTarget{}, SwapChainTarget{}};
    expectInvalidNaming(validate(description), "targets[1]");
    const TextureTarget texture{TextureFormat::R8G8B8A8Unorm, 4};
    description.targets = {texture, SwapChainTarget{}, texture};
    expectInvalidNaming(validate(description), "targets[2]");
}

TEST(GraphicsPipelineDescription, ATextureTargetOfDepthOrOfAnUnknownFormatIsInvalidNamingTargets)
{
    GraphicsPipelineDescription description = validPipeline();
    for (const int format : {static_cast<int>(TextureFormat::Depth), static_cast<int>(TextureFormat::Depth) + 1, -1})
    {
        SCOPED_TRACE(format);
        description.targets = {TextureTarget{static_cast<TextureFormat>(format)}};
        expectInvalidNaming(validate(description), "targets[0]");
    }
}

TEST(GraphicsPipelineDescription, ATextureTargetsSampleCountIs1Or2Or4Or8)
{
    GraphicsPipelineDescription description = validPipeline();
    for (const uint32_t samples : {0u, 3u, 5u, 16u})
    {
        SCOPED_TRACE(samples);
        description.targets = {TextureTarget{TextureFormat::R16G16B16A16Float, samples}};
        expectInvalidNaming(validate(description), "targets[0]");
    }
    for (const uint32_t samples : {1u, 2u, 4u, 8u})
    {
        SCOPED_TRACE(samples);
        description.targets = {TextureTarget{TextureFormat::R16G16B16A16Float, samples}};
        EXPECT_TRUE(validate(description).has_value());
    }
}

TEST(GraphicsPipelineDescription, TheSwapChainAndTexturesOfOneFormatAndTwoSampleCountsAreValidTargets)
{
    GraphicsPipelineDescription description = validPipeline();
    description.targets = {SwapChainTarget{}, TextureTarget{TextureFormat::R16G16B16A16Float},
                           TextureTarget{TextureFormat::R16G16B16A16Float, 4}};
    EXPECT_TRUE(validate(description).has_value());
}

TEST(SampleCount, Is1Or2Or4Or8)
{
    for (const uint32_t samples : {1u, 2u, 4u, 8u})
    {
        EXPECT_TRUE(isSampleCount(samples)) << samples;
    }
    for (const uint32_t samples : {0u, 3u, 5u, 6u, 7u, 9u, 16u})
    {
        EXPECT_FALSE(isSampleCount(samples)) << samples;
    }
}

TEST(PipelineTarget, ComparesByKindFormatAndSampleCount)
{
    const PipelineTarget texture = TextureTarget{TextureFormat::R8G8B8A8Unorm};
    EXPECT_EQ(PipelineTarget(SwapChainTarget{}), PipelineTarget(SwapChainTarget{}));
    EXPECT_NE(PipelineTarget(SwapChainTarget{}), texture);
    EXPECT_EQ(texture, PipelineTarget(TextureTarget{TextureFormat::R8G8B8A8Unorm, 1}));
    EXPECT_NE(texture, PipelineTarget(TextureTarget{TextureFormat::R8G8B8A8Srgb, 1}));
    EXPECT_NE(texture, PipelineTarget(TextureTarget{TextureFormat::R8G8B8A8Unorm, 4}));
}

TEST(ShaderConstant, ComparesByIdAndValue)
{
    EXPECT_EQ((ShaderConstant{1, 2}), (ShaderConstant{1, 2}));
    EXPECT_NE((ShaderConstant{1, 2}), (ShaderConstant{3, 2}));
    EXPECT_NE((ShaderConstant{1, 2}), (ShaderConstant{1, 3}));
}

TEST(GraphicsPipelineDescription, AttributeNamingMissingBindingIsInvalid)
{
    GraphicsPipelineDescription description = validPipeline();
    description.bindings = {{0, 12}};
    description.attributes = {{0, 1, Format::R32G32B32Float, 0}};
    expectInvalidNaming(validate(description), "attributes[0].binding");
}

TEST(GraphicsPipelineDescription, DuplicateLocationIsInvalid)
{
    GraphicsPipelineDescription description = validPipeline();
    description.bindings = {{0, 24}};
    description.attributes = {{0, 0, Format::R32G32Float, 0}, {0, 0, Format::R32G32Float, 8}};
    expectInvalidNaming(validate(description), "attributes[1].location");
}

TEST(GraphicsPipelineDescription, ConsistentAttributesAreValid)
{
    GraphicsPipelineDescription description = validPipeline();
    description.bindings = {{0, 24}};
    description.attributes = {{0, 0, Format::R32G32Float, 0}, {1, 0, Format::R32G32B32Float, 8}};
    EXPECT_TRUE(validate(description).has_value());
}

TEST(GraphicsPipelineDescription, DefaultsMatchTheSpec)
{
    const GraphicsPipelineDescription description;
    EXPECT_EQ(description.topology, Topology::TriangleList);
    EXPECT_EQ(description.cull, CullMode::Back);
    EXPECT_EQ(description.frontFace, FrontFace::Clockwise);
    EXPECT_EQ(description.polygonMode, PolygonMode::Fill);
    EXPECT_EQ(description.blend, BlendMode::Opaque);
}

TEST(ColorTarget, DefaultsMatchTheSpec)
{
    const ColorTarget target;
    EXPECT_EQ(target.load, LoadOp::Clear);
    EXPECT_EQ(target.store, StoreOp::Store);
    EXPECT_EQ(target.clearColor, (std::array<float, 4>{0, 0, 0, 1}));
}

TEST(DepthState, DefaultsMatchTheSpecAndAPipelineUsesNoDepthByDefault)
{
    const DepthState state;
    EXPECT_FALSE(state.test);
    EXPECT_FALSE(state.write);
    EXPECT_EQ(state.compare, CompareOp::Greater);
    EXPECT_EQ(GraphicsPipelineDescription{}.depth, DepthState{});
    EXPECT_FALSE(GraphicsPipelineDescription{}.alphaToCoverage);
    EXPECT_NE((DepthState{true, true}), DepthState{});
}

TEST(DepthState, WriteWithoutTestIsInvalidNamingTheField)
{
    GraphicsPipelineDescription description = validPipeline();
    description.depth = DepthState{false, true};
    expectInvalidNaming(validate(description), "depth.write");

    description.depth = DepthState{true, true};
    EXPECT_TRUE(validate(description).has_value());
    description.depth = DepthState{true, false, CompareOp::Always};
    EXPECT_TRUE(validate(description).has_value());
    description.depth = DepthState{false, false};
    EXPECT_TRUE(validate(description).has_value());
}

TEST(DepthTarget, DefaultsMatchTheSpecAndComparesByValue)
{
    const DepthTarget target;
    EXPECT_EQ(target.load, LoadOp::Clear);
    EXPECT_EQ(target.store, StoreOp::DontCare);
    EXPECT_EQ(target.clearDepth, 0.0f);
    EXPECT_EQ(target, DepthTarget{});
    EXPECT_NE(target, (DepthTarget{LoadOp::Clear, StoreOp::DontCare, 1.0f}));
    EXPECT_EQ(SwapChainDepth{}, SwapChainDepth{});
}

TEST(DepthTarget, ClearDepthMustBeFiniteAndFrom0To1)
{
    EXPECT_TRUE(validate(DepthTarget{LoadOp::Clear, StoreOp::Store, 0.0f}).has_value());
    EXPECT_TRUE(validate(DepthTarget{LoadOp::Clear, StoreOp::Store, 0.5f}).has_value());
    EXPECT_TRUE(validate(DepthTarget{LoadOp::Clear, StoreOp::Store, 1.0f}).has_value());
    for (const float bad : {-0.01f, 1.01f, std::numeric_limits<float>::quiet_NaN(),
                            std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()})
    {
        expectInvalidNaming(validate(DepthTarget{LoadOp::Clear, StoreOp::Store, bad}), "clearDepth");
    }
}

TEST(Barrier, TheDepthImageTakesOnlyUndefinedAndDepthAttachment)
{
    EXPECT_TRUE(validate(Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment},
                         ResourceState::Undefined)
                    .has_value());
    EXPECT_TRUE(validate(Barrier{SwapChainDepth{}, ResourceState::DepthAttachment, ResourceState::DepthAttachment},
                         ResourceState::DepthAttachment)
                    .has_value());
    for (const ResourceState refused :
         {ResourceState::ColorAttachment, ResourceState::ShaderRead, ResourceState::Present})
    {
        expectInvalidNaming(validate(Barrier{SwapChainDepth{}, ResourceState::Undefined, refused},
                                     ResourceState::Undefined),
                            "depth image");
        expectInvalidNaming(validate(Barrier{SwapChainDepth{}, refused, ResourceState::DepthAttachment}, refused),
                            "depth image");
    }
}

TEST(Barrier, TheSwapChainImageNeverTakesDepthAttachment)
{
    expectInvalidNaming(validate(Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::DepthAttachment},
                                 ResourceState::Undefined),
                        "DepthAttachment");
}

TEST(Barrier, ARefusedStateNamesTheTargetByItsTraitsName)
{
    expectInvalidNaming(validate(Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ShaderRead},
                                 ResourceState::Undefined),
                        "the swap chain image never takes the state ShaderRead");
    expectInvalidNaming(validate(Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::Present},
                                 ResourceState::Undefined),
                        "the swap chain's depth image never takes the state Present");
}

TEST(Barrier, TheStateCheckComesBeforeTheAfterAndBeforeChecks)
{
    // after is Undefined and before is wrong, but the refused state is named first.
    expectInvalidNaming(validate(Barrier{SwapChainDepth{}, ResourceState::Present, ResourceState::Undefined},
                                 ResourceState::DepthAttachment),
                        "Present");
    // after is Undefined and before is wrong: the after check wins over the before check.
    expectInvalidNaming(validate(Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::Undefined},
                                 ResourceState::DepthAttachment),
                        "after must not be Undefined");
}

TEST(Barrier, ATestImageMayBeDepthAttachment)
{
    EXPECT_TRUE(validate(Barrier{TestImage{1}, ResourceState::Undefined, ResourceState::DepthAttachment},
                         ResourceState::Undefined)
                    .has_value());
}

TEST(Barrier, FromTheTrackedStateToAnyOtherUseIsValid)
{
    EXPECT_TRUE(validate(Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
                         ResourceState::Undefined)
                    .has_value());
    EXPECT_TRUE(validate(Barrier{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::ColorAttachment},
                         ResourceState::ColorAttachment)
                    .has_value());
    EXPECT_TRUE(validate(Barrier{SwapChainImage{}, ResourceState::Present, ResourceState::Present},
                         ResourceState::Present)
                    .has_value());
}

TEST(Barrier, BeforeThatIsNotTheTrackedStateIsInvalidNamingBothStates)
{
    const auto result = validate(Barrier{SwapChainImage{}, ResourceState::Present, ResourceState::ColorAttachment},
                                 ResourceState::ColorAttachment);
    expectInvalidNaming(result, "Present");
    expectInvalidNaming(result, "ColorAttachment");
}

TEST(Barrier, AfterOfUndefinedIsInvalid)
{
    expectInvalidNaming(validate(Barrier{SwapChainImage{}, ResourceState::ColorAttachment, ResourceState::Undefined},
                                 ResourceState::ColorAttachment),
                        "Undefined");
}

TEST(Barrier, TheSwapChainImageIsNeverShaderRead)
{
    expectInvalidNaming(validate(Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ShaderRead},
                                 ResourceState::Undefined),
                        "ShaderRead");
    expectInvalidNaming(validate(Barrier{SwapChainImage{}, ResourceState::ShaderRead, ResourceState::Present},
                                 ResourceState::ShaderRead),
                        "ShaderRead");
}

TEST(Barrier, ATestImageMayBeShaderRead)
{
    EXPECT_TRUE(validate(Barrier{TestImage{1}, ResourceState::Undefined, ResourceState::ShaderRead},
                         ResourceState::Undefined)
                    .has_value());
    EXPECT_TRUE(validate(Barrier{TestImage{1}, ResourceState::ShaderRead, ResourceState::ColorAttachment},
                         ResourceState::ShaderRead)
                    .has_value());
}

TEST(Barrier, ATestImageHasTheBeforeAndAfterRulesOfAnyTarget)
{
    expectInvalidNaming(validate(Barrier{TestImage{1}, ResourceState::Present, ResourceState::ShaderRead},
                                 ResourceState::ColorAttachment),
                        "Present");
    expectInvalidNaming(validate(Barrier{TestImage{1}, ResourceState::ColorAttachment, ResourceState::Undefined},
                                 ResourceState::ColorAttachment),
                        "Undefined");
}

TEST(Barrier, ATestImageTakesEveryState)
{
    for (const ResourceState state : {ResourceState::ColorAttachment, ResourceState::DepthAttachment,
                                      ResourceState::ShaderRead, ResourceState::Present})
    {
        EXPECT_TRUE(validate(Barrier{TestImage{1}, ResourceState::Undefined, state}, ResourceState::Undefined)
                        .has_value());
        EXPECT_TRUE(validate(Barrier{TestImage{1}, state, state}, state).has_value());
    }
}

TEST(BarrierTargetTraits, TheSwapChainImageIsRenderedToAsColorAndPresented)
{
    const BarrierTargetTraits traits = barrierTargetTraits(SwapChainImage{});
    EXPECT_STREQ(traits.name, "the swap chain image");
    EXPECT_EQ(barrierTargetSpelling(SwapChainImage{}), "SwapChainImage");
    EXPECT_FALSE(traits.shaderReadable);
    EXPECT_TRUE(traits.deviceImage);
    EXPECT_TRUE(traits.colorRenderable);
    EXPECT_FALSE(traits.depthRenderable);
    EXPECT_TRUE(traits.presentable);
}

TEST(BarrierTargetTraits, TheDepthImageIsOnlyRenderedToAsDepth)
{
    const BarrierTargetTraits traits = barrierTargetTraits(SwapChainDepth{});
    EXPECT_STREQ(traits.name, "the swap chain's depth image");
    EXPECT_EQ(barrierTargetSpelling(SwapChainDepth{}), "SwapChainDepth");
    EXPECT_FALSE(traits.shaderReadable);
    EXPECT_TRUE(traits.deviceImage);
    EXPECT_FALSE(traits.colorRenderable);
    EXPECT_TRUE(traits.depthRenderable);
    EXPECT_FALSE(traits.presentable);
}

TEST(BarrierTargetTraits, ATextureIsRenderedToEitherWayAndSampledButNeverPresented)
{
    const BarrierTargetTraits traits = barrierTargetTraits(TextureHandle{7, 3});
    EXPECT_STREQ(traits.name, "a render target texture");
    EXPECT_EQ(barrierTargetSpelling(TextureHandle{7, 3}), "Texture{7, 3}");
    EXPECT_TRUE(traits.shaderReadable);
    EXPECT_TRUE(traits.deviceImage);
    EXPECT_TRUE(traits.colorRenderable);
    EXPECT_TRUE(traits.depthRenderable);
    EXPECT_FALSE(traits.presentable);
}

TEST(BarrierTargetTraits, ATestImageHasNoDeviceImageAndIsSpelledWithItsId)
{
    const BarrierTargetTraits traits = barrierTargetTraits(TestImage{7});
    EXPECT_STREQ(traits.name, "a TestImage");
    EXPECT_EQ(barrierTargetSpelling(TestImage{7}), "TestImage{7}");
    EXPECT_TRUE(traits.shaderReadable);
    EXPECT_FALSE(traits.deviceImage);
    EXPECT_TRUE(traits.colorRenderable);
    EXPECT_TRUE(traits.depthRenderable);
    EXPECT_TRUE(traits.presentable);
}

TEST(AllocationCounter, CountsEveryFormOfOperatorNew)
{
    constexpr std::size_t size = 64;
    constexpr std::align_val_t alignment{64};
    void *memory[8] = {};
    const std::size_t made = allocationsDuring([&] {
        memory[0] = ::operator new(size);
        memory[1] = ::operator new[](size);
        memory[2] = ::operator new(size, alignment);
        memory[3] = ::operator new[](size, alignment);
        memory[4] = ::operator new(size, std::nothrow);
        memory[5] = ::operator new[](size, std::nothrow);
        memory[6] = ::operator new(size, alignment, std::nothrow);
        memory[7] = ::operator new[](size, alignment, std::nothrow);
    });
    EXPECT_EQ(made, 8u);
    for (const int aligned : {2, 3, 6, 7})
    {
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(memory[aligned]) % static_cast<std::size_t>(alignment), 0u);
    }
    ::operator delete(memory[0]);
    ::operator delete[](memory[1]);
    ::operator delete(memory[2], alignment);
    ::operator delete[](memory[3], alignment);
    ::operator delete(memory[4]);
    ::operator delete[](memory[5]);
    ::operator delete(memory[6], alignment);
    ::operator delete[](memory[7], alignment);
}

TEST(AllocationCounter, CountsOnlyItsOwnThreadAndOnlyWhileCounting)
{
    const auto allocate = [] { ::operator delete(::operator new(1)); };
    std::atomic<bool> go = false;
    std::thread other([&] {
        go.wait(false);
        allocate();
    });

    allocate();
    EXPECT_EQ(allocationsDuring([&] {
                  go = true;
                  go.notify_one();
                  other.join();
              }),
              0u);
    EXPECT_EQ(allocationsDuring(allocate), 1u);
}

TEST(BarrierAllocations, TraitsAndAnAcceptedBarrierAllocateNothingWhateverTheTarget)
{
    ASSERT_EQ(allocationsDuring([] { ::operator delete(::operator new(1)); }), 1u);

    // The longest handle and id there are, so that nothing built from them would fit in a string's own storage.
    constexpr uint32_t largest = std::numeric_limits<uint32_t>::max();
    const std::array<Barrier, 4> accepted = {
        Barrier{SwapChainImage{}, ResourceState::Undefined, ResourceState::ColorAttachment},
        Barrier{SwapChainDepth{}, ResourceState::Undefined, ResourceState::DepthAttachment},
        Barrier{TextureHandle{largest, largest}, ResourceState::ShaderRead, ResourceState::ColorAttachment},
        Barrier{TestImage{largest}, ResourceState::Undefined, ResourceState::ShaderRead},
    };
    for (const Barrier &barrier : accepted)
    {
        SCOPED_TRACE(barrierTargetSpelling(barrier.target));
        bool deviceImage = false;
        bool valid = false;
        EXPECT_EQ(allocationsDuring([&] { deviceImage = barrierTargetTraits(barrier.target).deviceImage; }), 0u);
        EXPECT_EQ(allocationsDuring([&] { valid = validate(barrier, barrier.before).has_value(); }), 0u);
        EXPECT_EQ(deviceImage, !std::holds_alternative<TestImage>(barrier.target));
        EXPECT_TRUE(valid);
    }
}

TEST(BarrierTargetSpelling, TheLargestTextureHandleIsSpelledInFull)
{
    const TextureHandle largest{std::numeric_limits<uint32_t>::max(), std::numeric_limits<uint32_t>::max()};
    EXPECT_EQ(barrierTargetSpelling(largest), "Texture{4294967295, 4294967295}");
}

TEST(TestImageTarget, ComparesByIdAndIsDistinctFromTheSwapChainImage)
{
    EXPECT_EQ(TestImage{1}, TestImage{1});
    EXPECT_NE(TestImage{1}, TestImage{2});
    EXPECT_NE(BarrierTarget{TestImage{1}}, BarrierTarget{SwapChainImage{}});
}

TEST(TextureDescription, WidthAndHeightFrom1To4096AreValid)
{
    EXPECT_TRUE(validate(TextureDescription{1, 1}).has_value());
    EXPECT_TRUE(validate(TextureDescription{4096, 4096}).has_value());
}

TEST(TextureDescription, WidthOutOfRangeIsInvalidNamingWidth)
{
    expectInvalidNaming(validate(TextureDescription{0, 4}), "width");
    expectInvalidNaming(validate(TextureDescription{4097, 4}), "width");
}

TEST(TextureDescription, HeightOutOfRangeIsInvalidNamingHeight)
{
    expectInvalidNaming(validate(TextureDescription{4, 0}), "height");
    expectInvalidNaming(validate(TextureDescription{4, 4097}), "height");
}

TEST(TextureDescription, DefaultsToR8G8B8A8Unorm)
{
    EXPECT_EQ((TextureDescription{4, 4}.format), TextureFormat::R8G8B8A8Unorm);
}

TEST(SamplerDescription, DefaultsToLinearFiltersAndClampToEdge)
{
    const SamplerDescription description;
    EXPECT_EQ(description.minFilter, Filter::Linear);
    EXPECT_EQ(description.magFilter, Filter::Linear);
    EXPECT_EQ(description.addressU, AddressMode::ClampToEdge);
    EXPECT_EQ(description.addressV, AddressMode::ClampToEdge);
    EXPECT_EQ(description.addressW, AddressMode::ClampToEdge);
}

namespace
{
    TextureDescription shaped(const TextureDimension dimension, const uint32_t width, const uint32_t height,
                              const uint32_t depth = 1, const uint32_t layers = 1)
    {
        return TextureDescription{width, height, TextureFormat::R8G8B8A8Unorm, dimension, depth, layers};
    }
} // namespace

TEST(TextureDescription, DefaultsToA2DTextureOfOneSliceAndLayer)
{
    const TextureDescription description{4, 4, TextureFormat::R8G8B8A8Srgb};
    EXPECT_EQ(description.dimension, TextureDimension::Texture2D);
    EXPECT_EQ(description.depth, 1u);
    EXPECT_EQ(description.layers, 1u);
}

TEST(TextureDescription, EachDimensionAtItsLimitsIsValid)
{
    using Shape = TextureDimension;
    const std::array<TextureDescription, 8> cases = {
        shaped(Shape::Texture1D, 64, 1),           shaped(Shape::Texture1DArray, 4096, 1, 1, 256),
        shaped(Shape::Texture2DArray, 8, 8, 1, 256), shaped(Shape::Texture3D, 256, 256, 256),
        shaped(Shape::TextureCube, 16, 16, 1, 6),  shaped(Shape::TextureCubeArray, 16, 16, 1, 12),
        shaped(Shape::TextureCubeArray, 16, 16, 1, 252),
        shaped(Shape::Texture2DArray, 4096, 4096, 1, 16), // exactly kMaxTextureBytes
    };
    for (const TextureDescription &description : cases)
    {
        const auto valid = validate(description);
        EXPECT_TRUE(valid.has_value()) << (valid.has_value() ? "" : valid.error().message);
    }
}

TEST(TextureDescription, AShapeItsDimensionCannotHaveIsInvalidNamingTheField)
{
    using Shape = TextureDimension;
    struct Case
    {
        TextureDescription description;
        const char *field;
    };
    const std::vector<Case> cases = {
        {shaped(Shape::Texture1D, 64, 2), "TextureDescription.height"},
        {shaped(Shape::Texture1DArray, 64, 2, 1, 2), "TextureDescription.height"},
        {shaped(Shape::Texture1D, 64, 1, 1, 2), "TextureDescription.layers"},
        {shaped(Shape::Texture2D, 8, 8, 1, 2), "TextureDescription.layers"},
        {shaped(Shape::Texture2D, 8, 8, 2), "TextureDescription.depth"},
        {shaped(Shape::Texture2DArray, 8, 8, 2, 2), "TextureDescription.depth"},
        {shaped(Shape::Texture3D, 8, 8, 8, 2), "TextureDescription.layers"},
        {shaped(Shape::Texture3D, 257, 8, 8), "TextureDescription.width"},
        {shaped(Shape::Texture3D, 8, 257, 8), "TextureDescription.height"},
        {shaped(Shape::Texture3D, 8, 8, 257), "TextureDescription.depth"},
        {shaped(Shape::Texture3D, 8, 8, 0), "TextureDescription.depth"},
        {shaped(Shape::TextureCube, 16, 8, 1, 6), "TextureDescription.height"},
        {shaped(Shape::TextureCube, 16, 16, 1, 5), "TextureDescription.layers"},
        {shaped(Shape::TextureCube, 16, 16, 1, 12), "TextureDescription.layers"},
        {shaped(Shape::TextureCubeArray, 16, 16, 1, 8), "TextureDescription.layers"},
        {shaped(Shape::TextureCubeArray, 16, 8, 1, 6), "TextureDescription.height"},
        {shaped(Shape::Texture2DArray, 8, 8, 1, 0), "TextureDescription.layers"},
        {shaped(Shape::Texture2DArray, 8, 8, 1, 257), "TextureDescription.layers"},
        {shaped(Shape::Texture2DArray, 4096, 4096, 1, 17), "TextureDescription.layers"},
        {shaped(static_cast<TextureDimension>(7), 8, 8), "TextureDescription.dimension"},
    };
    for (size_t i = 0; i < cases.size(); ++i)
    {
        SCOPED_TRACE(i);
        expectInvalidNaming(validate(cases[i].description), cases[i].field);
    }
}

TEST(TextureBytes, IsFourBytesForEveryPixelOfEverySliceAndLayer)
{
    EXPECT_EQ(textureBytes(TextureDescription{4, 2}), 32u);
    EXPECT_EQ(textureBytes(shaped(TextureDimension::Texture3D, 4, 2, 3)), 96u);
    EXPECT_EQ(textureBytes(shaped(TextureDimension::Texture2DArray, 4, 2, 1, 5)), 160u);
    // Past 32 bits.
    EXPECT_EQ(textureBytes(shaped(TextureDimension::Texture2DArray, 4096, 4096, 1, 256)), 17179869184ull);
}

TEST(BindGroupLayoutDimension, OnlyASampledTextureHasOneOtherThanTheDefault)
{
    for (const BindingKind kind : {BindingKind::UniformBuffer, BindingKind::Sampler, BindingKind::StorageBuffer,
                                   BindingKind::TexelBuffer})
    {
        SCOPED_TRACE(static_cast<int>(kind));
        GraphicsPipelineDescription pipeline = validPipeline();
        pipeline.groups[0] = BindGroupLayout{{{3, kind, 1, TextureDimension::Texture3D}}};
        expectInvalidNaming(validate(pipeline), "binding 3");
        expectInvalidNaming(validate(BindGroupDescription{pipeline.groups[0], {}}), "binding 3");
    }
    GraphicsPipelineDescription pipeline = validPipeline();
    pipeline.groups[0] = BindGroupLayout{{{3, BindingKind::SampledTexture, 1, TextureDimension::Texture3D}}};
    EXPECT_TRUE(validate(pipeline).has_value());
    EXPECT_NE((LayoutBinding{0, BindingKind::SampledTexture}),
              (LayoutBinding{0, BindingKind::SampledTexture, 1, TextureDimension::Texture3D}));
}

namespace
{
    // A layout of count bindings of one kind, numbered from first.
    BindGroupLayout layoutOf(const BindingKind kind, const uint32_t count, const uint32_t first = 0)
    {
        BindGroupLayout layout;
        for (uint32_t i = 0; i < count; ++i)
        {
            layout.bindings.push_back({first + i, kind});
        }
        return layout;
    }

    // The Material layout the fake device tests use: a texture at 0 and a sampler at 1.
    BindGroupLayout textureAndSampler()
    {
        return BindGroupLayout{{{0, BindingKind::SampledTexture}, {1, BindingKind::Sampler}}};
    }
} // namespace

TEST(BindingSlot, SlotsAreTheirSetNumbersAndThereAreThree)
{
    EXPECT_EQ(static_cast<uint32_t>(BindingSlot::Frame), 0u);
    EXPECT_EQ(static_cast<uint32_t>(BindingSlot::Pass), 1u);
    EXPECT_EQ(static_cast<uint32_t>(BindingSlot::Material), 2u);
    EXPECT_EQ(kBindingSlotCount, 3u);
}

TEST(BindGroupLayout, ComparesItsBindingsInOrder)
{
    EXPECT_EQ((LayoutBinding{0, BindingKind::Sampler}), (LayoutBinding{0, BindingKind::Sampler}));
    EXPECT_NE((LayoutBinding{0, BindingKind::Sampler}), (LayoutBinding{1, BindingKind::Sampler}));
    EXPECT_NE((LayoutBinding{0, BindingKind::Sampler}), (LayoutBinding{0, BindingKind::SampledTexture}));
    EXPECT_EQ(textureAndSampler(), textureAndSampler());
    EXPECT_NE(textureAndSampler(), BindGroupLayout{});
    EXPECT_NE(textureAndSampler(), layoutOf(BindingKind::SampledTexture, 2));
}

TEST(GraphicsPipelineDescription, GroupsAreEmptyAndThereAreNoPushConstantsByDefault)
{
    const GraphicsPipelineDescription description;
    ASSERT_EQ(description.groups.size(), 3u);
    for (const BindGroupLayout &layout : description.groups)
    {
        EXPECT_TRUE(layout.bindings.empty());
    }
    EXPECT_EQ(description.pushConstantSize, 0u);
}

TEST(GraphicsPipelineDescription, DuplicateBindingNumberInAGroupLayoutIsInvalidNamingTheGroup)
{
    GraphicsPipelineDescription description = validPipeline();
    description.groups[2] = BindGroupLayout{{{0, BindingKind::SampledTexture}, {0, BindingKind::Sampler}}};
    expectInvalidNaming(validate(description), "groups[2].bindings[1].binding");

    // The same number in different slots is not a duplicate.
    description.groups[2] = textureAndSampler();
    description.groups[0] = layoutOf(BindingKind::UniformBuffer, 1);
    EXPECT_TRUE(validate(description).has_value());
}

TEST(GraphicsPipelineDescription, PushConstantSizeIsAMultipleOf4UpTo128)
{
    GraphicsPipelineDescription description = validPipeline();
    for (const uint32_t size : {4u, 8u, 128u})
    {
        description.pushConstantSize = size;
        EXPECT_TRUE(validate(description).has_value()) << size;
    }
    for (const uint32_t size : {2u, 6u, 132u, 256u})
    {
        description.pushConstantSize = size;
        expectInvalidNaming(validate(description), "pushConstantSize");
    }
}

TEST(GraphicsPipelineDescription, AtMost12UniformBuffersAcrossTheLayouts)
{
    GraphicsPipelineDescription description = validPipeline();
    description.groups[0] = layoutOf(BindingKind::UniformBuffer, 6);
    description.groups[1] = layoutOf(BindingKind::UniformBuffer, 4);
    description.groups[2] = layoutOf(BindingKind::UniformBuffer, 2);
    EXPECT_TRUE(validate(description).has_value());

    description.groups[2] = layoutOf(BindingKind::UniformBuffer, 3);
    expectInvalidNaming(validate(description), "UniformBuffer");
}

TEST(GraphicsPipelineDescription, AtMost16SampledTexturesAndSamplersAcrossTheLayouts)
{
    GraphicsPipelineDescription description = validPipeline();
    description.groups[1] = layoutOf(BindingKind::SampledTexture, 8);
    description.groups[2] = layoutOf(BindingKind::SampledTexture, 8);
    EXPECT_TRUE(validate(description).has_value());
    description.groups[0] = layoutOf(BindingKind::SampledTexture, 1);
    expectInvalidNaming(validate(description), "SampledTexture");

    description = validPipeline();
    description.groups[1] = layoutOf(BindingKind::Sampler, 8);
    description.groups[2] = layoutOf(BindingKind::Sampler, 8);
    EXPECT_TRUE(validate(description).has_value());
    description.groups[0] = layoutOf(BindingKind::Sampler, 1);
    expectInvalidNaming(validate(description), "Sampler");
}

TEST(BindGroupDescription, AnEntryOfTheRightKindForEachBindingIsValid)
{
    const BindGroupDescription description{
        BindGroupLayout{{{0, BindingKind::UniformBuffer}, {1, BindingKind::SampledTexture}, {2, BindingKind::Sampler}}},
        {{2, SamplerHandle{0, 1}}, {0, BufferHandle{0, 1}}, {1, TextureHandle{0, 1}}}};
    EXPECT_TRUE(validate(description).has_value());
    EXPECT_TRUE(validate(BindGroupDescription{}).has_value());
}

TEST(BindGroupDescription, AnEntryOfTheWrongKindIsInvalidNamingTheBinding)
{
    const BindGroupDescription description{layoutOf(BindingKind::SampledTexture, 1), {{0, SamplerHandle{0, 1}}}};
    expectInvalidNaming(validate(description), "binding 0");
}

TEST(BindGroupDescription, ABufferRangeFillsAUniformBufferBindingAndNoOther)
{
    const BufferRange range{BufferHandle{0, 1}, 256, 16};
    EXPECT_TRUE(validate(BindGroupDescription{layoutOf(BindingKind::UniformBuffer, 1), {{0, range}}}).has_value());
    expectInvalidNaming(validate(BindGroupDescription{layoutOf(BindingKind::SampledTexture, 1), {{0, range}}}),
                        "binding 0");
    expectInvalidNaming(validate(BindGroupDescription{layoutOf(BindingKind::Sampler, 1), {{0, range}}}), "binding 0");
}

TEST(BindGroupDescription, ABufferRangeOfSize0IsInvalidNamingTheBinding)
{
    const BindGroupDescription description{layoutOf(BindingKind::UniformBuffer, 1, 3),
                                           {{3, BufferRange{BufferHandle{0, 1}, 0, 0}}}};
    expectInvalidNaming(validate(description), "binding 3");
}

TEST(BufferRange, DefaultsToNoBytesAtOffset0AndComparesByValue)
{
    EXPECT_EQ(BufferRange{}.offset, 0u);
    EXPECT_EQ(BufferRange{}.size, 0u);
    const BufferRange range{BufferHandle{0, 1}, 256, 16};
    EXPECT_EQ(range, (BufferRange{BufferHandle{0, 1}, 256, 16}));
    EXPECT_NE(range, (BufferRange{BufferHandle{1, 1}, 256, 16}));
    EXPECT_NE(range, (BufferRange{BufferHandle{0, 1}, 0, 16}));
    EXPECT_NE(range, (BufferRange{BufferHandle{0, 1}, 256, 32}));
}

TEST(BindGroupEntry, ABufferHandleIsHeldAsTheWholeBuffer)
{
    const BindGroupEntry entry{0, BufferHandle{0, 1}};
    EXPECT_TRUE(std::holds_alternative<BufferHandle>(entry.resource));
}

TEST(BindGroupDescription, ALayoutBindingWithNoEntryIsInvalidNamingTheBinding)
{
    const BindGroupDescription description{textureAndSampler(), {{0, TextureHandle{0, 1}}}};
    expectInvalidNaming(validate(description), "binding 1");
}

TEST(BindGroupDescription, AnEntryForABindingNotInTheLayoutIsInvalidNamingTheBinding)
{
    const BindGroupDescription description{
        layoutOf(BindingKind::Sampler, 1), {{0, SamplerHandle{0, 1}}, {5, SamplerHandle{0, 1}}}};
    expectInvalidNaming(validate(description), "binding 5");
}

TEST(BindGroupDescription, TwoEntriesForOneBindingAreInvalidNamingTheBinding)
{
    const BindGroupDescription description{
        textureAndSampler(), {{0, TextureHandle{0, 1}}, {1, SamplerHandle{0, 1}}, {1, SamplerHandle{1, 1}}}};
    expectInvalidNaming(validate(description), "binding 1");
}

TEST(BindGroupDescription, DuplicateBindingNumberInTheLayoutIsInvalid)
{
    const BindGroupDescription description{
        BindGroupLayout{{{0, BindingKind::Sampler}, {0, BindingKind::Sampler}}}, {{0, SamplerHandle{0, 1}}}};
    expectInvalidNaming(validate(description), "layout.bindings[1].binding");
}

TEST(BindGroupDescription, ALayoutPastAKindsLimitIsInvalidNamingTheKind)
{
    BindGroupDescription description{layoutOf(BindingKind::UniformBuffer, 13), {}};
    for (uint32_t binding = 0; binding < 13; ++binding)
    {
        description.entries.push_back({binding, BufferHandle{binding, 1}});
    }
    expectInvalidNaming(validate(description), "UniformBuffer");
}

namespace
{
    // A layout of one array binding, at binding 0.
    BindGroupLayout arrayOf(const BindingKind kind, const uint32_t count)
    {
        return BindGroupLayout{{{0, kind, count}}};
    }

    // A texel buffer of size bytes in the format.
    TexelBuffer texelsOf(const uint64_t size, const TexelFormat format = TexelFormat::R32G32B32A32Float)
    {
        return TexelBuffer{{BufferHandle{0, 1}, 0, size}, format};
    }
} // namespace

TEST(BufferDescription, StorageAndTexelAreUsagesOfTheirOwn)
{
    EXPECT_EQ(static_cast<uint32_t>(BufferUsage::Storage), 8u);
    EXPECT_EQ(static_cast<uint32_t>(BufferUsage::Texel), 16u);
    EXPECT_TRUE(validate(BufferDescription{16, BufferUsage::Storage}).has_value());
    EXPECT_TRUE(validate(BufferDescription{16, BufferUsage::Texel}).has_value());
}

TEST(LayoutBinding, CountsOneByDefaultAndComparesByIt)
{
    EXPECT_EQ((LayoutBinding{0, BindingKind::Sampler}.count), 1u);
    EXPECT_EQ((BindGroupEntry{0, SamplerHandle{0, 1}}.element), 0u);
    EXPECT_NE((LayoutBinding{0, BindingKind::Sampler, 2}), (LayoutBinding{0, BindingKind::Sampler}));
}

TEST(TexelSize, IsTheBytesOfATexelOfEachFormat)
{
    EXPECT_EQ(texelSize(TexelFormat::R8G8B8A8Unorm), 4u);
    EXPECT_EQ(texelSize(TexelFormat::R16G16B16A16Float), 8u);
    EXPECT_EQ(texelSize(TexelFormat::R32Uint), 4u);
    EXPECT_EQ(texelSize(TexelFormat::R32Float), 4u);
    EXPECT_EQ(texelSize(TexelFormat::R32G32B32A32Float), 16u);
    EXPECT_EQ(texelSize(static_cast<TexelFormat>(99)), 0u);
}

TEST(TexelBuffer, DefaultsToFourFloatsAndComparesByValue)
{
    EXPECT_EQ(TexelBuffer{}.format, TexelFormat::R32G32B32A32Float);
    EXPECT_EQ(texelsOf(16), texelsOf(16));
    EXPECT_NE(texelsOf(16), texelsOf(32));
    EXPECT_NE(texelsOf(16), texelsOf(16, TexelFormat::R32Float));
    EXPECT_EQ(kMaxStorageRange, 134217728u);
    EXPECT_EQ(kMaxTexels, 65536u);
}

TEST(GraphicsPipelineDescription, ElementLimitsCountEveryElementAcrossTheLayouts)
{
    GraphicsPipelineDescription description = validPipeline();
    description.groups[0] = arrayOf(BindingKind::StorageBuffer, 2);
    description.groups[1] = arrayOf(BindingKind::StorageBuffer, 2);
    EXPECT_TRUE(validate(description).has_value());
    description.groups[2] = arrayOf(BindingKind::StorageBuffer, 1);
    expectInvalidNaming(validate(description), "StorageBuffer");

    description = validPipeline();
    description.groups[0] = arrayOf(BindingKind::SampledTexture, 10);
    description.groups[1] = arrayOf(BindingKind::TexelBuffer, 7);
    expectInvalidNaming(validate(description), "SampledTexture and TexelBuffer");

    description.groups[0] = arrayOf(BindingKind::SampledTexture, 9);
    description.groups[2] = arrayOf(BindingKind::StorageBuffer, 4);
    EXPECT_TRUE(validate(description).has_value());

    description = validPipeline();
    description.groups[0] = arrayOf(BindingKind::Sampler, 17);
    expectInvalidNaming(validate(description), "Sampler");
}

TEST(GraphicsPipelineDescription, AUniformBufferOfCount2AndACountOf0AreInvalidNamingTheBinding)
{
    GraphicsPipelineDescription description = validPipeline();
    description.groups[1] = BindGroupLayout{{{3, BindingKind::UniformBuffer, 2}}};
    expectInvalidNaming(validate(description), "binding 3");
    description.groups[1] = BindGroupLayout{{{4, BindingKind::Sampler, 0}}};
    expectInvalidNaming(validate(description), "binding 4");
}

TEST(BindGroupDescription, AnArrayTakesExactlyOneEntryForEachElement)
{
    const BindGroupLayout layout = arrayOf(BindingKind::SampledTexture, 2);
    const TextureHandle texture{0, 1};
    EXPECT_TRUE(validate(BindGroupDescription{layout, {{0, texture, 1}, {0, texture, 0}}}).has_value());

    expectInvalidNaming(validate(BindGroupDescription{layout, {{0, texture, 0}}}), "binding 0 element 1");
    expectInvalidNaming(validate(BindGroupDescription{layout, {{0, texture, 0}, {0, texture, 0}}}),
                        "binding 0 element 0");
    expectInvalidNaming(
        validate(BindGroupDescription{layout, {{0, texture, 0}, {0, texture, 1}, {0, texture, 2}}}),
        "binding 0 element 2");
}

TEST(BindGroupDescription, AnElementOfABindingThatIsNoArrayIsInvalidNamingTheBinding)
{
    const BindGroupDescription description{arrayOf(BindingKind::Sampler, 1), {{0, SamplerHandle{0, 1}, 1}}};
    expectInvalidNaming(validate(description), "binding 0");
}

TEST(BindGroupDescription, ALayoutsCountRulesHoldForAGroupToo)
{
    expectInvalidNaming(validate(BindGroupDescription{arrayOf(BindingKind::UniformBuffer, 2),
                                                      {{0, BufferHandle{0, 1}, 0}, {0, BufferHandle{0, 1}, 1}}}),
                        "binding 0");
    expectInvalidNaming(validate(BindGroupDescription{arrayOf(BindingKind::Sampler, 0), {}}), "binding 0");
    expectInvalidNaming(validate(BindGroupDescription{arrayOf(BindingKind::StorageBuffer, 5), {}}), "StorageBuffer");
}

TEST(BindGroupDescription, EachResourceFillsOnlyItsKinds)
{
    const std::array<BindingKind, 5> kinds = {BindingKind::UniformBuffer, BindingKind::SampledTexture,
                                              BindingKind::Sampler, BindingKind::StorageBuffer,
                                              BindingKind::TexelBuffer};
    struct Case
    {
        BoundResource resource;
        std::array<bool, 5> fits; // as kinds
    };
    const std::array<Case, 5> cases = {{
        {BufferHandle{0, 1}, {true, false, false, true, false}},
        {BufferRange{BufferHandle{0, 1}, 0, 16}, {true, false, false, true, false}},
        {texelsOf(16), {false, false, false, false, true}},
        {TextureHandle{0, 1}, {false, true, false, false, false}},
        {SamplerHandle{0, 1}, {false, false, true, false, false}},
    }};
    for (size_t i = 0; i < cases.size(); ++i)
    {
        for (size_t k = 0; k < kinds.size(); ++k)
        {
            SCOPED_TRACE(std::to_string(i) + ", " + std::to_string(k));
            const auto valid = validate(BindGroupDescription{arrayOf(kinds[k], 1), {{0, cases[i].resource}}});
            if (cases[i].fits[k])
            {
                EXPECT_TRUE(valid.has_value());
            }
            else
            {
                expectInvalidNaming(valid, "binding 0");
            }
        }
    }
}

TEST(BindGroupDescription, ATexelBufferHoldsWholeTexelsUpTo65536)
{
    const BindGroupLayout layout = arrayOf(BindingKind::TexelBuffer, 1);
    const auto check = [&](const TexelBuffer &texels) {
        return validate(BindGroupDescription{layout, {{0, texels}}});
    };
    expectInvalidNaming(check(texelsOf(24)), "binding 0");
    expectInvalidNaming(check(texelsOf(65537 * 16)), "binding 0");
    expectInvalidNaming(check(texelsOf(0)), "binding 0");
    expectInvalidNaming(check(texelsOf(16, static_cast<TexelFormat>(99))), "binding 0");
    EXPECT_TRUE(check(texelsOf(65536 * 16)).has_value());
    EXPECT_TRUE(check(texelsOf(24, TexelFormat::R16G16B16A16Float)).has_value());
}

namespace
{
    constexpr uint32_t kAlignment = 256;

    // The check of an entry at binding 3 of the kind, for the resource and what was found for its handle.
    std::expected<void, ngen::Error> checkEntry(const BindingKind kind, const BoundResource &resource,
                                                const BoundDescription &found)
    {
        return validate(BindGroupEntry{3, resource}, LayoutBinding{3, kind}, found, kAlignment);
    }
} // namespace

TEST(BindGroupEntryCheck, ANullOrStaleHandleIsInvalidNamingTheBindingAndTheHandlesType)
{
    struct Case
    {
        BindingKind kind;
        BoundResource resource;
        std::string handle;
    };
    const std::array<Case, 5> cases = {{
        {BindingKind::UniformBuffer, BufferHandle{}, "BufferHandle"},
        {BindingKind::UniformBuffer, BufferRange{BufferHandle{}, 0, 16}, "BufferHandle"},
        {BindingKind::TexelBuffer, TexelBuffer{{BufferHandle{}, 0, 16}}, "BufferHandle"},
        {BindingKind::SampledTexture, TextureHandle{}, "TextureHandle"},
        {BindingKind::Sampler, SamplerHandle{}, "SamplerHandle"},
    }};
    for (size_t i = 0; i < cases.size(); ++i)
    {
        SCOPED_TRACE(i);
        const auto valid = checkEntry(cases[i].kind, cases[i].resource, std::monostate{});
        expectInvalidNaming(valid, "binding 3");
        expectInvalidNaming(valid, "null or stale " + cases[i].handle);
    }
    EXPECT_TRUE(checkEntry(BindingKind::Sampler, SamplerHandle{0, 1}, SamplerDescription{}).has_value());
}

TEST(BindGroupEntryCheck, ABufferEntrysRangeIsAlignedAndInsideAUniformBuffer)
{
    const BufferHandle handle{0, 1};
    const BufferDescription buffer{1024, BufferUsage::Uniform};
    const auto check = [&](const BoundResource &resource) {
        return checkEntry(BindingKind::UniformBuffer, resource, buffer);
    };

    EXPECT_TRUE(check(handle).has_value());
    EXPECT_TRUE(check(BufferRange{handle, 256, 16}).has_value());
    EXPECT_TRUE(check(BufferRange{handle, 768, 256}).has_value());

    expectInvalidNaming(check(BufferRange{handle, 16, 16}), "binding 3");
    expectInvalidNaming(check(BufferRange{handle, 768, 257}), "binding 3");
    expectInvalidNaming(check(BufferRange{handle, std::numeric_limits<uint64_t>::max() - 255, 512}), "binding 3");
    expectInvalidNaming(checkEntry(BindingKind::UniformBuffer, BufferRange{handle, 256, 16},
                                   BufferDescription{1024, BufferUsage::Vertex}),
                        "binding 3");
}

TEST(BindGroupEntryCheck, ATexelBuffersRangeFollowsTheBufferRules)
{
    const BufferHandle handle{0, 1};
    const BufferDescription buffer{1024, BufferUsage::Texel};
    const auto check = [&](const uint64_t offset, const uint64_t size, const BufferDescription &found) {
        return checkEntry(BindingKind::TexelBuffer, TexelBuffer{{handle, offset, size}}, found);
    };

    EXPECT_TRUE(check(256, 768, buffer).has_value());
    expectInvalidNaming(check(16, 16, buffer), "bufferOffsetAlignment");
    expectInvalidNaming(check(768, 272, buffer), "past the end");
    expectInvalidNaming(check(0, 16, {1024, BufferUsage::Uniform}), "BufferUsage::Texel");
}

TEST(BindGroupEntryCheck, AStorageBuffersWholeBufferIsAtMostKMaxStorageRange)
{
    const BufferHandle handle{0, 1};
    EXPECT_TRUE(checkEntry(BindingKind::StorageBuffer, handle,
                           BufferDescription{kMaxStorageRange, BufferUsage::Storage})
                    .has_value());
    expectInvalidNaming(checkEntry(BindingKind::StorageBuffer, handle,
                                   BufferDescription{kMaxStorageRange + 256, BufferUsage::Storage}),
                        "kMaxStorageRange");
}

TEST(BindGroupEntryCheck, ATextureOfAnotherDimensionThanItsBindingIsInvalidNamingBoth)
{
    const auto valid = checkEntry(BindingKind::SampledTexture, TextureHandle{0, 1},
                                  shaped(TextureDimension::Texture2DArray, 8, 8));
    expectInvalidNaming(valid, "binding 3");
    expectInvalidNaming(valid, "Texture2D,");
    expectInvalidNaming(valid, "Texture2DArray");
    EXPECT_TRUE(checkEntry(BindingKind::SampledTexture, TextureHandle{0, 1},
                           shaped(TextureDimension::Texture2D, 8, 8))
                    .has_value());
}

TEST(RotateSize, AQuarterTurnExchangesWidthAndHeight)
{
    using ngen::platform::PixelSize;
    EXPECT_EQ(rotateSize({640, 480}, SurfaceTransform::Rotate90), (PixelSize{480, 640}));
    EXPECT_EQ(rotateSize({640, 480}, SurfaceTransform::Rotate270), (PixelSize{480, 640}));
}

TEST(RotateSize, IdentityAndRotate180LeaveTheSizeUnchanged)
{
    using ngen::platform::PixelSize;
    EXPECT_EQ(rotateSize({640, 480}, SurfaceTransform::Identity), (PixelSize{640, 480}));
    EXPECT_EQ(rotateSize({640, 480}, SurfaceTransform::Rotate180), (PixelSize{640, 480}));
}

TEST(RotateSize, RotatingTwiceByTheSameTransformRestoresTheSize)
{
    using ngen::platform::PixelSize;
    for (const SurfaceTransform transform : {SurfaceTransform::Identity, SurfaceTransform::Rotate90,
                                             SurfaceTransform::Rotate180, SurfaceTransform::Rotate270})
    {
        EXPECT_EQ(rotateSize(rotateSize({640, 480}, transform), transform), (PixelSize{640, 480}));
    }
}

namespace
{
    TextureDescription renderTarget(const TextureFormat format, const uint32_t sampleCount = 1,
                                    const uint32_t size = 8)
    {
        TextureDescription description{size, size, format};
        description.renderTarget = true;
        description.sampleCount = sampleCount;
        return description;
    }
} // namespace

TEST(TextureDescription, IsNoRenderTargetAndHasOneSampleByDefault)
{
    const TextureDescription description{4, 4};
    EXPECT_FALSE(description.renderTarget);
    EXPECT_EQ(description.sampleCount, 1u);
}

TEST(TextureFormatSize, IsTheBytesOfAPixelOfEachFormatAndNoneForDepth)
{
    EXPECT_EQ(texelSize(TextureFormat::R8G8B8A8Unorm), 4u);
    EXPECT_EQ(texelSize(TextureFormat::R8G8B8A8Srgb), 4u);
    EXPECT_EQ(texelSize(TextureFormat::R16G16B16A16Float), 8u);
    EXPECT_EQ(texelSize(TextureFormat::Depth), 0u);
    EXPECT_EQ(texelSize(static_cast<TextureFormat>(4)), 0u);
}

TEST(TextureBytes, FollowsTheFormatsTexelSize)
{
    EXPECT_EQ(textureBytes(TextureDescription{8, 4, TextureFormat::R16G16B16A16Float}), 256u);
    EXPECT_EQ(textureBytes(TextureDescription{8, 4, TextureFormat::Depth}), 0u);
}

TEST(TextureDescription, ARenderTargetOfEveryFormatAndSampleCountIsValid)
{
    for (const TextureFormat format : {TextureFormat::R8G8B8A8Unorm, TextureFormat::R8G8B8A8Srgb,
                                       TextureFormat::R16G16B16A16Float, TextureFormat::Depth})
    {
        for (const uint32_t samples : {1u, 2u, 4u, 8u})
        {
            EXPECT_TRUE(validate(renderTarget(format, samples)).has_value()) << samples;
        }
    }
    EXPECT_TRUE(validate(renderTarget(TextureFormat::R16G16B16A16Float, 4, 4096)).has_value());
    EXPECT_TRUE(validate(renderTarget(TextureFormat::Depth)).has_value());
}

TEST(TextureDescription, ARenderTargetThatIsNotATexture2DIsInvalidNamingRenderTarget)
{
    using Shape = TextureDimension;
    for (TextureDescription description :
         {shaped(Shape::Texture1D, 8, 1), shaped(Shape::Texture1DArray, 8, 1, 1, 2),
          shaped(Shape::Texture2DArray, 8, 8, 1, 2), shaped(Shape::Texture3D, 8, 8, 8),
          shaped(Shape::TextureCube, 8, 8, 1, 6), shaped(Shape::TextureCubeArray, 8, 8, 1, 6)})
    {
        description.renderTarget = true;
        expectInvalidNaming(validate(description), "TextureDescription.renderTarget");
    }
}

TEST(TextureDescription, ADepthTextureThatIsNoRenderTargetIsInvalidNamingFormat)
{
    expectInvalidNaming(validate(TextureDescription{8, 8, TextureFormat::Depth}), "TextureDescription.format");
}

TEST(TextureDescription, AFormatOutsideTheEnumIsInvalidNamingFormat)
{
    expectInvalidNaming(validate(TextureDescription{8, 8, static_cast<TextureFormat>(4)}),
                        "TextureDescription.format");
}

TEST(TextureDescription, ASampleCountNotAllowedIsInvalidNamingSampleCount)
{
    for (const uint32_t samples : {0u, 3u, 16u})
    {
        expectInvalidNaming(validate(renderTarget(TextureFormat::R8G8B8A8Unorm, samples)),
                            "TextureDescription.sampleCount");
    }
    TextureDescription ordinary{8, 8};
    ordinary.sampleCount = 4;
    expectInvalidNaming(validate(ordinary), "TextureDescription.sampleCount");
}

TEST(BindGroupEntryCheck, AMultisampledDepthTextureIsInvalidNamingTheBinding)
{
    const auto check = [](const TextureDescription &texture) {
        return checkEntry(BindingKind::SampledTexture, TextureHandle{0, 1}, texture);
    };
    for (const uint32_t samples : {2u, 4u, 8u})
    {
        expectInvalidNaming(check(renderTarget(TextureFormat::Depth, samples)), "binding 3");
    }
    EXPECT_TRUE(check(renderTarget(TextureFormat::Depth)).has_value());
    // A colour target of several samples is sampled as its resolved colour.
    EXPECT_TRUE(check(renderTarget(TextureFormat::R8G8B8A8Unorm, 4)).has_value());
}
