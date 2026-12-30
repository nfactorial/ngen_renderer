// Spec: lighting. Behaviour changes go through it.
#include <ngen/renderer/lighting.h>

#include "error_mentions.h"
#include "packed_light_pool.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

using namespace ngen::renderer;
using ngen::renderer::tests::mentions;
using ngen::renderer::tests::packedLightPool;

namespace
{
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

    std::array<float, 4> floatsAt(const std::vector<std::byte> &bytes, const size_t offset)
    {
        std::array<float, 4> values{};
        std::memcpy(values.data(), bytes.data() + offset, sizeof(values));
        return values;
    }

    std::array<uint32_t, 4> uintsAt(const std::byte *const bytes, const size_t offset)
    {
        std::array<uint32_t, 4> values{};
        std::memcpy(values.data(), bytes + offset, sizeof(values));
        return values;
    }

    bool allZeroFrom(const std::vector<std::byte> &bytes, const size_t offset)
    {
        for (size_t i = offset; i < bytes.size(); ++i)
        {
            if (bytes[i] != std::byte{0})
            {
                return false;
            }
        }
        return true;
    }

    // Light 1 of two, after a valid directional light.
    void expectLightOneRejected(const Light &bad, const float exposure = 1)
    {
        const std::vector<Light> lights{DirectionalLight{}, bad};
        const auto result = packedLightPool({0, 0, 0}, lights, exposure);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_EQ(result.error().message.rfind("packLightPool:", 0), 0u) << result.error().message;
        EXPECT_TRUE(mentions(result.error(), "light 1")) << result.error().message;
    }
}

TEST(Lighting, ConstantsMatchTheLayout)
{
    EXPECT_EQ(kMaxLights, 256u);
    EXPECT_EQ(kMaxLightsPerSet, 8u);
    EXPECT_EQ(kLightPoolBytes, 8224u);
    EXPECT_EQ(kLightSetBytes, 48u);
}

TEST(Lighting, DefaultsMatchTheInterface)
{
    const DirectionalLight directional;
    EXPECT_EQ(directional.direction, (std::array<float, 3>{0, -1, 0}));
    EXPECT_EQ(directional.color, (std::array<float, 3>{1, 1, 1}));
    EXPECT_EQ(directional.intensity, 1.0f);
    const PointLight point;
    EXPECT_EQ(point.position, (std::array<float, 3>{0, 0, 0}));
    EXPECT_EQ(point.color, (std::array<float, 3>{1, 1, 1}));
    EXPECT_EQ(point.intensity, 1.0f);
    EXPECT_EQ(point.range, 10.0f);
    const LightSet set;
    EXPECT_EQ(set.indices, (std::array<uint32_t, kMaxLightsPerSet>{}));
    EXPECT_EQ(set.count, 0u);
}

namespace
{
    // The lights of the specified bytes: a directional light of colour (1, 0.5, 0.25) and intensity 2, then a point
    // light at (1, 2, 3) of intensity 4 and range 10.
    std::vector<Light> specifiedLights()
    {
        DirectionalLight directional;
        directional.direction = {0, -2, 0};
        directional.color = {1, 0.5f, 0.25f};
        directional.intensity = 2;
        PointLight point;
        point.position = {1, 2, 3};
        point.color = {1, 1, 1};
        point.intensity = 4;
        point.range = 10;
        return {directional, point};
    }
} // namespace

TEST(PackLightPool, AmbientADirectionalAndAPointLightGiveTheSpecifiedBytes)
{
    const auto result = packedLightPool({0.1f, 0.2f, 0.3f}, specifiedLights(), 1);

    ASSERT_TRUE(result.has_value());
    const auto &bytes = *result;
    EXPECT_EQ(bytes.size(), 8224u);
    EXPECT_EQ(floatsAt(bytes, 0), (std::array<float, 4>{0.1f, 0.2f, 0.3f, 1}));
    EXPECT_EQ(uintsAt(bytes.data(), 16), (std::array<uint32_t, 4>{2, 0, 0, 0}));
    EXPECT_EQ(floatsAt(bytes, 32), (std::array<float, 4>{0, -1, 0, 0}));
    EXPECT_EQ(floatsAt(bytes, 48), (std::array<float, 4>{2, 1, 0.5f, 0}));
    EXPECT_EQ(floatsAt(bytes, 64), (std::array<float, 4>{1, 2, 3, 1}));
    EXPECT_EQ(floatsAt(bytes, 80), (std::array<float, 4>{4, 4, 4, 10}));
    EXPECT_TRUE(allZeroFrom(bytes, 96));
}

