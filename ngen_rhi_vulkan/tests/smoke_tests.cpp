// Spec: rhi-vulkan, rhi-vulkan-rendering. Behaviour changes go through them.
// Real Vulkan with validation on and WindowSupport::None: the device never presents.
#include "bind_group.h"
#include "device_impl.h"
#include "device_resource_pools.h"
#include "render_pass_cache.h"
#include "test_support.h"
#include "vulkan_context.h"

#include <ngen/rhi/vulkan/vulkan_device.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <expected>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using ngen::ErrorCode;
using test_support::MessageLog;

namespace
{
    // A device started from the bytes of an earlier one's pipeline cache; none when they are empty.
    std::unique_ptr<Device> makeDeviceFrom(const MessageLog &log, const std::vector<std::byte> &pipelineCache)
    {
        DeviceDescription description{"ngen_rhi_vulkan_tests", true, log.sink()};
        description.pipelineCache = pipelineCache;
        auto device = VulkanDevice::create(description, WindowSupport::None);
        EXPECT_TRUE(device.has_value()) << (device.has_value() ? "" : device.error().message);
        return device.has_value() ? std::move(*device) : nullptr;
    }

    std::unique_ptr<Device> makeDevice(const MessageLog &log)
    {
        return makeDeviceFrom(log, {});
    }

    // The pipeline every pipeline cache test makes.
    void createTestPipeline(Device &device)
    {
        const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
        const auto shader = device.createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;
        const auto pipeline = device.createPipeline(test_support::testPipelineDescription(*shader));
        ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
    }

    // What pipelineCacheData gives after a device given no bytes has made the test pipeline.
    std::vector<std::byte> savedPipelineCache()
    {
        const MessageLog log;
        std::vector<std::byte> saved;
        if (const auto device = makeDevice(log); device != nullptr)
        {
            createTestPipeline(*device);
            saved = device->pipelineCacheData().value();
        }
        EXPECT_TRUE(log.messages().empty()) << "a device given no pipeline cache said: " << log.messages()[0].text;
        return saved;
    }
} // namespace

// Acceptance: creating the device, a 1 KB vertex buffer, writing 36 bytes, a shader from the test's Slang module
// and a pipeline using both entries, then destroying them and the device, sends no Warning or Error.
TEST(VulkanDeviceSmoke, CreatesAndDestroysResourcesWithNoValidationMessages)
{
    const MessageLog log;
    {
        auto device = makeDevice(log);
        ASSERT_NE(device, nullptr);

        const auto buffer = device->createBuffer({1024, BufferUsage::Vertex});
        ASSERT_TRUE(buffer.has_value()) << buffer.error().message;
        const std::vector<std::byte> vertices = test_support::triangleVertices();
        ASSERT_EQ(vertices.size(), 36u);
        const auto written = device->writeBuffer(*buffer, 0, vertices);
        ASSERT_TRUE(written.has_value()) << written.error().message;

        const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
        const auto shader = device->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;

        const auto pipeline = device->createPipeline(test_support::testPipelineDescription(*shader));
        ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;

        device->destroy(*pipeline);
        device->destroy(*shader);
        device->destroy(*buffer);
    }
    EXPECT_EQ(log.problems(), "");
}

// Acceptance: a pipeline created for B8G8R8A8_UNORM, as SwapChainTarget is with no swap chain, and for
// R16G16B16A16_SFLOAT, each with 1 sample, has a variant for both and none for R8G8B8A8_UNORM or for
// R16G16B16A16_SFLOAT with 4; after variant of either it has that one too.
TEST(VulkanDeviceSmoke, APipelineHasTheVariantsItHasMade)
{
    const MessageLog log;
    {
        auto device = DeviceImpl::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink()},
                                         WindowSupport::None);
        ASSERT_TRUE(device.has_value()) << device.error().message;
        const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
        const auto shader = (*device)->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;
        GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
        description.targets = {SwapChainTarget{}, TextureTarget{TextureFormat::R16G16B16A16Float}};
        const auto handle = (*device)->createPipeline(description);
        ASSERT_TRUE(handle.has_value()) << handle.error().message;
        Pipeline *const pipeline = (*device)->resources().find(*handle);
        ASSERT_NE(pipeline, nullptr);

        constexpr AttachmentKind swapChain{VK_FORMAT_B8G8R8A8_UNORM, 1};
        constexpr AttachmentKind floats{VK_FORMAT_R16G16B16A16_SFLOAT, 1};
        constexpr AttachmentKind otherFormat{VK_FORMAT_R8G8B8A8_UNORM, 1};
        constexpr AttachmentKind otherCount{VK_FORMAT_R16G16B16A16_SFLOAT, 4};
        EXPECT_TRUE(pipeline->hasVariant(swapChain));
        EXPECT_TRUE(pipeline->hasVariant(floats));
        EXPECT_FALSE(pipeline->hasVariant(otherFormat));
        EXPECT_FALSE(pipeline->hasVariant(otherCount));

        const auto ofFormat = pipeline->variant((*device)->renderPasses(), otherFormat);
        ASSERT_TRUE(ofFormat.has_value()) << ofFormat.error().message;
        EXPECT_TRUE(pipeline->hasVariant(otherFormat));
        EXPECT_FALSE(pipeline->hasVariant(otherCount));
        const auto ofCount = pipeline->variant((*device)->renderPasses(), otherCount);
        ASSERT_TRUE(ofCount.has_value()) << ofCount.error().message;
        EXPECT_TRUE(pipeline->hasVariant(otherCount));
        EXPECT_TRUE(pipeline->hasVariant(swapChain));
        EXPECT_TRUE(pipeline->hasVariant(floats));

        // Each kind has a pipeline of its own, made once.
        const auto ofFloats = pipeline->variant((*device)->renderPasses(), floats);
        ASSERT_TRUE(ofFloats.has_value()) << ofFloats.error().message;
        EXPECT_NE(*ofFloats, *ofCount);
        EXPECT_EQ(pipeline->variant((*device)->renderPasses(), otherCount).value_or(VK_NULL_HANDLE), *ofCount);
    }
    EXPECT_EQ(log.problems(), "");
}

