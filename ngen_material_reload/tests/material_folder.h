// Spec: material-reload. Behaviour changes go through it.
#pragma once

#include "built_materials.h"

#include <ngen/renderer/material_layout.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

namespace ngen::renderer::tests
{
    // The paths of a copied material's sources, as its layout header would give them.
    struct CopiedSource
    {
        std::string material;
        std::string model;

        [[nodiscard]] MaterialSource view() const
        {
            return {material, model};
        }
    };

    // A folder of the running test's own, holding copies of the test materials and of the test shading models, in
    // `materials` and `models`, for the test to edit. Files are named by their path in it. Every edit gives its file a
    // time it has not had, whatever the file system's clock.
    class MaterialFolder
    {
    public:
        MaterialFolder()
        {
            const ::testing::TestInfo &test = *::testing::UnitTest::GetInstance()->current_test_info();
            std::string name = std::string(test.test_suite_name()) + "." + test.name();
            std::ranges::replace(name, '/', '.');
            root_ = std::filesystem::temp_directory_path() / "ngen_material_reload_tests" / name;
            std::filesystem::remove_all(root_);
            for (const char *const folder : {"materials", "models"})
            {
                std::filesystem::create_directories(root_ / folder);
                std::filesystem::copy(std::filesystem::path(NGEN_TEST_SHADER_DIRECTORY) / folder, root_ / folder,
                                      std::filesystem::copy_options::recursive);
            }
        }

        ~MaterialFolder()
        {
            std::error_code ignored;
            std::filesystem::remove_all(root_, ignored);
        }

        MaterialFolder(const MaterialFolder &) = delete;
        MaterialFolder &operator=(const MaterialFolder &) = delete;

        [[nodiscard]] std::filesystem::path file(const std::filesystem::path &name) const
        {
            return root_ / name;
        }

        // The file's whole path in UTF-8 with forward slashes, as a layout header gives it.
        [[nodiscard]] std::string pathOf(const std::filesystem::path &name) const
        {
            const std::u8string path = file(name).generic_u8string();
            return {path.begin(), path.end()};
        }

        // The folder's copy of what the material was built from.
        [[nodiscard]] CopiedSource source(const BuiltMaterial &material) const
        {
            CopiedSource copy{pathOf("materials/" + std::string(material.name) + ".slang"), {}};
            if (!material.source.model.empty())
            {
                copy.model = pathOf("models" / std::filesystem::path(material.source.model).filename());
            }
            return copy;
        }

        // The file's text, its lines ending in a line feed alone whatever the checkout gave them.
        [[nodiscard]] std::string read(const std::filesystem::path &name) const
        {
            std::ifstream stream(file(name), std::ios::binary);
            std::string text{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
            std::erase(text, '\r');
            return text;
        }

        void write(const std::filesystem::path &name, const std::string_view text)
        {
            std::ofstream(file(name), std::ios::binary) << text;
            touch(name);
        }

        // Replaces the one place `from` is in the file.
        void edit(const std::filesystem::path &name, const std::string_view from, const std::string_view to)
        {
            std::string text = read(name);
            const size_t place = text.find(from);
            ASSERT_NE(place, std::string::npos) << "'" << from << "' is not in " << name;
            ASSERT_EQ(text.find(from, place + 1), std::string::npos) << "'" << from << "' is in " << name << " twice";
            write(name, text.replace(place, from.size(), to));
        }

        // Gives the file a new modification time and leaves its contents.
        void touch(const std::filesystem::path &name)
        {
            time_ += std::chrono::minutes(1);
            std::filesystem::last_write_time(file(name), time_);
        }

    private:
        std::filesystem::path root_;
        std::filesystem::file_time_type time_ = std::filesystem::file_time_type::clock::now();
    };
} // namespace ngen::renderer::tests
