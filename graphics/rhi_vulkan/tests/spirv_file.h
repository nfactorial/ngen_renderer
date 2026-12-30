// Spec: rhi-vulkan. Behaviour changes go through it.
#pragma once

#include <cstddef>
#include <fstream>
#include <iterator>
#include <vector>

namespace ngen::rhi::vulkan::test_support
{
    // The SPIR-V the build compiled to path; empty if the file is missing.
    inline std::vector<std::byte> loadSpirv(const char *const path)
    {
        std::ifstream file(path, std::ios::binary);
        const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        std::vector<std::byte> code(bytes.size());
        for (size_t i = 0; i < bytes.size(); ++i)
        {
            code[i] = static_cast<std::byte>(bytes[i]);
        }
        return code;
    }
} // namespace ngen::rhi::vulkan::test_support