// SwapChainTarget's variant has the device's sample count, and a TextureTarget's its own; a pipeline that does not list
// the swap chain has no variant for it.
TEST(VulkanDeviceSmoke, APipelineIsMadeForEachOfItsTargetsAndNothingElse)
{
    const MessageLog log;
    {
        auto device = DeviceImpl::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink(), 4},
                                         WindowSupport::None);
        ASSERT_TRUE(device.has_value()) << device.error().message;
        ASSERT_EQ((*device)->sampleCount(), 4u);
        const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
        const auto shader = (*device)->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;

        struct Case
        {
            const char *name;
            std::vector<PipelineTarget> targets;
            std::vector<AttachmentKind> kinds;
        };
        const std::vector<Case> cases = {
            {"the swap chain", {SwapChainTarget{}}, {{VK_FORMAT_B8G8R8A8_UNORM, 4}}},
            {"a texture of each format",
             {TextureTarget{TextureFormat::R8G8B8A8Unorm}, TextureTarget{TextureFormat::R8G8B8A8Srgb, 4},
              TextureTarget{TextureFormat::R16G16B16A16Float}},
             {{VK_FORMAT_R8G8B8A8_UNORM, 1}, {VK_FORMAT_R8G8B8A8_SRGB, 4}, {VK_FORMAT_R16G16B16A16_SFLOAT, 1}}},
        };
        for (const Case &current : cases)
        {
            SCOPED_TRACE(current.name);
            GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
            description.targets = current.targets;
            const auto handle = (*device)->createPipeline(description);
            ASSERT_TRUE(handle.has_value()) << handle.error().message;
            const Pipeline *const pipeline = (*device)->resources().find(*handle);
            ASSERT_NE(pipeline, nullptr);
            for (const VkFormat format : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB,
                                          VK_FORMAT_R16G16B16A16_SFLOAT})
            {
                for (const uint32_t samples : {1u, 4u})
                {
                    const AttachmentKind kind{format, samples};
                    EXPECT_EQ(pipeline->hasVariant(kind),
                              std::ranges::find(current.kinds, kind) != current.kinds.end())
                        << "VkFormat " << format << " with " << samples;
                }
            }
        }
    }
    EXPECT_EQ(log.problems(), "");
}

// Acceptance: a pipeline whose targets are the swap chain and R16G16B16A16Float with 1 and with 4 samples is created and
// destroyed with no Warning or Error. Validation compares each variant's sample count with its render pass's.
TEST(VulkanDeviceSmoke, APipelineForTheSwapChainAndTexturesIsCreatedAndDestroyedWithNoValidationMessages)
{
    const MessageLog log;
    {
        auto device = makeDevice(log);
        ASSERT_NE(device, nullptr);
        const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
        const auto shader = device->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;
        GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
        description.targets = {SwapChainTarget{}, TextureTarget{TextureFormat::R16G16B16A16Float},
                               TextureTarget{TextureFormat::R16G16B16A16Float, 4}};
        description.alphaToCoverage = true;
        for (const DepthState depth : {DepthState{}, DepthState{true, true}})
        {
            description.depth = depth;
            const auto pipeline = device->createPipeline(description);
            ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
            device->destroy(*pipeline);
        }
    }
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, APipelineForATextureIsUnsupportedForTheSampleCountsCreateTextureRefuses)
{
    const MessageLog log;
    {
        auto device = makeDevice(log);
        ASSERT_NE(device, nullptr);
        const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
        const auto shader = device->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;
        for (const uint32_t samples : {1u, 2u, 4u, 8u})
        {
            SCOPED_TRACE(samples);
            TextureDescription texture{4, 4};
            texture.renderTarget = true;
            texture.sampleCount = samples;
            GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
            description.targets = {TextureTarget{texture.format, samples}};
            const auto pipeline = device->createPipeline(description);
            EXPECT_EQ(pipeline.has_value(), device->createTexture(texture).has_value());
            if (!pipeline)
            {
                EXPECT_EQ(pipeline.error().code, ErrorCode::Unsupported) << pipeline.error().message;
            }
        }
    }
    EXPECT_EQ(log.problems(), "");
}

// Acceptance: writeBuffer of 2 KB into the 1 KB buffer returns InvalidArgument.
TEST(VulkanDeviceSmoke, WriteBufferPastTheEndIsInvalidArgument)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    const auto buffer = device->createBuffer({1024, BufferUsage::Vertex});
    ASSERT_TRUE(buffer.has_value());
    const std::vector<std::byte> data(2048);
    const auto written = device->writeBuffer(*buffer, 0, data);
    ASSERT_FALSE(written.has_value());
    EXPECT_EQ(written.error().code, ErrorCode::InvalidArgument);

    // An offset that leaves too little room is past the end too; exactly filling the buffer is not.
    const auto offsetWrite = device->writeBuffer(*buffer, 1000, std::span(data).first(100));
    ASSERT_FALSE(offsetWrite.has_value());
    EXPECT_EQ(offsetWrite.error().code, ErrorCode::InvalidArgument);
    EXPECT_TRUE(device->writeBuffer(*buffer, 1000, std::span(data).first(24)).has_value());
}

// Acceptance: with WindowSupport::None, attachWindow returns Unsupported.
TEST(VulkanDeviceSmoke, AttachWindowIsUnsupported)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    const auto attached = device->attachWindow(ngen::platform::Win32Handles{nullptr, nullptr}, {640, 480});
    ASSERT_FALSE(attached.has_value());
    EXPECT_EQ(attached.error().code, ErrorCode::Unsupported);
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, MissingValidationLayerIsUnsupportedNamingTheLayer)
{
    // The context is asked for a validation layer no machine has installed, so the check does not depend on
    // which layers this machine has, or on loader environment variables.
    constexpr const char *missingLayer = "VK_LAYER_NGEN_not_installed";
    const MessageLog log;
    const auto context = VulkanContext::create("ngen_rhi_vulkan_tests", true, false, log.sink(), 1, missingLayer);
    ASSERT_FALSE(context.has_value());
    EXPECT_EQ(context.error().code, ErrorCode::Unsupported);
    EXPECT_NE(context.error().message.find(missingLayer), std::string::npos) << context.error().message;
    EXPECT_NE(context.error().message.find("missing"), std::string::npos) << context.error().message;
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, ValidationRequestsTheKhronosLayer)
{
    // The layer VulkanDevice::create enables when validation is requested.
    EXPECT_STREQ(kValidationLayer, "VK_LAYER_KHRONOS_validation");
}

