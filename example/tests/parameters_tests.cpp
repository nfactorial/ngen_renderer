// Spec: example. Behaviour changes go through it.
#include "parameters.h"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <string>

namespace
{
    struct Parameters
    {
        std::array<float, 4> first;
        std::array<float, 4> second;
    };

    template <typename T>
    concept HasParameterBytes = requires(const T &value) { example::parameterBytes(value); };

    static_assert(HasParameterBytes<Parameters>);
    // Not trivially copyable.
    static_assert(!HasParameterBytes<std::string>);
    // Trivially copyable, but not a struct.
    static_assert(!HasParameterBytes<float>);
    static_assert(!HasParameterBytes<Parameters *>);
    static_assert(!HasParameterBytes<float[4]>);
} // namespace

TEST(ParameterBytes, CopyingThemBackIntoTheStructGivesTheSameValues)
{
    const Parameters parameters{{1, 2, 3, 4}, {5, 6, 7, 8}};

    const auto bytes = example::parameterBytes(parameters);

    ASSERT_EQ(bytes.size(), 32u);
    Parameters copy{};
    std::memcpy(&copy, bytes.data(), bytes.size());
    EXPECT_EQ(copy.first, parameters.first);
    EXPECT_EQ(copy.second, parameters.second);
}
