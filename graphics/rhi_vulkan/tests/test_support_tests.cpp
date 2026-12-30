// Spec: rhi-vulkan. Behaviour changes go through it.
// The tests' own helpers, checked without a device.
#include "test_support.h"

#include <gtest/gtest-spi.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

using namespace ngen::rhi::vulkan;

namespace
{
    // Loading name records one non-fatal failure naming its file, and returns no bytes.
    void expectLoadFails(const std::string_view name)
    {
        std::vector<std::byte> code;
        testing::TestPartResultArray failures;
        {
            const testing::ScopedFakeTestPartResultReporter reporter(&failures);
            code = test_support::loadTestShader(name);
        }

        EXPECT_TRUE(code.empty());
        ASSERT_EQ(failures.size(), 1);
        EXPECT_EQ(failures.GetTestPartResult(0).type(), testing::TestPartResult::kNonFatalFailure);
        const std::string path = std::string(NGEN_TEST_SHADER_DIRECTORY "/") + std::string(name) + ".spv";
        EXPECT_NE(std::string_view(failures.GetTestPartResult(0).message()).find(path), std::string_view::npos)
            << failures.GetTestPartResult(0).message();
    }
} // namespace

TEST(TestShaderLoad, ANameNoShaderHasRecordsOneFailureNamingItsPathAndGivesNoBytes)
{
    expectLoadFails("no_such_shader");
}

TEST(TestShaderLoad, AnEmptyFileRecordsOneFailureNamingItsPathAndGivesNoBytes)
{
    const std::filesystem::path path = NGEN_TEST_SHADER_DIRECTORY "/empty_shader.spv";
    ASSERT_TRUE(std::ofstream(path).is_open());

    expectLoadFails("empty_shader");

    std::filesystem::remove(path);
}