TEST(VulkanDeviceSmoke, WithoutValidationTheDeviceIsCreated)
{
    const MessageLog log;
    auto device =
        VulkanDevice::create(DeviceDescription{"ngen_rhi_vulkan_tests", false, log.sink()}, WindowSupport::None);
    ASSERT_TRUE(device.has_value()) << device.error().message;
}

TEST(VulkanDeviceSmoke, ASampleCountOtherThan1Or2Or4Or8IsInvalidArgumentNamingIt)
{
    const MessageLog log;
    for (const uint32_t sampleCount : {0u, 3u, 5u, 16u})
    {
        const auto device = VulkanDevice::create(
            DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink(), sampleCount}, WindowSupport::None);
        ASSERT_FALSE(device.has_value()) << sampleCount;
        EXPECT_EQ(device.error().code, ErrorCode::InvalidArgument) << sampleCount;
        EXPECT_NE(device.error().message.find("sampleCount is " + std::to_string(sampleCount)), std::string::npos)
            << device.error().message;
    }
    EXPECT_EQ(log.problems(), "");
}

// The device's count is the largest its GPU supports for colour and depth attachments that is not above the one
// asked for; every Vulkan device supports 1 and 4.
TEST(VulkanDeviceSmoke, TheSampleCountIsTheLargestSupportedNotAboveTheOneAskedFor)
{
    const MessageLog log;
    VkSampleCountFlags supported = 0;
    {
        const auto context = VulkanContext::create("ngen_rhi_vulkan_tests", false, false, log.sink());
        ASSERT_TRUE(context.has_value()) << context.error().message;
        EXPECT_EQ((*context)->sampleCount(), 1u);
        const VkPhysicalDeviceLimits &limits = (*context)->limits();
        supported = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts;
    }

    const auto countFor = [&log](const uint32_t requested) {
        const auto device = VulkanDevice::create(
            DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink(), requested}, WindowSupport::None);
        EXPECT_TRUE(device.has_value()) << (device.has_value() ? "" : device.error().message);
        return device.has_value() ? (*device)->sampleCount() : 0;
    };
    EXPECT_EQ(makeDevice(log)->sampleCount(), 1u); // a description that names none
    EXPECT_EQ(countFor(1), 1u);
    EXPECT_EQ(countFor(2), (supported & VK_SAMPLE_COUNT_2_BIT) != 0 ? 2u : 1u);
    EXPECT_EQ(countFor(4), 4u);
    EXPECT_EQ(countFor(8), (supported & VK_SAMPLE_COUNT_8_BIT) != 0 ? 8u : 4u);
    EXPECT_EQ(log.problems(), "");
}

// Every combination of load and store ops, with and without depth, makes a valid render pass at one sample and at
// four, and of each format, all from one cache, and a pass is made once.
TEST(VulkanDeviceSmoke, TheRenderPassCacheMakesAValidPassForEveryCombinationOfOpsAtEachSampleCount)
{
    const MessageLog log;
    {
        const auto context = VulkanContext::create("ngen_rhi_vulkan_tests", true, false, log.sink());
        ASSERT_TRUE(context.has_value()) << context.error().message;
        RenderPassCache cache((*context)->device(), toVulkan((*context)->depthFormat()));
        std::set<VkRenderPass> passes;
        size_t combinations = 0;
        constexpr std::array<AttachmentKind, 4> kinds = {{{VK_FORMAT_B8G8R8A8_UNORM, 1},
                                                          {VK_FORMAT_B8G8R8A8_UNORM, 4},
                                                          {VK_FORMAT_R16G16B16A16_SFLOAT, 1},
                                                          {VK_FORMAT_R16G16B16A16_SFLOAT, 4}}};
        for (const AttachmentKind kind : kinds)
        {
            for (const LoadOp load : {LoadOp::Load, LoadOp::Clear, LoadOp::DontCare})
            {
                for (const StoreOp store : {StoreOp::Store, StoreOp::DontCare})
                {
                    for (const std::optional<DepthOps> depth :
                         {std::optional<DepthOps>(), std::optional<DepthOps>(DepthOps{load, store})})
                    {
                        const auto pass = cache.get(kind, load, store, depth);
                        ASSERT_TRUE(pass.has_value()) << pass.error().message;
                        EXPECT_EQ(cache.get(kind, load, store, depth).value_or(VK_NULL_HANDLE), *pass);
                        passes.insert(*pass);
                        ++combinations;
                    }
                }
            }
            const auto compatible = cache.compatible(kind, true);
            ASSERT_TRUE(compatible.has_value()) << compatible.error().message;
            constexpr DepthOps clearAndStore{LoadOp::Clear, StoreOp::Store};
            EXPECT_EQ(*compatible,
                      cache.get(kind, LoadOp::Clear, StoreOp::Store, clearAndStore).value_or(VK_NULL_HANDLE));
        }
        // Each combination has a pass of its own.
        EXPECT_EQ(passes.size(), combinations);
    }
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, WithNoWindowBeginFrameReturnsNullptrAndThereIsNoSwapChain)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    const auto frame = device->beginFrame();
    ASSERT_TRUE(frame.has_value());
    EXPECT_EQ(*frame, nullptr);
    EXPECT_EQ(device->swapChainSize(), (ngen::platform::PixelSize{0, 0}));

    // Window events with no window attached are ignored, and onResumed is InvalidArgument.
    device->onResized({800, 600});
    device->onSuspended();
    const auto resumed = device->onResumed(ngen::platform::Win32Handles{nullptr, nullptr}, {800, 600});
    ASSERT_FALSE(resumed.has_value());
    EXPECT_EQ(resumed.error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(device->swapChainSize(), (ngen::platform::PixelSize{0, 0}));
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, EndFrameWithoutAFrameIsInvalidArgumentAndReportsAnError)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    const auto ended = device->endFrame();
    ASSERT_FALSE(ended.has_value());
    EXPECT_EQ(ended.error().code, ErrorCode::InvalidArgument);
    ASSERT_EQ(log.messages().size(), 1u);
    EXPECT_EQ(log.messages()[0].severity, Severity::Error);
}

