// Spec: example. Behaviour changes go through it.
// That run turns material reloading on, with the device's sink: a scene of the test's own, run in a real window on a
// real Vulkan device, whose material's source does not compile until the scene mends it. Labelled gpu.
#include "../support/parameters.h"
#include "../support/scene.h"
#include "../support/shader.h"

#include <tile_material_layout.h>

#include <ngen/renderer/material.h>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if defined(NGEN_MATERIAL_RELOAD)
namespace
{
    // How long the scene waits for its reload before it closes the window all the same.
    constexpr std::chrono::seconds kDeadline{20};

    // A file path as a material's sources and a reload's message give it: UTF-8 with forward slashes.
    std::string utf8(const std::filesystem::path &path)
    {
        const std::u8string text = path.generic_u8string();
        return {text.begin(), text.end()};
    }

    // Draws nothing. It makes one material whose source, `source`, does not compile, mends that file once a frame has
    // been rendered, and closes the window when the material has a new pipeline, or at the deadline.
    class MendingScene final : public example::Scene
    {
    public:
        MendingScene(std::filesystem::path source, std::vector<std::byte> spirv)
            : source_(std::move(source)), sourceName_(utf8(source_)), spirv_(std::move(spirv))
        {
        }

        [[nodiscard]] std::expected<void, ngen::Error> create(ngen::rhi::Device &,
                                                              ngen::renderer::Renderer &renderer) override
        {
            renderer_ = &renderer;
            ngen::renderer::MaterialDescription description;
            description.spirv = spirv_;
            description.build = {{sourceName_, ""}, tile_material_layout::kLayout};
            description.parameters =
                example::parameterBytes(std::array<std::byte, tile_material_layout::kParameterSize>{});
            auto material = renderer.materials().create(description);
            if (!material)
            {
                return std::unexpected(std::move(material.error()));
            }
            material_ = *material;
            built_ = renderer.materials().find(material_)->pipeline;
            return {};
        }

        [[nodiscard]] std::expected<void, ngen::Error> draw(example::SceneFrame &,
                                                            ngen::platform::PixelSize) override
        {
            const auto now = std::chrono::steady_clock::now();
            if (frames_ == 0)
            {
                deadline_ = now + kDeadline;
            }
            // The first frame has been rendered, so the first look at the files has found the source broken.
            else if (frames_ == 1)
            {
                mend();
            }
            ++frames_;

            reloaded_ = renderer_->materials().find(material_)->pipeline != built_;
            if (reloaded_ || now >= deadline_)
            {
                SDL_Event quit{};
                quit.type = SDL_EVENT_QUIT;
                SDL_PushEvent(&quit);
            }
            return {};
        }

        void destroy() noexcept override
        {
            if (renderer_ != nullptr)
            {
                renderer_->materials().destroy(material_);
                renderer_ = nullptr;
            }
        }

        [[nodiscard]] bool reloaded() const
        {
            return reloaded_;
        }

    private:
        // Gives the source the materials example's text, which has the layout of its header.
        void mend() const
        {
            std::filesystem::copy_file(std::filesystem::path(NGEN_TEST_PROJECT_ROOT) /
                                           tile_material_layout::kSource.material,
                                       source_, std::filesystem::copy_options::overwrite_existing);
            // A time it has not had, whatever the file system's clock and the copied file's time.
            std::filesystem::last_write_time(source_, std::filesystem::file_time_type::clock::now() +
                                                          std::chrono::seconds(2));
        }

        std::filesystem::path source_;
        std::string sourceName_;
        std::vector<std::byte> spirv_;
        ngen::renderer::Renderer *renderer_ = nullptr;
        ngen::renderer::MaterialHandle material_;
        ngen::rhi::PipelineHandle built_;
        std::chrono::steady_clock::time_point deadline_;
        size_t frames_ = 0;
        bool reloaded_ = false;
    };

    size_t occurrences(const std::string_view text, const std::string_view part)
    {
        size_t count = 0;
        for (size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + part.size()))
        {
            ++count;
        }
        return count;
    }

    // What one run printed to stderr, and the path its material's source had.
    struct RunOutput
    {
        std::string source;
        std::string printed;
    };

    // Runs a MendingScene in a folder named `name`, expecting a good exit, a reload, and of errors and warnings only
    // the failed reload's one.
    RunOutput runMendingScene(const char *const name, const bool verbose)
    {
        const std::filesystem::path folder = std::filesystem::temp_directory_path() / "ngen_example_run_tests" / name;
        std::filesystem::create_directories(folder);
        const std::filesystem::path source = folder / "tile_material.slang";
        std::ofstream(source, std::ios::trunc) << "this does not compile\n";

        auto spirv = example::loadShader(NGEN_TEST_TILE_MATERIAL_PATH);
        EXPECT_TRUE(spirv.has_value()) << spirv.error().message;
        if (!spirv)
        {
            return {};
        }
        MendingScene scene(source, std::move(*spirv));
        example::RunOptions options;
        options.verbose = verbose;

        testing::internal::CaptureStderr();
        const int status = example::run(scene, options);
        RunOutput run{utf8(source), testing::internal::GetCapturedStderr()};

        EXPECT_EQ(status, 0) << run.printed;
        // A failed reload is not a failure of the example, which goes on drawing until the reload that succeeds.
        EXPECT_TRUE(scene.reloaded()) << run.printed;
        EXPECT_EQ(occurrences(run.printed, "ngen [error] update: " + run.source + ": "), 1u) << run.printed;
        EXPECT_EQ(occurrences(run.printed, "ngen [error]"), 1u) << run.printed;
        EXPECT_EQ(occurrences(run.printed, "ngen [warning]"), 0u) << run.printed;

        std::error_code ignored;
        std::filesystem::remove_all(folder, ignored);
        return run;
    }
} // namespace
#endif

TEST(RunReload, AVerboseRunPrintsTheFailedReloadAndTheOneThatSucceeds)
{
#if defined(NGEN_MATERIAL_RELOAD)
    const RunOutput run = runMendingScene("verbose", true);

    EXPECT_EQ(occurrences(run.printed, "info: reloaded " + run.source + "\n"), 1u) << run.printed;
#else
    GTEST_SKIP() << "this configuration does not reload materials";
#endif
}

TEST(RunReload, AQuietRunPrintsTheFailedReloadAlone)
{
#if defined(NGEN_MATERIAL_RELOAD)
    const RunOutput run = runMendingScene("quiet", false);

    EXPECT_EQ(occurrences(run.printed, "reloaded "), 0u) << run.printed;
    EXPECT_EQ(occurrences(run.printed, "info: "), 0u) << run.printed;
#else
    GTEST_SKIP() << "this configuration does not reload materials";
#endif
}
