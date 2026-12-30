// Spec: frame-constants. Behaviour changes go through it.
#include <ngen/renderer/frame_constants.h>

#include "error_mentions.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

namespace ngen::renderer::tests
{
    static_assert(!std::is_copy_constructible_v<FrameConstants> && !std::is_copy_assignable_v<FrameConstants>);
    static_assert(std::is_nothrow_move_constructible_v<FrameConstants> &&
                  std::is_nothrow_move_assignable_v<FrameConstants>);
    static_assert(!std::is_convertible_v<uint32_t, FrameConstants>);

    namespace
    {
        // `N` bytes counting up from `first`, so a copy from or to the wrong place reads back differently.
        template <size_t N>
        std::array<std::byte, N> pattern(const int first)
        {
            std::array<std::byte, N> bytes{};
            for (size_t i = 0; i < N; ++i)
            {
                bytes[i] = static_cast<std::byte>(first + static_cast<int>(i));
            }
            return bytes;
        }

        void expectReads(const FrameConstants &constants, const ConstantsRef ref,
                         const std::span<const std::byte> expected)
        {
            const auto read = constants.bytes(ref);
            ASSERT_TRUE(read.has_value());
            EXPECT_TRUE(std::ranges::equal(*read, expected));
        }
    } // namespace

    TEST(FrameConstants, BytesAreAddedOneAfterAnotherAndReadBack)
    {
        FrameConstants constants(32);
        EXPECT_EQ(constants.capacity(), 32u);
        EXPECT_EQ(constants.used(), 0u);
        EXPECT_EQ(constants.usedLastFrame(), 0u);
        EXPECT_EQ(constants.mostUsed(), 0u);

        auto first = pattern<16>(1);
        const auto second = pattern<12>(101);
        const auto a = constants.add(first);
        ASSERT_TRUE(a.has_value());
        const auto early = constants.bytes(*a);
        const auto b = constants.add(second);
        ASSERT_TRUE(b.has_value());

        EXPECT_EQ(a->offset, 0u);
        EXPECT_EQ(a->size, 16u);
        EXPECT_EQ(b->offset, 16u);
        EXPECT_EQ(b->size, 12u);
        EXPECT_EQ(constants.used(), 28u);
        EXPECT_EQ(constants.mostUsed(), 28u);

        // The bytes are a copy, and a later add does not move them.
        first.fill(std::byte{0});
        expectReads(constants, *a, pattern<16>(1));
        expectReads(constants, *b, second);
        ASSERT_TRUE(early.has_value());
        EXPECT_EQ(constants.bytes(*a)->data(), early->data());
    }