TEST(VulkanDeviceSmoke, InvalidDescriptionsAreInvalidArgument)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    const auto noSize = device->createBuffer({0, BufferUsage::Vertex});
    ASSERT_FALSE(noSize.has_value());
    EXPECT_EQ(noSize.error().code, ErrorCode::InvalidArgument);

    const auto noCode = device->createShader({});
    ASSERT_FALSE(noCode.has_value());
    EXPECT_EQ(noCode.error().code, ErrorCode::InvalidArgument);

    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    const auto shader = device->createShader({code});
    ASSERT_TRUE(shader.has_value());
    GraphicsPipelineDescription badBinding = test_support::testPipelineDescription(*shader);
    badBinding.attributes[0].binding = 1;
    const auto pipeline = device->createPipeline(badBinding);
    ASSERT_FALSE(pipeline.has_value());
    EXPECT_EQ(pipeline.error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, BytecodeThatIsNotSpirvIsInvalidArgument)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    const std::vector<std::byte> oddSize(6, std::byte{0});
    const auto odd = device->createShader({oddSize});
    ASSERT_FALSE(odd.has_value());
    EXPECT_EQ(odd.error().code, ErrorCode::InvalidArgument);

    const std::vector<std::byte> noMagic(8, std::byte{0});
    const auto wrong = device->createShader({noMagic});
    ASSERT_FALSE(wrong.has_value());
    EXPECT_EQ(wrong.error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, PipelineNamingADestroyedShaderIsInvalidArgument)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
    const auto shader = device->createShader({code});
    ASSERT_TRUE(shader.has_value());
    device->destroy(*shader);

    const auto pipeline = device->createPipeline(test_support::testPipelineDescription(*shader));
    ASSERT_FALSE(pipeline.has_value());
    EXPECT_EQ(pipeline.error().code, ErrorCode::InvalidArgument);

    const auto null = device->createPipeline(test_support::testPipelineDescription(ShaderHandle{}));
    ASSERT_FALSE(null.has_value());
    EXPECT_EQ(null.error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, StaleAndNullHandlesAreIgnoredOrRejected)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    const auto buffer = device->createBuffer({64, BufferUsage::Vertex | BufferUsage::Uniform});
    ASSERT_TRUE(buffer.has_value());
    device->destroy(*buffer);
    device->destroy(*buffer);
    device->destroy(BufferHandle{});
    device->destroy(ShaderHandle{});
    device->destroy(PipelineHandle{});

    const std::vector<std::byte> data(4);
    const auto written = device->writeBuffer(*buffer, 0, data);
    ASSERT_FALSE(written.has_value());
    EXPECT_EQ(written.error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(log.problems(), "");
}

// DeviceResourcePools: a destroyed handle's resource is not found and not live, and destroying the device frees every
// resource, live or retired, bind groups before the descriptor pools, with no Warning or Error.
TEST(VulkanDeviceSmoke, TheDeviceFreesLiveAndRetiredResourcesWithNoValidationMessages)
{
    const MessageLog log;
    {
        auto device = DeviceImpl::create(DeviceDescription{"ngen_rhi_vulkan_tests", true, log.sink()},
                                         WindowSupport::None);
        ASSERT_TRUE(device.has_value()) << device.error().message;
        DeviceResourcePools &resources = (*device)->resources();

        const std::vector<std::byte> code = test_support::loadTestShader("test_textured");
        const auto shader = (*device)->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;

        // Two of everything: the first is destroyed, the second left alive for the device's destructor.
        struct Made
        {
            BufferHandle buffer;
            TextureHandle texture;
            SamplerHandle sampler;
            PipelineHandle pipeline;
            BindGroupHandle group;
        };
        std::vector<Made> made;
        for (int i = 0; i < 2; ++i)
        {
            const auto buffer = (*device)->createBuffer({256, BufferUsage::Uniform});
            ASSERT_TRUE(buffer.has_value()) << buffer.error().message;
            const auto texture = (*device)->createTexture({4, 4, TextureFormat::R8G8B8A8Unorm});
            ASSERT_TRUE(texture.has_value()) << texture.error().message;
            const auto sampler = (*device)->createSampler({});
            ASSERT_TRUE(sampler.has_value()) << sampler.error().message;
            const auto pipeline = (*device)->createPipeline(test_support::texturedPipelineDescription(*shader));
            ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
            const auto group = (*device)->createBindGroup(
                {test_support::texturedMaterialLayout(), {{0, *texture}, {1, *sampler}}});
            ASSERT_TRUE(group.has_value()) << group.error().message;
            made.push_back(Made{*buffer, *texture, *sampler, *pipeline, *group});
        }

        const Made &destroyed = made[0];
        (*device)->destroy(destroyed.group);
        (*device)->destroy(destroyed.pipeline);
        (*device)->destroy(destroyed.sampler);
        (*device)->destroy(destroyed.texture);
        (*device)->destroy(destroyed.buffer);

        EXPECT_EQ(resources.find(destroyed.buffer), nullptr);
        EXPECT_EQ(resources.find(destroyed.pipeline), nullptr);
        EXPECT_EQ(resources.find(destroyed.group), nullptr);
        EXPECT_FALSE(resources.isLive(destroyed.buffer));
        EXPECT_FALSE(resources.isLive(destroyed.texture));
        EXPECT_FALSE(resources.isLive(destroyed.sampler));

        const Made &kept = made[1];
        EXPECT_NE(resources.find(kept.buffer), nullptr);
        EXPECT_NE(resources.find(kept.pipeline), nullptr);
        EXPECT_NE(resources.find(kept.group), nullptr);
        EXPECT_TRUE(resources.isLive(kept.buffer));
        EXPECT_TRUE(resources.isLive(kept.texture));
        EXPECT_TRUE(resources.isLive(kept.sampler));

        const std::vector<std::byte> pixels(64);
        const auto stale = (*device)->writeTexture(destroyed.texture, pixels);
        ASSERT_FALSE(stale.has_value());
        EXPECT_EQ(stale.error().message, "writeTexture: the texture handle is null or stale");
        const auto shortWrite = (*device)->writeTexture(kept.texture, std::span(pixels).first(63));
        ASSERT_FALSE(shortWrite.has_value());
        EXPECT_EQ(shortWrite.error().message, "writeTexture: pixels is 63 bytes, but the texture's textureBytes is 64");
    }
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, EveryPipelineStateCreatesAValidPipeline)
{
    const MessageLog log;
    {
        auto device = makeDevice(log);
        ASSERT_NE(device, nullptr);
        const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
        const auto shader = device->createShader({code});
        ASSERT_TRUE(shader.has_value());

        GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
        description.bindings[0].perInstance = true;
        for (const Topology topology : {Topology::TriangleList, Topology::TriangleStrip, Topology::LineList})
        {
            for (const CullMode cull : {CullMode::None, CullMode::Front, CullMode::Back})
            {
                description.topology = topology;
                description.cull = cull;
                description.frontFace = cull == CullMode::Back ? FrontFace::Clockwise : FrontFace::CounterClockwise;
                const auto pipeline = device->createPipeline(description);
                ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
                device->destroy(*pipeline);
            }
        }

        // Line mode needs a device feature: it works where the device has it, and is Unsupported elsewhere.
        description.polygonMode = PolygonMode::Line;
        const auto lines = device->createPipeline(description);
        if (!lines.has_value())
        {
            EXPECT_EQ(lines.error().code, ErrorCode::Unsupported) << lines.error().message;
        }
    }
    EXPECT_EQ(log.problems(), "");
}