TEST(PackLightPool, AnExposureOfAHalfHalvesTheAmbientColourAndEveryLightAndIsWritten)
{
    const auto result = packedLightPool({0.1f, 0.2f, 0.3f}, specifiedLights(), 0.5f);

    ASSERT_TRUE(result.has_value());
    const auto &bytes = *result;
    EXPECT_EQ(floatsAt(bytes, 0), (std::array<float, 4>{0.05f, 0.1f, 0.15f, 0.5f}));
    EXPECT_EQ(uintsAt(bytes.data(), 16), (std::array<uint32_t, 4>{2, 0, 0, 0}));
    EXPECT_EQ(floatsAt(bytes, 32), (std::array<float, 4>{0, -1, 0, 0}));
    EXPECT_EQ(floatsAt(bytes, 48), (std::array<float, 4>{1, 0.5f, 0.25f, 0}));
    EXPECT_EQ(floatsAt(bytes, 64), (std::array<float, 4>{1, 2, 3, 1}));
    EXPECT_EQ(floatsAt(bytes, 80), (std::array<float, 4>{2, 2, 2, 10}));
    EXPECT_TRUE(allZeroFrom(bytes, 96));
}

TEST(PackLightPool, AnExposureThatIsNotFiniteAndAboveZeroIsRejectedNamingExposure)
{
    for (const float exposure : {0.0f, -1.0f, kNaN, std::numeric_limits<float>::infinity()})
    {
        SCOPED_TRACE(exposure);
        const auto result = packedLightPool({0, 0, 0}, {}, exposure);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_EQ(result.error().message.rfind("packLightPool:", 0), 0u) << result.error().message;
        EXPECT_TRUE(mentions(result.error(), "exposure")) << result.error().message;
    }
}

TEST(PackLightPool, AnExposedRadianceOverflowingToInfinityAsLightOneIsRejectedNamingIt)
{
    PointLight point;
    point.color = {1e30f, 1, 1};
    expectLightOneRejected(point, 1e10f);
    DirectionalLight directional;
    directional.color = {1e30f, 1, 1};
    expectLightOneRejected(directional, 1e10f);
}

// Color times intensity is taken first, so it must not overflow however small the exposure.
TEST(PackLightPool, ColorTimesIntensityOverflowingIsRejectedUnderAnExposureThatWouldBringItBack)
{
    PointLight point;
    point.color = {3e38f, 1, 1};
    point.intensity = 2;
    expectLightOneRejected(point, 0.1f);
}

TEST(PackLightPool, AmbientTimesExposureOverflowingToInfinityIsRejectedNamingAmbient)
{
    const auto result = packedLightPool({1e30f, 0, 0}, {}, 1e10f);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_TRUE(mentions(result.error(), "ambient")) << result.error().message;
}

TEST(Exposure, ExposureOfAnEv100IsOneOverOnePointTwoTimesTwoToThatPower)
{
    EXPECT_NEAR(exposureOf(0), 0.8333f, 0.00005f);
    EXPECT_NEAR(exposureOf(15), 2.543e-5f, 0.0005e-5f);
}

TEST(Exposure, CandelaOfLumensIsTheLumensOverFourPi)
{
    EXPECT_NEAR(candelaOf(800), 63.66f, 0.005f);
}

TEST(PackLightPool, NoLightsGiveACountOfZeroAndZeroBytesFrom32)
{
    const auto result = packedLightPool({0, 0, 0}, {});

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->size(), kLightPoolBytes);
    EXPECT_EQ(uintsAt(result->data(), 16), (std::array<uint32_t, 4>{0, 0, 0, 0}));
    EXPECT_TRUE(allZeroFrom(*result, 32));
}