    TEST(FrameConstants, AnAddThatDoesNotFitIsAnErrorAndChangesNothing)
    {
        FrameConstants constants(32);
        const auto first = pattern<16>(1);
        const auto second = pattern<12>(101);
        const auto a = constants.add(first);
        const auto b = constants.add(second);
        ASSERT_TRUE(a.has_value() && b.has_value());

        const auto over = constants.add(pattern<8>(201));
        ASSERT_FALSE(over.has_value());
        EXPECT_EQ(over.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_TRUE(mentions(over.error(), "for 8 bytes")) << over.error().message;
        EXPECT_TRUE(mentions(over.error(), "28 in use")) << over.error().message;
        EXPECT_TRUE(mentions(over.error(), "capacity of 32")) << over.error().message;

        EXPECT_EQ(constants.used(), 28u);
        EXPECT_EQ(constants.mostUsed(), 28u);
        expectReads(constants, *a, first);
        expectReads(constants, *b, second);

        const auto last = pattern<4>(51);
        const auto c = constants.add(last);
        ASSERT_TRUE(c.has_value());
        EXPECT_EQ(c->offset, 28u);
        EXPECT_EQ(constants.used(), 32u);
        expectReads(constants, *c, last);
    }

    TEST(FrameConstants, ASizeThatWouldOverflowTheCheckIsAnError)
    {
        FrameConstants constants(32);
        const auto first = pattern<28>(1);
        ASSERT_TRUE(constants.add(first).has_value());

        // add rejects these from their size alone and reads none of them. Added to 28 in 32 bits, the first wraps to
        // 24; cut to 32 bits, the second is 4.
        const std::byte one{};
        for (const size_t size : {static_cast<size_t>(std::numeric_limits<uint32_t>::max() - 3),
                                  static_cast<size_t>((uint64_t{1} << 32) + 4), std::numeric_limits<size_t>::max()})
        {
            const auto result = constants.add(std::span<const std::byte>(&one, size));
            ASSERT_FALSE(result.has_value()) << size;
            EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
            EXPECT_TRUE(mentions(result.error(), std::to_string(size))) << result.error().message;
            EXPECT_EQ(constants.used(), 28u);
        }
    }

    TEST(FrameConstants, NoBytesUseNothingEvenWhenFull)
    {
        FrameConstants constants(8);
        ASSERT_TRUE(constants.add(pattern<8>(1)).has_value());

        const auto none = constants.add({});
        ASSERT_TRUE(none.has_value());
        EXPECT_EQ(none->size, 0u);
        EXPECT_EQ(constants.used(), 8u);

        const auto read = constants.bytes(*none);
        ASSERT_TRUE(read.has_value());
        EXPECT_TRUE(read->empty());

        constants.nextFrame();
        const auto later = constants.bytes(*none);
        ASSERT_TRUE(later.has_value());
        EXPECT_TRUE(later->empty());
        const auto handMade = constants.bytes(ConstantsRef{.offset = 100, .size = 0, .frame = 77});
        ASSERT_TRUE(handMade.has_value());
        EXPECT_TRUE(handMade->empty());
    }

    TEST(FrameConstants, ACapacityOfZeroHoldsOnlyNoBytes)
    {
        FrameConstants constants(0);
        EXPECT_EQ(constants.capacity(), 0u);
        EXPECT_TRUE(constants.add({}).has_value());

        const auto one = constants.add(pattern<1>(1));
        ASSERT_FALSE(one.has_value());
        EXPECT_EQ(one.error().code, ngen::ErrorCode::InvalidArgument);
    }

    TEST(FrameConstants, ARangePastWhatIsInUseHasNoBytes)
    {
        FrameConstants constants(32);
        const auto added = constants.add(pattern<16>(1));
        ASSERT_TRUE(added.has_value());
        const uint32_t frame = added->frame;
        constexpr uint32_t kMax = std::numeric_limits<uint32_t>::max();

        EXPECT_TRUE(constants.bytes({.offset = 8, .size = 8, .frame = frame}).has_value());
        EXPECT_FALSE(constants.bytes({.offset = 8, .size = 9, .frame = frame}).has_value());
        EXPECT_FALSE(constants.bytes({.offset = 17, .size = 1, .frame = frame}).has_value());
        // Ranges whose end wraps to within what is in use.
        EXPECT_FALSE(constants.bytes({.offset = 8, .size = kMax, .frame = frame}).has_value());
        EXPECT_FALSE(constants.bytes({.offset = kMax, .size = 2, .frame = frame}).has_value());
    }

    TEST(FrameConstants, AHandFilledReferenceIsNotOneOfTheFirstFrame)
    {
        FrameConstants constants(32);
        const auto added = constants.add(pattern<16>(1));
        ASSERT_TRUE(added.has_value());

        EXPECT_GT(added->frame, 0u);
        EXPECT_FALSE(constants.bytes({.offset = 0, .size = 16}).has_value());
    }

    TEST(FrameConstants, NextFrameGivesEverythingBack)
    {
        FrameConstants constants(32);
        const auto a = constants.add(pattern<16>(1));
        const auto b = constants.add(pattern<16>(101));
        ASSERT_TRUE(a.has_value() && b.has_value());

        constants.nextFrame();
        EXPECT_EQ(constants.used(), 0u);
        EXPECT_EQ(constants.usedLastFrame(), 32u);
        EXPECT_EQ(constants.mostUsed(), 32u);
        EXPECT_FALSE(constants.bytes(*a).has_value());
        EXPECT_FALSE(constants.bytes(*b).has_value());

        const auto next = pattern<4>(201);
        const auto c = constants.add(next);
        ASSERT_TRUE(c.has_value());
        EXPECT_EQ(c->offset, 0u);
        EXPECT_NE(*c, *a);
        expectReads(constants, *c, next);
        // The range is in use again, but the reference belongs to the frame before.
        ASSERT_TRUE(constants.add(pattern<16>(1)).has_value());
        EXPECT_FALSE(constants.bytes(*a).has_value());
        EXPECT_EQ(constants.usedLastFrame(), 32u);
        EXPECT_EQ(constants.mostUsed(), 32u);

        constants.nextFrame();
        EXPECT_EQ(constants.usedLastFrame(), 20u);
        EXPECT_EQ(constants.mostUsed(), 32u);
        constants.nextFrame();
        EXPECT_EQ(constants.usedLastFrame(), 0u);
    }

    TEST(FrameConstants, MovingTakesTheContentsAndLeavesTheSourceEmpty)
    {
        FrameConstants source(32);
        ASSERT_TRUE(source.add(pattern<8>(1)).has_value());
        source.nextFrame();
        const auto bytes = pattern<16>(101);
        const auto ref = source.add(bytes);
        ASSERT_TRUE(ref.has_value());

        const auto expectMoved = [&](const FrameConstants &to, const FrameConstants &from)
        {
            EXPECT_EQ(to.capacity(), 32u);
            EXPECT_EQ(to.used(), 16u);
            EXPECT_EQ(to.usedLastFrame(), 8u);
            EXPECT_EQ(to.mostUsed(), 16u);
            expectReads(to, *ref, bytes);
            EXPECT_EQ(from.capacity(), 0u);
            EXPECT_EQ(from.used(), 0u);
            EXPECT_EQ(from.usedLastFrame(), 0u);
            EXPECT_EQ(from.mostUsed(), 0u);
            EXPECT_FALSE(from.bytes(*ref).has_value());
        };

        FrameConstants constructed(std::move(source));
        expectMoved(constructed, source);
        EXPECT_FALSE(source.add(pattern<1>(1)).has_value());

        FrameConstants assigned(4);
        assigned = std::move(constructed);
        expectMoved(assigned, constructed);
    }
} // namespace ngen::renderer::tests