// Acceptance: a pipeline of each BlendMode is created with no Warning or Error.
TEST(VulkanDeviceSmoke, APipelineOfEachBlendModeIsCreatedWithNoValidationMessages)
{
    const MessageLog log;
    {
        auto device = makeDevice(log);
        ASSERT_NE(device, nullptr);
        const std::vector<std::byte> code = test_support::loadTestShader("test_triangle");
        const auto shader = device->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;

        GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
        for (const BlendMode blend : {BlendMode::Opaque, BlendMode::Alpha, BlendMode::Premultiplied,
                                      BlendMode::Additive, BlendMode::Multiply})
        {
            description.blend = blend;
            const auto pipeline = device->createPipeline(description);
            ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
            device->destroy(*pipeline);
        }
        device->destroy(*shader);
    }
    EXPECT_EQ(log.problems(), "");
}

// Acceptance: a pipeline whose fragment shader declares a uint, a float and a bool specialization constant and is
// given all three is created with no Warning or Error. So is one given only some, or one the shader does not declare.
TEST(VulkanDeviceSmoke, APipelineWithSpecializationConstantsIsCreatedWithNoValidationMessages)
{
    const MessageLog log;
    {
        auto device = makeDevice(log);
        ASSERT_NE(device, nullptr);
        const std::vector<std::byte> code = test_support::loadTestShader("test_constants");
        const auto shader = device->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;

        const std::vector<std::vector<ShaderConstant>> given = {
            {{0, 3}, {1, std::bit_cast<uint32_t>(0.5f)}, {2, 1}},
            {{1, std::bit_cast<uint32_t>(0.25f)}},
            {{0, 2}, {99, 1}},
        };
        GraphicsPipelineDescription description = test_support::testPipelineDescription(*shader);
        for (const std::vector<ShaderConstant> &constants : given)
        {
            description.fragment.constants = constants;
            const auto pipeline = device->createPipeline(description);
            ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
            device->destroy(*pipeline);
        }
        device->destroy(*shader);
    }
    EXPECT_EQ(log.problems(), "");
}

// Acceptance: creating a 4 x 4 R8G8B8A8Unorm texture and a 4 x 4 R8G8B8A8Srgb texture, writing 64 bytes to each,
// creating a sampler of each filter and address mode, then destroying them all and the device, sends no Warning
// or Error; a 63-byte writeTexture returns InvalidArgument.
TEST(VulkanDeviceSmoke, TexturesAndSamplersCreateWriteAndDestroyWithNoValidationMessages)
{
    const MessageLog log;
    {
        auto device = makeDevice(log);
        ASSERT_NE(device, nullptr);

        std::vector<TextureHandle> textures;
        const std::vector<std::byte> pixels(64, std::byte{0x7f});
        for (const TextureFormat format : {TextureFormat::R8G8B8A8Unorm, TextureFormat::R8G8B8A8Srgb})
        {
            const auto texture = device->createTexture({4, 4, format});
            ASSERT_TRUE(texture.has_value()) << texture.error().message;
            textures.push_back(*texture);

            const auto written = device->writeTexture(*texture, pixels);
            ASSERT_TRUE(written.has_value()) << written.error().message;
            // A second write checks the texture is back in its between-uploads layout.
            ASSERT_TRUE(device->writeTexture(*texture, pixels).has_value());

            const auto tooShort = device->writeTexture(*texture, std::span(pixels).first(63));
            ASSERT_FALSE(tooShort.has_value());
            EXPECT_EQ(tooShort.error().code, ErrorCode::InvalidArgument);
        }

        std::vector<SamplerHandle> samplers;
        for (const Filter filter : {Filter::Nearest, Filter::Linear})
        {
            for (const AddressMode mode : {AddressMode::ClampToEdge, AddressMode::Repeat})
            {
                const auto sampler = device->createSampler({filter, filter, mode, mode});
                ASSERT_TRUE(sampler.has_value()) << sampler.error().message;
                samplers.push_back(*sampler);
            }
        }

        for (const TextureHandle texture : textures)
        {
            device->destroy(texture);
        }
        for (const SamplerHandle sampler : samplers)
        {
            device->destroy(sampler);
        }
    }
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, InvalidTextureUsesAreInvalidArgument)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    for (const uint32_t width : {0u, 4097u})
    {
        const auto texture = device->createTexture({width, 4});
        ASSERT_FALSE(texture.has_value());
        EXPECT_EQ(texture.error().code, ErrorCode::InvalidArgument);
        EXPECT_NE(texture.error().message.find("width"), std::string::npos) << texture.error().message;
    }

    const std::vector<std::byte> pixels(64);
    const auto texture = device->createTexture({4, 4});
    ASSERT_TRUE(texture.has_value());
    const auto nullWrite = device->writeTexture(TextureHandle{}, pixels);
    ASSERT_FALSE(nullWrite.has_value());
    EXPECT_EQ(nullWrite.error().code, ErrorCode::InvalidArgument);
    device->destroy(*texture);
    const auto staleWrite = device->writeTexture(*texture, pixels);
    ASSERT_FALSE(staleWrite.has_value());
    EXPECT_EQ(staleWrite.error().code, ErrorCode::InvalidArgument);
    device->destroy(*texture);
    device->destroy(TextureHandle{});
    device->destroy(SamplerHandle{});
    EXPECT_EQ(log.problems(), "");
}