TEST(PackLightPool, NoLightsPackedOver256GiveTheBytesTheyGiveInAZeroedPool)
{
    PointLight light;
    light.position = {7, 8, 9};
    const std::vector<Light> lights(kMaxLights, light);
    std::array<std::byte, kLightPoolBytes> used{};
    ASSERT_TRUE(packLightPool({1, 2, 3}, 1, lights, used).has_value());
    std::array<std::byte, kLightPoolBytes> zeroed{};
    ASSERT_NE(used, zeroed);

    ASSERT_TRUE(packLightPool({0.5f, 0, 0}, 1, {}, used).has_value());
    ASSERT_TRUE(packLightPool({0.5f, 0, 0}, 1, {}, zeroed).has_value());
    EXPECT_EQ(used, zeroed);
}

TEST(PackLightPool, AFailedPackingLeavesThePoolsBytesAsTheyWere)
{
    PointLight noRange;
    noRange.range = 0;
    const std::vector<Light> oneBad{DirectionalLight{}, noRange};
    const std::vector<Light> tooMany(kMaxLights + 1, PointLight{});
    std::array<std::byte, kLightPoolBytes> pool{};
    ASSERT_TRUE(packLightPool({1, 2, 3}, 1, std::vector<Light>(3, PointLight{}), pool).has_value());
    const std::array<std::byte, kLightPoolBytes> before = pool;

    EXPECT_FALSE(packLightPool({0, 0, 0}, 1, oneBad, pool).has_value());
    EXPECT_EQ(pool, before);
    EXPECT_FALSE(packLightPool({0, 0, 0}, 1, tooMany, pool).has_value());
    EXPECT_EQ(pool, before);
    EXPECT_FALSE(packLightPool({-1, 0, 0}, 1, {}, pool).has_value());
    EXPECT_EQ(pool, before);
    EXPECT_FALSE(packLightPool({0, 0, 0}, 0, {}, pool).has_value());
    EXPECT_EQ(pool, before);
}

TEST(PackLightPool, DirectionIsNormalised)
{
    DirectionalLight directional;
    directional.direction = {3, 0, 4};
    const std::vector<Light> lights{directional};

    const auto result = packedLightPool({0, 0, 0}, lights);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(floatsAt(*result, 32), (std::array<float, 4>{0.6f, 0, 0.8f, 0}));
}

TEST(PackLightPool, TwoHundredFiftySixLightsPackAndTheLastIsAtTheEnd)
{
    PointLight last;
    last.position = {7, 8, 9};
    std::vector<Light> lights(kMaxLights, PointLight{});
    lights.back() = last;

    const auto result = packedLightPool({0, 0, 0}, lights);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->size(), kLightPoolBytes);
    EXPECT_EQ(uintsAt(result->data(), 16)[0], 256u);
    EXPECT_EQ(floatsAt(*result, kLightPoolBytes - 32), (std::array<float, 4>{7, 8, 9, 1}));
}

TEST(PackLightPool, TwoHundredFiftySevenLightsReturnInvalidArgumentNamingTheCount)
{
    const std::vector<Light> lights(kMaxLights + 1, PointLight{});

    const auto result = packedLightPool({0, 0, 0}, lights);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message.rfind("packLightPool:", 0), 0u);
    EXPECT_TRUE(mentions(result.error(), "count")) << result.error().message;
}

TEST(PackLightPool, ZeroDirectionAsLightOneIsRejectedNamingIt)
{
    DirectionalLight bad;
    bad.direction = {0, 0, 0};
    expectLightOneRejected(bad);
}

TEST(PackLightPool, ZeroRangeAsLightOneIsRejectedNamingIt)
{
    PointLight bad;
    bad.range = 0;
    expectLightOneRejected(bad);
}

TEST(PackLightPool, NegativeIntensityAsLightOneIsRejectedNamingIt)
{
    PointLight bad;
    bad.intensity = -1;
    expectLightOneRejected(bad);
    DirectionalLight directional;
    directional.intensity = -1;
    expectLightOneRejected(directional);
}

TEST(PackLightPool, NaNColorComponentAsLightOneIsRejectedNamingIt)
{
    PointLight bad;
    bad.color = {1, kNaN, 1};
    expectLightOneRejected(bad);
}

