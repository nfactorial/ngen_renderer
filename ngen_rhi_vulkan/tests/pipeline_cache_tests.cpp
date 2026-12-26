// Spec: rhi-vulkan-rendering. Behaviour changes go through it.
// The pipeline cache's packed bytes, checked without a device, and the cache itself on real Vulkan with validation on
// (the VulkanDevicePipelineCache tests).
#include "bind_group.h"
#include "pipeline.h"
#include "pipeline_cache.h"
#include "render_pass_cache.h"
#include "test_support.h"
#include "vulkan_context.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace ngen::rhi;
using namespace ngen::rhi::vulkan;
using test_support::MessageLog;

static_assert(!std::is_copy_constructible_v<PipelineCache> && !std::is_copy_assignable_v<PipelineCache>);
static_assert(std::is_nothrow_move_constructible_v<PipelineCache> && std::is_nothrow_move_assignable_v<PipelineCache>);

namespace
{
    // The packed bytes' header: 4 of magic number, 4 of version, 8 of size and 8 of hash.
    constexpr size_t kVersionOffset = 4;
    constexpr size_t kHeaderSize = 24;

    VkPhysicalDeviceProperties gpuProperties()
    {
        VkPhysicalDeviceProperties properties{};
        properties.vendorID = 0x10de;
        properties.deviceID = 0x2684;
        for (size_t i = 0; i < VK_UUID_SIZE; ++i)
        {
            properties.pipelineCacheUUID[i] = static_cast<uint8_t>(i + 1);
        }
        return properties;
    }

    // What a driver of the GPU could return: its Vulkan header, then 8 bytes of its own.
    std::vector<std::byte> driverDataOf(const VkPhysicalDeviceProperties &properties)
    {
        VkPipelineCacheHeaderVersionOne header{};
        header.headerSize = sizeof(header);
        header.headerVersion = VK_PIPELINE_CACHE_HEADER_VERSION_ONE;
        header.vendorID = properties.vendorID;
        header.deviceID = properties.deviceID;
        std::ranges::copy(properties.pipelineCacheUUID, header.pipelineCacheUUID);
        std::vector<std::byte> data(sizeof(header) + 8, std::byte{0x5a});
        std::memcpy(data.data(), &header, sizeof(header));
        return data;
    }

    // Why the bytes are refused; empty, failing the test, when they are not.
    std::string refusal(const std::span<const std::byte> saved, const VkPhysicalDeviceProperties &properties)
    {
        const auto driverData = unpackPipelineCache(saved, properties);
        EXPECT_FALSE(driverData.has_value());
        return driverData.has_value() ? "" : driverData.error();
    }
} // namespace

TEST(PipelineCacheBytes, PackedThenUnpackedOnTheSameGpuAreTheDriversBytes)
{
    const VkPhysicalDeviceProperties properties = gpuProperties();
    const std::vector<std::byte> driverData = driverDataOf(properties);
    const std::vector<std::byte> packed = packPipelineCache(driverData);
    const auto unpacked = unpackPipelineCache(packed, properties);
    ASSERT_TRUE(unpacked.has_value()) << unpacked.error();
    EXPECT_TRUE(std::ranges::equal(*unpacked, driverData));
}

// The published 64-bit FNV-1a hash of "foobar" is 0x85944171f73967e8.
TEST(PipelineCacheBytes, TheHeaderHoldsTheDriverDatasSizeAndFnv1aHash)
{
    const std::string text = "foobar";
    const std::vector<std::byte> packed = packPipelineCache(std::as_bytes(std::span(text)));
    ASSERT_EQ(packed.size(), kHeaderSize + text.size());
    uint64_t size = 0;
    uint64_t hash = 0;
    std::memcpy(&size, packed.data() + 8, sizeof(size));
    std::memcpy(&hash, packed.data() + 16, sizeof(hash));
    EXPECT_EQ(size, 6u);
    EXPECT_EQ(hash, 0x85944171f73967e8u);
    EXPECT_TRUE(std::ranges::equal(std::span(packed).subspan(kHeaderSize), std::as_bytes(std::span(text))));
}

TEST(PipelineCacheBytes, EachWayTheyCanBeUnusableIsRefusedWithItsOwnReason)
{
    const VkPhysicalDeviceProperties properties = gpuProperties();
    const std::vector<std::byte> packed = packPipelineCache(driverDataOf(properties));
    std::vector<std::string> reasons;

    std::vector<std::byte> changedByte = packed;
    changedByte.back() ^= std::byte{1};
    reasons.push_back(refusal(changedByte, properties));
    reasons.push_back(refusal(std::span(packed).first(packed.size() - 1), properties));
    VkPhysicalDeviceProperties otherDevice = properties;
    ++otherDevice.deviceID;
    reasons.push_back(refusal(packed, otherDevice));

    VkPhysicalDeviceProperties otherVendor = properties;
    ++otherVendor.vendorID;
    reasons.push_back(refusal(packed, otherVendor));
    VkPhysicalDeviceProperties otherDriver = properties;
    ++otherDriver.pipelineCacheUUID[VK_UUID_SIZE - 1];
    reasons.push_back(refusal(packed, otherDriver));

    std::vector<std::byte> otherMagic = packed;
    otherMagic[0] ^= std::byte{1};
    reasons.push_back(refusal(otherMagic, properties));
    std::vector<std::byte> otherVersion = packed;
    otherVersion[kVersionOffset] ^= std::byte{1};
    reasons.push_back(refusal(otherVersion, properties));
    reasons.push_back(refusal(std::span(packed).first(3), properties));

    for (const std::string &reason : reasons)
    {
        EXPECT_NE(reason, "");
    }
    EXPECT_EQ(std::set<std::string>(reasons.begin(), reasons.end()).size(), reasons.size());
}

