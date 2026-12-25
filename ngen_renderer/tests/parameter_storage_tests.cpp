// Spec: material-store. Behaviour changes go through it.
#include "forwarding_device.h"
#include "parameter_storage.h"

#include <ngen/rhi/fake_device.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace ngen::renderer;
using namespace ngen::rhi;
using ngen::renderer::tests::ForwardingDevice;

namespace
{
    class ParameterStorageTest : public ::testing::Test
    {
    protected:
        ParameterStorageTest()
            : device([this] {
                  DeviceDescription description;
                  description.messageSink = [this](const Severity severity, const std::string_view text) {
                      if (severity != Severity::Info)
                      {
                          problems.emplace_back(text);
                      }
                  };
                  return FakeDevice(std::move(description));
              }()),
              forwarding(device)
        {
        }

        void SetUp() override
        {
            ASSERT_TRUE(device.attachWindow(ngen::platform::NativeWindow{ngen::platform::Win32Handles{}}, {640, 480})
                            .has_value());
        }

        void TearDown() override
        {
            EXPECT_TRUE(problems.empty()) << (problems.empty() ? "" : problems.front());
        }

        BufferRange stored(ParameterStorage &storage, const size_t size)
        {
            const auto range = storage.store(std::vector<std::byte>(size, std::byte{7}));
            EXPECT_TRUE(range.has_value()) << (range.has_value() ? "" : range.error().message);
            return range.value_or(BufferRange{});
        }

        std::vector<BufferRange> storedMany(ParameterStorage &storage, const size_t count, const size_t size)
        {
            std::vector<BufferRange> ranges;
            for (size_t i = 0; i < count; ++i)
            {
                ranges.push_back(stored(storage, size));
            }
            return ranges;
        }

        void runFrame()
        {
            ASSERT_TRUE(device.beginFrame().has_value());
            ASSERT_TRUE(device.endFrame().has_value());
        }

        std::vector<std::string> problems;
        FakeDevice device;
        ForwardingDevice forwarding;
    };
} // namespace

TEST_F(ParameterStorageTest, BlocksFollowEachOtherInOnePageAtAlignedOffsetsWithTheirOwnSizes)
{
    ParameterStorage storage(forwarding);
    EXPECT_EQ(device.liveBuffers(), 0u);

    const BufferRange first = stored(storage, 32);
    const std::vector<std::byte> bytes(300, std::byte{3});
    const BufferRange second = storage.store(bytes).value();
    const BufferRange third = stored(storage, 16);

    EXPECT_FALSE(first.buffer.isNull());
    EXPECT_EQ(first, (BufferRange{first.buffer, 0, 32}));
    EXPECT_EQ(second, (BufferRange{first.buffer, 256, 300}));
    EXPECT_EQ(third, (BufferRange{first.buffer, 768, 16}));
    ASSERT_EQ(forwarding.bufferDescriptions.size(), 1u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].size, 65536u);
    EXPECT_EQ(forwarding.bufferDescriptions[0].usage, BufferUsage::Uniform);
    EXPECT_EQ(forwarding.bufferWriteOffsets, (std::vector<uint64_t>{0, 256, 768}));
    EXPECT_EQ(forwarding.bufferWrites[1], bytes);
}

TEST_F(ParameterStorageTest, TheBlockAfterAFullPageStartsASecondOne)
{
    ParameterStorage storage(forwarding);
    const std::vector<BufferRange> page = storedMany(storage, 256, 16);
    EXPECT_EQ(page.back(), (BufferRange{page.front().buffer, 65280, 16}));
    EXPECT_EQ(device.liveBuffers(), 1u);

    const BufferRange next = stored(storage, 16);
    EXPECT_NE(next.buffer, page.front().buffer);
    EXPECT_EQ(next.offset, 0u);
    EXPECT_EQ(device.liveBuffers(), 2u);
}