TEST(PackLightPool, NegativeColorAsLightOneIsRejectedNamingIt)
{
    DirectionalLight bad;
    bad.color = {1, -0.1f, 1};
    expectLightOneRejected(bad);
}

TEST(PackLightPool, ColorTimesIntensityOverflowingToInfinityAsLightOneIsRejectedNamingIt)
{
    PointLight point;
    point.color = {3e38f, 1, 1};
    point.intensity = 2;
    expectLightOneRejected(point);
    DirectionalLight directional;
    directional.color = {3e38f, 1, 1};
    directional.intensity = 2;
    expectLightOneRejected(directional);
}

TEST(PackLightPool, NonFinitePositionOrDirectionOrRangeIsRejected)
{
    PointLight position;
    position.position = {0, std::numeric_limits<float>::infinity(), 0};
    expectLightOneRejected(position);
    PointLight range;
    range.range = std::numeric_limits<float>::infinity();
    expectLightOneRejected(range);
    DirectionalLight direction;
    direction.direction = {kNaN, 1, 0};
    expectLightOneRejected(direction);
}

TEST(PackLightPool, AmbientBelowZeroOrNonFiniteIsRejectedNamingAmbient)
{
    for (const std::array<float, 3> ambient : {std::array<float, 3>{-0.1f, 0, 0}, std::array<float, 3>{0, kNaN, 0}})
    {
        const auto result = packedLightPool(ambient, {});
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
        EXPECT_EQ(result.error().message.rfind("packLightPool:", 0), 0u);
        EXPECT_TRUE(mentions(result.error(), "ambient")) << result.error().message;
    }
}

TEST(PackLightSet, IndicesAndCountGiveTheSpecifiedBytes)
{
    LightSet set;
    set.indices = {5, 3};
    set.count = 2;

    const auto result = packLightSet(set, 6);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->size(), 48u);
    EXPECT_EQ(uintsAt(result->data(), 0), (std::array<uint32_t, 4>{2, 0, 0, 0}));
    EXPECT_EQ(uintsAt(result->data(), 16), (std::array<uint32_t, 4>{5, 3, 0, 0}));
    EXPECT_EQ(uintsAt(result->data(), 32), (std::array<uint32_t, 4>{0, 0, 0, 0}));
}

TEST(PackLightSet, EightIndicesFillBothVectorsInOrder)
{
    LightSet set;
    set.indices = {10, 11, 12, 13, 14, 15, 16, 17};
    set.count = 8;

    const auto result = packLightSet(set, 18);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(uintsAt(result->data(), 16), (std::array<uint32_t, 4>{10, 11, 12, 13}));
    EXPECT_EQ(uintsAt(result->data(), 32), (std::array<uint32_t, 4>{14, 15, 16, 17}));
}

TEST(PackLightSet, IndicesPastTheCountAreWrittenAsZero)
{
    LightSet set;
    set.indices = {1, 99, 99};
    set.count = 1;

    const auto result = packLightSet(set, 2);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(uintsAt(result->data(), 16), (std::array<uint32_t, 4>{1, 0, 0, 0}));
}

TEST(PackLightSet, CountOfNineReturnsInvalidArgumentNamingTheCount)
{
    LightSet set;
    set.count = 9;

    const auto result = packLightSet(set, 100);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message.rfind("packLightSet:", 0), 0u);
    EXPECT_TRUE(mentions(result.error(), "count")) << result.error().message;
}

TEST(PackLightSet, IndexEqualToThePoolSizeAtPositionOneIsRejectedNamingThePosition)
{
    LightSet set;
    set.indices = {0, 6};
    set.count = 2;

    const auto result = packLightSet(set, 6);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ngen::ErrorCode::InvalidArgument);
    EXPECT_EQ(result.error().message.rfind("packLightSet:", 0), 0u);
    EXPECT_TRUE(mentions(result.error(), "position 1")) << result.error().message;
}

TEST(PackLightSet, AnIndexPastTheCountIsNotChecked)
{
    LightSet set;
    set.indices = {0, 50};
    set.count = 1;

    EXPECT_TRUE(packLightSet(set, 6).has_value());
}