// Every length short of the header is refused, 3 bytes and none among them, and so is a byte too many.
TEST(PipelineCacheBytes, BytesShorterThanTheHeaderOrLongerThanItsSizeAreRefused)
{
    const VkPhysicalDeviceProperties properties = gpuProperties();
    std::vector<std::byte> packed = packPipelineCache(driverDataOf(properties));
    for (size_t size = 0; size < kHeaderSize; ++size)
    {
        EXPECT_NE(refusal(std::span(packed).first(size), properties), "") << size;
    }
    EXPECT_NE(refusal(std::vector<std::byte>(3), properties), "");
    packed.push_back(std::byte{0});
    EXPECT_NE(refusal(packed, properties), "");
}

// The size and hash match here, so only the check of the driver's own header can refuse these.
TEST(PipelineCacheBytes, DriverDataNotBeginningWithAVersionOneVulkanHeaderIsRefused)
{
    const VkPhysicalDeviceProperties properties = gpuProperties();
    const std::vector<std::byte> driverData = driverDataOf(properties);
    EXPECT_NE(refusal(packPipelineCache({}), properties), "");
    EXPECT_NE(refusal(packPipelineCache(
                          std::span(driverData).first(sizeof(VkPipelineCacheHeaderVersionOne) - 1)),
                      properties),
              "");
    for (const size_t field : {offsetof(VkPipelineCacheHeaderVersionOne, headerSize),
                               offsetof(VkPipelineCacheHeaderVersionOne, headerVersion)})
    {
        std::vector<std::byte> otherHeader = driverData;
        otherHeader[field] ^= std::byte{2};
        EXPECT_NE(refusal(packPipelineCache(otherHeader), properties), "") << field;
    }
}

namespace
{
    class VulkanDevicePipelineCacheTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            auto context = VulkanContext::create("ngen_rhi_vulkan_tests", true, false, log_.sink());
            ASSERT_TRUE(context.has_value()) << context.error().message;
            context_ = std::move(*context);
        }

        // Destroying the context makes validation report any Vulkan object still alive.
        void TearDown() override
        {
            context_.reset();
            EXPECT_EQ(log_.problems(), "");
        }

        [[nodiscard]] PipelineCache makeCache(const std::span<const std::byte> saved = {}) const
        {
            return PipelineCache::create(*context_, saved).value();
        }

        MessageLog log_;
        std::unique_ptr<VulkanContext> context_;
    };
} // namespace

TEST_F(VulkanDevicePipelineCacheTest, MovingItMovesTheVkPipelineCacheWhichIsFreedOnce)
{
    PipelineCache first = makeCache();
    const VkPipelineCache handle = first.get();
    ASSERT_NE(handle, VK_NULL_HANDLE);
    PipelineCache second(std::move(first));
    EXPECT_EQ(second.get(), handle);
    EXPECT_EQ(first.get(), VK_NULL_HANDLE);

    PipelineCache third = makeCache();
    third = std::move(second);
    EXPECT_EQ(third.get(), handle);
    EXPECT_EQ(second.get(), VK_NULL_HANDLE);
}

// A driver adds what it compiles to the cache a pipeline is made with, so the cache's bytes grow when a pipeline is
// made, and a cache started from them holds more than an empty one. The second format's variant is checked only for
// validation messages: a driver may share one compiled shader between formats, so it need not add anything.
TEST_F(VulkanDevicePipelineCacheTest, APipelineIsMadeWithTheCacheAndItsBytesStartAnother)
{
    PipelineCache cache = makeCache();
    RenderPassCache renderPasses(context_->device(), toVulkan(context_->depthFormat()), context_->sampleCount());
    SetLayoutCache setLayouts(context_->device());
    std::array<VkDescriptorSetLayout, kBindingSlotCount> layouts{};
    layouts.fill(setLayouts.get(BindGroupLayout{}).value());
    const std::vector<std::byte> bytecode = test_support::loadTestShader("test_triangle");
    ASSERT_FALSE(bytecode.empty()) << "the compiled test shader is missing: "
        << test_support::testShaderPath("test_triangle");
    std::vector<uint32_t> code(bytecode.size() / sizeof(uint32_t));
    std::memcpy(code.data(), bytecode.data(), bytecode.size());

    const std::vector<std::byte> empty = cache.data().value();
    auto pipeline = Pipeline::create(context_->device(), renderPasses,
                                     test_support::testPipelineDescription(ShaderHandle{}),
                                     VulkanShader{code}, VulkanShader{code}, layouts,
                                     cache.get(), VK_FORMAT_B8G8R8A8_UNORM);
    ASSERT_TRUE(pipeline.has_value()) << pipeline.error().message;
    const std::vector<std::byte> filled = cache.data().value();
    EXPECT_GT(filled.size(), empty.size());
    ASSERT_TRUE(pipeline->variant(renderPasses, VK_FORMAT_R8G8B8A8_UNORM).has_value());

    const PipelineCache started = makeCache(filled);
    EXPECT_GT(started.data().value().size(), empty.size());
}