namespace
{
    // A texture, a sampler and a uniform buffer to make the textured shader's groups from.
    struct GroupResources
    {
        TextureHandle texture;
        SamplerHandle sampler;
        BufferHandle uniform;
    };

    GroupResources makeGroupResources(Device &device)
    {
        GroupResources resources;
        resources.texture = device.createTexture({4, 4}).value();
        resources.sampler = device.createSampler({}).value();
        resources.uniform = device.createBuffer({256, BufferUsage::Uniform}).value();
        return resources;
    }

    BindGroupDescription materialGroup(const GroupResources &resources)
    {
        return BindGroupDescription{test_support::texturedMaterialLayout(),
                                    {{0, resources.texture}, {1, resources.sampler}}};
    }
} // namespace

// A pipeline with groups in two slots and push constants, and groups of every kind, including more than one
// descriptor pool holds, create and destroy with no Warning or Error: pools are added as they fill, and freed sets
// are reused.
TEST(VulkanDeviceSmoke, BindGroupsAndTheirPipelineCreateAndDestroyWithNoValidationMessages)
{
    const MessageLog log;
    {
        auto device = makeDevice(log);
        ASSERT_NE(device, nullptr);

        const std::vector<std::byte> code = test_support::loadTestShader("test_textured");
        const auto shader = device->createShader({code});
        ASSERT_TRUE(shader.has_value()) << shader.error().message;
        const auto pipeline = device->createPipeline(test_support::texturedPipelineDescription(*shader));
        ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;

        const GroupResources resources = makeGroupResources(*device);
        const auto frame = device->createBindGroup(
            BindGroupDescription{test_support::texturedFrameLayout(), {{0, resources.uniform}}});
        ASSERT_TRUE(frame.has_value()) << frame.error().message;
        const auto empty = device->createBindGroup(BindGroupDescription{});
        ASSERT_TRUE(empty.has_value()) << empty.error().message;

        // 256 sets fit in a pool, so these need three pools.
        std::vector<BindGroupHandle> groups;
        for (int i = 0; i < 600; ++i)
        {
            const auto group = device->createBindGroup(materialGroup(resources));
            ASSERT_TRUE(group.has_value()) << i << ": " << group.error().message;
            groups.push_back(*group);
        }
        // Retired groups are freed by the next beginFrame (there is no frame in flight), and their sets reused.
        for (size_t i = 0; i < groups.size(); i += 2)
        {
            device->destroy(groups[i]);
        }
        EXPECT_EQ(device->beginFrame().value_or(nullptr), nullptr);
        for (int i = 0; i < 300; ++i)
        {
            const auto group = device->createBindGroup(materialGroup(resources));
            ASSERT_TRUE(group.has_value()) << i << ": " << group.error().message;
        }

        device->destroy(*frame);
        device->destroy(*pipeline);
        device->destroy(*shader);
    }
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, InvalidBindGroupsAreInvalidArgumentNamingTheBinding)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);
    const GroupResources resources = makeGroupResources(*device);

    const auto expectInvalidNamingBinding = [](const std::expected<BindGroupHandle, ngen::Error> &group,
                                               const std::string &binding) {
        ASSERT_FALSE(group.has_value());
        EXPECT_EQ(group.error().code, ErrorCode::InvalidArgument);
        EXPECT_NE(group.error().message.find(binding), std::string::npos) << group.error().message;
    };

    // A sampler given for a texture binding.
    expectInvalidNamingBinding(device->createBindGroup(BindGroupDescription{
                                   test_support::texturedMaterialLayout(), {{0, resources.sampler}, {1, resources.sampler}}}),
                               "binding 0");
    // Null and stale handles.
    expectInvalidNamingBinding(device->createBindGroup(BindGroupDescription{
                                   test_support::texturedMaterialLayout(), {{0, resources.texture}, {1, SamplerHandle{}}}}),
                               "binding 1");
    const auto stale = device->createTexture({4, 4}).value();
    device->destroy(stale);
    expectInvalidNamingBinding(device->createBindGroup(BindGroupDescription{
                                   test_support::texturedMaterialLayout(), {{0, stale}, {1, resources.sampler}}}),
                               "binding 0");
    // A buffer without BufferUsage::Uniform.
    const auto vertexOnly = device->createBuffer({256, BufferUsage::Vertex}).value();
    expectInvalidNamingBinding(
        device->createBindGroup(BindGroupDescription{test_support::texturedFrameLayout(), {{0, vertexOnly}}}),
        "binding 0");
    EXPECT_EQ(log.problems(), "");
}

