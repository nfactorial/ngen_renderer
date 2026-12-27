// Spec: material-build. Behaviour changes go through it.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    // The (execution model, name) of each OpEntryPoint in a SPIR-V module.
    std::set<std::pair<uint32_t, std::string>> entryPoints(const std::vector<uint32_t> &words)
    {
        constexpr uint32_t kOpEntryPoint = 15;
        std::set<std::pair<uint32_t, std::string>> found;
        for (size_t i = 5; i < words.size();)
        {
            const uint32_t count = words[i] >> 16;
            if (count == 0 || i + count > words.size())
            {
                break;
            }
            if ((words[i] & 0xffff) == kOpEntryPoint && count > 3)
            {
                // The name is a nul-terminated string packed into the words after the execution model and id.
                const std::string_view packed(reinterpret_cast<const char *>(&words[i + 3]),
                                              (count - 3) * sizeof(uint32_t));
                found.emplace(words[i + 1], std::string(packed.substr(0, packed.find('\0'))));
            }
            i += count;
        }
        return found;
    }

    std::vector<uint32_t> readWords(const char *const path)
    {
        std::ifstream file(path, std::ios::binary);
        const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        std::vector<uint32_t> words(bytes.size() / sizeof(uint32_t));
        std::memcpy(words.data(), bytes.data(), words.size() * sizeof(uint32_t));
        return words;
    }
} // namespace

TEST(MaterialBuildTest, EachTestMaterialIsSpirv13WithVertexMainAndFragmentMain)
{
    constexpr uint32_t kVertex = 0;
    constexpr uint32_t kFragment = 4;
    const std::set<std::pair<uint32_t, std::string>> expected{{kVertex, "vertexMain"}, {kFragment, "fragmentMain"}};
    for (const char *const path :
         {NGEN_TEST_UNLIT_MATERIAL_PATH, NGEN_TEST_STANDARD_MATERIAL_PATH, NGEN_TEST_MODEL_MATERIAL_PATH,
          NGEN_TEST_HELPERS_MATERIAL_PATH, NGEN_TEST_HELPED_MODEL_MATERIAL_PATH})
    {
        const std::vector<uint32_t> words = readWords(path);
        ASSERT_GE(words.size(), 5u) << path << " is missing or too short";
        EXPECT_EQ(words[0], 0x07230203u) << path << " is not SPIR-V";
        EXPECT_EQ(words[1], 0x00010300u) << path << " is not SPIR-V 1.3";
        EXPECT_EQ(entryPoints(words), expected) << path;
    }
}