TEST_F(ParameterStorageTest, APlaceReleasedWhileAFrameIsUnfinishedIsTakenOnlyOnceItHasFinished)
{
    ParameterStorage storage(forwarding);
    const BufferRange place = stored(storage, 16);
    ASSERT_TRUE(device.beginFrame().has_value());
    storage.release(place);

    EXPECT_EQ(stored(storage, 16).offset, 256u); // while the frame is recording
    ASSERT_TRUE(device.endFrame().has_value());
    EXPECT_EQ(stored(storage, 16).offset, 512u); // and while the GPU may still run it

    device.completeFrames();
    ASSERT_TRUE(device.beginFrame().has_value());
    EXPECT_EQ(stored(storage, 16), place);
    ASSERT_TRUE(device.endFrame().has_value());
}

TEST_F(ParameterStorageTest, APlaceReleasedWithNoFrameBegunIsTakenAtOnce)
{
    ParameterStorage storage(forwarding);
    const BufferRange place = stored(storage, 16);
    stored(storage, 16);
    storage.release(place);
    EXPECT_EQ(stored(storage, 16), place);
}

TEST_F(ParameterStorageTest, APageWhosePlacesAreAllFreeHasRoomForTheLargestBlocks)
{
    ParameterStorage storage(forwarding);
    const std::vector<BufferRange> page = storedMany(storage, 256, 16);
    runFrame();
    for (const BufferRange &place : page)
    {
        storage.release(place);
    }
    device.completeFrames();
    runFrame();

    const std::vector<BufferRange> largest = storedMany(storage, 4, 16384);
    for (size_t i = 0; i < largest.size(); ++i)
    {
        EXPECT_EQ(largest[i], (BufferRange{page.front().buffer, i * 16384, 16384})) << i;
    }
    EXPECT_EQ(device.liveBuffers(), 1u);
}

TEST_F(ParameterStorageTest, ABlockTakesTheFirstPlaceThatFitsFromTheOldestPagesStart)
{
    ParameterStorage storage(forwarding);
    const std::vector<BufferRange> first = storedMany(storage, 256, 16);
    const BufferRange second = stored(storage, 16);
    storage.release(second);
    storage.release(first[1]);
    storage.release(first[5]);
    storage.release(first[6]);

    // Too big for the gap at 256, so it takes the joined one.
    EXPECT_EQ(stored(storage, 512), (BufferRange{first[0].buffer, 1280, 512}));
    EXPECT_EQ(stored(storage, 16), first[1]);
    // The first page is full again.
    EXPECT_EQ(stored(storage, 16), second);
}

TEST_F(ParameterStorageTest, AFailedPageCreationReturnsTheDevicesErrorAndCreatesNothing)
{
    ParameterStorage storage(forwarding);
    forwarding.failCreateBuffer = true;
    const auto range = storage.store(std::vector<std::byte>(16));
    ASSERT_FALSE(range.has_value());
    EXPECT_EQ(range.error().message, "createBuffer failed for the test");
    EXPECT_EQ(device.liveBuffers(), 0u);

    forwarding.failCreateBuffer = false;
    EXPECT_EQ(stored(storage, 16).offset, 0u);
}

TEST_F(ParameterStorageTest, AFailedWriteReturnsTheDevicesErrorAndLeavesThePlaceFree)
{
    ParameterStorage storage(forwarding);
    forwarding.writesAllowed = 0;
    const auto onANewPage = storage.store(std::vector<std::byte>(16));
    ASSERT_FALSE(onANewPage.has_value());
    EXPECT_EQ(onANewPage.error().message, "writeBuffer failed for the test");

    forwarding.writesAllowed = SIZE_MAX;
    EXPECT_EQ(stored(storage, 16).offset, 0u);

    forwarding.failWriteBuffer = true;
    ASSERT_FALSE(storage.store(std::vector<std::byte>(16)).has_value());
    forwarding.failWriteBuffer = false;
    EXPECT_EQ(stored(storage, 16).offset, 256u);
    EXPECT_EQ(device.liveBuffers(), 1u);
}

TEST_F(ParameterStorageTest, DestroyingTheStorageDestroysItsPages)
{
    {
        ParameterStorage storage(forwarding);
        storedMany(storage, 5, 16384);
        EXPECT_EQ(device.liveBuffers(), 2u);
    }
    device.completeFrames();
    runFrame();
    EXPECT_EQ(device.liveBuffers(), 0u);
}