// bufferOffsetAlignment() is the largest of the three offset alignment limits, so a power of two of at most 256, and a
// range that breaks it, ends past its buffer or lies in a buffer without BufferUsage::Uniform is refused.
TEST(VulkanDeviceSmoke, ABufferRangeMustBeAlignedInsideItsBufferAndOfAUniformBuffer)
{
    const MessageLog log;
    VkPhysicalDeviceLimits limits{};
    {
        const auto context = VulkanContext::create("ngen_rhi_vulkan_tests", false, false, log.sink());
        ASSERT_TRUE(context.has_value()) << context.error().message;
        limits = (*context)->limits();
    }
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);

    const uint32_t alignment = device->bufferOffsetAlignment();
    EXPECT_TRUE(std::has_single_bit(alignment)) << alignment;
    EXPECT_LE(alignment, 256u);
    EXPECT_EQ(alignment, std::max({limits.minUniformBufferOffsetAlignment, limits.minStorageBufferOffsetAlignment,
                                   limits.minTexelBufferOffsetAlignment}));

    const auto buffer = device->createBuffer({1024, BufferUsage::Uniform}).value();
    const auto create = [&](const BufferRange &range) {
        return device->createBindGroup(BindGroupDescription{test_support::texturedFrameLayout(), {{0, range}}});
    };
    const auto expectRefused = [&](const BufferRange &range) {
        const auto group = create(range);
        ASSERT_FALSE(group.has_value()) << range.offset << ", " << range.size;
        EXPECT_EQ(group.error().code, ErrorCode::InvalidArgument);
        EXPECT_NE(group.error().message.find("binding 0"), std::string::npos) << group.error().message;
    };
    EXPECT_TRUE(create({buffer, alignment, 16}).has_value());
    expectRefused({buffer, 1, 16});
    expectRefused({buffer, 0, 1025});
    expectRefused({buffer, 1024 - alignment, uint64_t{alignment} + 1});
    expectRefused({device->createBuffer({1024, BufferUsage::Vertex}).value(), 0, 16});
    EXPECT_EQ(log.problems(), "");
}

// Groups of storage and texel buffers, more than one descriptor pool holds of each, create and are freed with their
// views with no Warning or Error, in every texel format.
TEST(VulkanDeviceSmoke, StorageAndTexelBufferGroupsCreateAndDestroyWithNoValidationMessages)
{
    const MessageLog log;
    {
        auto device = makeDevice(log);
        ASSERT_NE(device, nullptr);
        const auto buffer = device->createBuffer({1024, BufferUsage::Storage | BufferUsage::Texel}).value();
        const BindGroupLayout layout{{{0, BindingKind::StorageBuffer, 2}, {1, BindingKind::TexelBuffer, 2}}};

        std::vector<BindGroupHandle> groups;
        for (const TexelFormat format : {TexelFormat::R8G8B8A8Unorm, TexelFormat::R16G16B16A16Float,
                                         TexelFormat::R32Uint, TexelFormat::R32Float, TexelFormat::R32G32B32A32Float})
        {
            const TexelBuffer texels{{buffer, 0, 64}, format};
            // 40 groups of 2 descriptors of each kind a time, so 400 of each in all.
            for (int i = 0; i < 40; ++i)
            {
                const auto group = device->createBindGroup(BindGroupDescription{
                    layout, {{0, buffer, 0}, {0, BufferRange{buffer, 0, 64}, 1}, {1, texels, 0}, {1, texels, 1}}});
                ASSERT_TRUE(group.has_value()) << i << ": " << group.error().message;
                groups.push_back(*group);
            }
        }
        for (const BindGroupHandle group : groups)
        {
            device->destroy(group);
        }
        EXPECT_EQ(device->beginFrame().value_or(nullptr), nullptr);
        device->destroy(buffer);
    }
    EXPECT_EQ(log.problems(), "");
}

TEST(VulkanDeviceSmoke, StorageAndTexelBuffersNeedTheirUsageAndAnAlignedRange)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);
    const auto uniform = device->createBuffer({1024, BufferUsage::Uniform}).value();
    const auto texel = device->createBuffer({1024, BufferUsage::Texel}).value();

    const auto expectRefused = [&](const BindingKind kind, const BoundResource &resource) {
        const auto group =
            device->createBindGroup(BindGroupDescription{BindGroupLayout{{{5, kind}}}, {{5, resource}}});
        ASSERT_FALSE(group.has_value());
        EXPECT_EQ(group.error().code, ErrorCode::InvalidArgument);
        EXPECT_NE(group.error().message.find("binding 5"), std::string::npos) << group.error().message;
    };
    expectRefused(BindingKind::StorageBuffer, uniform);
    expectRefused(BindingKind::TexelBuffer, TexelBuffer{{uniform, 0, 16}});
    // An offset of 1 is aligned only where the device's alignment is 1.
    if (device->bufferOffsetAlignment() > 1)
    {
        expectRefused(BindingKind::TexelBuffer, TexelBuffer{{texel, 1, 16}});
    }
    expectRefused(BindingKind::TexelBuffer, TexelBuffer{{texel, 0, 1040}});
    expectRefused(BindingKind::TexelBuffer, TexelBuffer{{BufferHandle{}, 0, 16}});
    EXPECT_EQ(log.problems(), "");
}

// A device with no window begins no frame.
TEST(VulkanDeviceSmoke, ADeviceThatHasBegunNoFrameCountsNone)
{
    const MessageLog log;
    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);
    EXPECT_EQ(device->beginFrame().value_or(nullptr), nullptr);
    device->waitIdle();
    EXPECT_EQ(device->framesBegun(), 0u);
    EXPECT_EQ(device->framesFinished(), 0u);
    EXPECT_EQ(log.problems(), "");
}

// A BufferHandle's descriptor covers the whole buffer, so a buffer larger than a uniform buffer descriptor may cover is
// rejected rather than left for validation to report; a range of it that fits is accepted.
TEST(VulkanDeviceSmoke, AUniformBufferPastMaxUniformBufferRangeIsInvalidArgumentNamingTheBinding)
{
    const MessageLog log;
    uint32_t maxRange = 0;
    {
        const auto context = VulkanContext::create("ngen_rhi_vulkan_tests", false, false, log.sink());
        ASSERT_TRUE(context.has_value()) << context.error().message;
        maxRange = (*context)->limits().maxUniformBufferRange;
    }
    if (maxRange > 64u * 1024u * 1024u)
    {
        GTEST_SKIP() << "maxUniformBufferRange is " << maxRange << ", too large a buffer to make for the test";
    }

    auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);
    const auto fits = device->createBuffer({maxRange, BufferUsage::Uniform}).value();
    EXPECT_TRUE(
        device->createBindGroup(BindGroupDescription{test_support::texturedFrameLayout(), {{0, fits}}}).has_value());

    const auto tooLarge = device->createBuffer({uint64_t{maxRange} + 4, BufferUsage::Uniform}).value();
    const auto group =
        device->createBindGroup(BindGroupDescription{test_support::texturedFrameLayout(), {{0, tooLarge}}});
    ASSERT_FALSE(group.has_value());
    EXPECT_EQ(group.error().code, ErrorCode::InvalidArgument);
    EXPECT_NE(group.error().message.find("binding 0"), std::string::npos) << group.error().message;

    const auto small = device->createBindGroup(
        BindGroupDescription{test_support::texturedFrameLayout(), {{0, BufferRange{tooLarge, 0, 16}}}});
    EXPECT_TRUE(small.has_value()) << (small.has_value() ? "" : small.error().message);
    const auto wide = device->createBindGroup(BindGroupDescription{
        test_support::texturedFrameLayout(), {{0, BufferRange{tooLarge, 0, uint64_t{maxRange} + 4}}}});
    ASSERT_FALSE(wide.has_value());
    EXPECT_EQ(wide.error().code, ErrorCode::InvalidArgument);
    EXPECT_NE(wide.error().message.find("binding 0"), std::string::npos) << wide.error().message;
    EXPECT_EQ(log.problems(), "");
}

// A VkDescriptorSetLayout is made once per distinct BindGroupLayout: equal layouts share one, different layouts
// (including the empty one) get their own.
TEST(VulkanDeviceSmoke, TheSetLayoutCacheMakesOneSetLayoutPerDistinctLayout)
{
    const MessageLog log;
    {
        const auto context = VulkanContext::create("ngen_rhi_vulkan_tests", true, false, log.sink());
        ASSERT_TRUE(context.has_value()) << context.error().message;
        SetLayoutCache cache((*context)->device());

        const auto material = cache.get(test_support::texturedMaterialLayout());
        ASSERT_TRUE(material.has_value()) << material.error().message;
        const auto again = cache.get(test_support::texturedMaterialLayout());
        ASSERT_TRUE(again.has_value()) << again.error().message;
        EXPECT_EQ(*again, *material);

        const auto frame = cache.get(test_support::texturedFrameLayout());
        ASSERT_TRUE(frame.has_value()) << frame.error().message;
        EXPECT_NE(*frame, *material);
        const auto empty = cache.get(BindGroupLayout{});
        ASSERT_TRUE(empty.has_value()) << empty.error().message;
        EXPECT_NE(*empty, *material);
        EXPECT_NE(*empty, *frame);
        EXPECT_EQ(cache.get(BindGroupLayout{}).value_or(VK_NULL_HANDLE), *empty);
    }
    EXPECT_EQ(log.problems(), "");
}

// The driver adds what it compiles to the device's cache, so its bytes grow when a pipeline is made.
TEST(VulkanDeviceSmoke, PipelinesAreMadeWithTheDevicesPipelineCache)
{
    const MessageLog log;
    const auto device = makeDevice(log);
    ASSERT_NE(device, nullptr);
    const std::vector<std::byte> empty = device->pipelineCacheData().value();
    ASSERT_NO_FATAL_FAILURE(createTestPipeline(*device));
    EXPECT_GT(device->pipelineCacheData().value().size(), empty.size());
    EXPECT_EQ(log.problems(), "");
}

// Acceptance: after creating a pipeline, pipelineCacheData() is not empty; a second device created with those bytes
// says it starts from them in one Info message, and creates the same pipeline with no Warning or Error.
TEST(VulkanDeviceSmoke, ADeviceGivenAnEarlierDevicesPipelineCacheStartsFromIt)
{
    const std::vector<std::byte> saved = savedPipelineCache();
    ASSERT_FALSE(saved.empty());

    const MessageLog log;
    {
        const auto device = makeDeviceFrom(log, saved);
        ASSERT_NE(device, nullptr);
        ASSERT_EQ(log.messages().size(), 1u);
        EXPECT_EQ(log.messages()[0].severity, Severity::Info);
        EXPECT_EQ(log.messages()[0].text,
                  "pipeline cache: starting from " + std::to_string(saved.size()) + " bytes");
        ASSERT_NO_FATAL_FAILURE(createTestPipeline(*device));
    }
    EXPECT_EQ(log.messages().size(), 1u) << log.problems();
}

// Acceptance: with the last byte changed, a device is still created, and says it starts empty in one Info message.
TEST(VulkanDeviceSmoke, ADeviceGivenADamagedPipelineCacheStartsEmptyAndSaysWhy)
{
    std::vector<std::byte> saved = savedPipelineCache();
    ASSERT_FALSE(saved.empty());
    saved.back() ^= std::byte{1};

    const MessageLog log;
    {
        const auto device = makeDeviceFrom(log, saved);
        ASSERT_NE(device, nullptr);
        ASSERT_EQ(log.messages().size(), 1u);
        EXPECT_EQ(log.messages()[0].severity, Severity::Info);
        const std::string prefix = "pipeline cache: starting empty, because ";
        EXPECT_TRUE(log.messages()[0].text.starts_with(prefix)) << log.messages()[0].text;
        EXPECT_GT(log.messages()[0].text.size(), prefix.size());

        // Its cache is as empty as that of a device given none.
        const MessageLog emptyLog;
        const auto emptyDevice = makeDevice(emptyLog);
        ASSERT_NE(emptyDevice, nullptr);
        EXPECT_EQ(device->pipelineCacheData().value().size(), emptyDevice->pipelineCacheData().value().size());
        ASSERT_NO_FATAL_FAILURE(createTestPipeline(*device));
    }
    EXPECT_EQ(log.messages().size(), 1u) << log.problems();
}
