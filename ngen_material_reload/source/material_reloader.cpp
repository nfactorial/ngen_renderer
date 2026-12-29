// Spec: material-reload. Behaviour changes go through it.
#include <ngen/renderer/material_reloader.h>

#include "material_compiler.h"

#include <ngen/renderer/frame_hook.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <utility>

namespace ngen::renderer
{
    namespace
    {
        // How long after one check the next is made.
        constexpr std::chrono::milliseconds kCheckInterval{250};

        using FileTime = std::optional<std::filesystem::file_time_type>;

        // A MaterialLayout that owns its entries. The names are in an array that is never resized, so the entries that
        // view them stay good when this is moved.
        struct LayoutCopy
        {
            std::size_t parameterSize = 0;
            std::unique_ptr<std::string[]> names;
            std::vector<NamedMaterialField> fields;
            std::vector<NamedMaterialResource> resources;

            [[nodiscard]] MaterialLayout view() const
            {
                return {parameterSize, fields, resources};
            }
        };

        LayoutCopy copyOf(const MaterialLayout &layout)
        {
            LayoutCopy copy{layout.parameterSize,
                            std::make_unique<std::string[]>(layout.fields.size() + layout.resources.size()),
                            {layout.fields.begin(), layout.fields.end()},
                            {layout.resources.begin(), layout.resources.end()}};
            std::string *name = copy.names.get();
            for (NamedMaterialField &field : copy.fields)
            {
                *name = field.name;
                field.name = *name++;
            }
            for (NamedMaterialResource &resource : copy.resources)
            {
                *name = resource.name;
                resource.name = *name++;
            }
            return copy;
        }

        bool sameLayout(const MaterialLayout &a, const MaterialLayout &b)
        {
            return a.parameterSize == b.parameterSize && std::ranges::equal(a.fields, b.fields) &&
                   std::ranges::equal(a.resources, b.resources);
        }

        // A file a source is compiled from, with its modification time, empty for a file that cannot be read.
        struct WatchedFile
        {
            std::filesystem::path path;
            FileTime read;    // just before the source's last load or compile read it
            FileTime checked; // at the last check
        };

        // A source and layout, and the materials watched with both.
        struct WatchedSource
        {
            std::string material;
            std::string model;
            LayoutCopy layout;
            std::vector<MaterialHandle> materials;
            std::vector<WatchedFile> files;
            // Why the source did not load when it was first watched, until update has returned it.
            std::optional<ngen::Error> loadFailure;
            // A reload has replaced a material's shader, so what the source's materials draw may not be what was built.
            bool reloaded = false;
            // To be reloaded with no file changed, for a material watched after that.
            bool due = false;
        };

        std::vector<WatchedFile> watchedFiles(std::vector<SourceFile> files)
        {
            std::vector<WatchedFile> watched;
            watched.reserve(files.size());
            for (SourceFile &file : files)
            {
                watched.push_back({std::move(file.path), file.time, file.time});
            }
            return watched;
        }

        std::unexpected<ngen::Error> updateFailed(const WatchedSource &source, const ngen::Error &error)
        {
            return std::unexpected(
                ngen::makeError(error.code, "update: " + source.material + ": " + error.message));
        }

        // Looks at the source's files, and gives whether it is to be reloaded now: a file has changed, or the source is
        // due, and every changed file has the time it had at the check before.
        bool checkFiles(WatchedSource &source)
        {
            bool wanted = source.due;
            bool settled = true;
            for (WatchedFile &file : source.files)
            {
                FileTime time = modificationTime(file.path);
                // One that is there but cannot be read counts as one that is not, as it did when it was last read. Only
                // a file that seems changed is opened to find out.
                if (time && time != file.read && !std::ifstream(file.path, std::ios::binary))
                {
                    time.reset();
                }
                if (time != file.read)
                {
                    wanted = true;
                    settled = settled && time == file.checked;
                }
                file.checked = time;
            }
            return wanted && settled;
        }

        // Reloads a renderer's materials before each of its frames, and tells the sink of each reload.
        class ReloadBeforeFrame final : public FrameHook
        {
        public:
            ReloadBeforeFrame(MaterialReloader reloader, rhi::MessageSink sink)
                : reloader_(std::move(reloader)), sink_(std::move(sink))
            {
            }

            void beforeFrame(MaterialStore &materials) override
            {
                for (const MaterialReload &reload : reloader_.update(materials))
                {
                    if (reload.result)
                    {
                        sink_(rhi::Severity::Info, "reloaded " + reload.material);
                    }
                    else
                    {
                        sink_(rhi::Severity::Error, reload.result.error().message);
                    }
                }
            }

        private:
            MaterialReloader reloader_;
            rhi::MessageSink sink_;
        };
    } // namespace

    struct MaterialReloader::Impl
    {
        explicit Impl(MaterialCompiler materialCompiler) : compiler(std::move(materialCompiler)) {}

        [[nodiscard]] std::expected<void, ngen::Error> watch(const MaterialHandle material, const MaterialSource &source,
                                                             const MaterialLayout &layout)
        {
            if (material.isNull())
            {
                return std::unexpected(
                    ngen::makeError(ngen::ErrorCode::InvalidArgument, "watch: material is a null handle"));
            }
            if (source.material.empty())
            {
                return std::unexpected(
                    ngen::makeError(ngen::ErrorCode::InvalidArgument, "watch: source has no material path"));
            }
            add(material, source, layout);
            return {};
        }

        // watch, for a handle that is not null and a source with a material path.
        void add(const MaterialHandle material, const MaterialSource &source, const MaterialLayout &layout)
        {
            for (WatchedSource &watched : sources)
            {
                std::erase(watched.materials, material);
            }
            const auto known = std::ranges::find_if(sources, [&](const WatchedSource &watched) {
                return watched.material == source.material && watched.model == source.model &&
                       sameLayout(watched.layout.view(), layout);
            });
            if (known != sources.end())
            {
                known->materials.push_back(material);
                known->due = known->due || known->reloaded;
                return;
            }

            Loading loading = compiler.load(source);
            WatchedSource watched{std::string(source.material), std::string(source.model), copyOf(layout), {material},
                                  watchedFiles(std::move(loading.files))};
            if (!loading.result)
            {
                watched.loadFailure = std::move(loading.result.error());
            }
            sources.push_back(std::move(watched));
        }

        [[nodiscard]] bool isWatched(const MaterialHandle material) const
        {
            return std::ranges::any_of(sources, [material](const WatchedSource &source) {
                return std::ranges::find(source.materials, material) != source.materials.end();
            });
        }

        [[nodiscard]] std::vector<MaterialReload> update(MaterialStore &store,
                                                         const std::chrono::steady_clock::time_point now)
        {
            std::vector<MaterialReload> reloads;
            if (lastCheck && now - *lastCheck < kCheckInterval)
            {
                return reloads;
            }
            lastCheck = now;

            for (WatchedSource &source : sources)
            {
                std::erase_if(source.materials,
                              [&store](const MaterialHandle material) { return !store.contains(material); });
            }
            for (const BuiltMaterial &built : store.builtMaterials())
            {
                if (!isWatched(built.material))
                {
                    add(built.material, built.build.source, built.build.layout);
                }
            }

            for (WatchedSource &source : sources)
            {
                if (source.materials.empty())
                {
                    continue;
                }
                const bool wanted = checkFiles(source);
                if (source.loadFailure)
                {
                    reloads.push_back({source.material, updateFailed(source, *source.loadFailure)});
                    source.loadFailure.reset();
                }
                else if (wanted)
                {
                    reloads.push_back({source.material, reload(source, store)});
                }
            }
            return reloads;
        }

        // Compiles the source and gives its materials the result.
        [[nodiscard]] std::expected<void, ngen::Error> reload(WatchedSource &source, MaterialStore &store)
        {
            source.due = false;
            Compilation compilation = compiler.compile({source.material, source.model}, source.layout.view());
            const std::vector<WatchedFile> before =
                std::exchange(source.files, watchedFiles(std::move(compilation.files)));
            if (!compilation.spirv)
            {
                // One that failed may have stopped before it asked for every file, so the others are still watched.
                for (const WatchedFile &file : before)
                {
                    if (std::ranges::find(source.files, file.path, &WatchedFile::path) == source.files.end())
                    {
                        source.files.push_back({file.path, file.checked, file.checked});
                    }
                }
                return updateFailed(source, compilation.spirv.error());
            }

            std::expected<void, ngen::Error> result;
            for (const MaterialHandle material : source.materials)
            {
                if (const auto replaced = store.replaceShader(material, *compilation.spirv))
                {
                    source.reloaded = true;
                }
                else if (result)
                {
                    result = updateFailed(source, replaced.error());
                }
            }
            return result;
        }

        MaterialCompiler compiler;
        // In the order first watched. One with no material left is kept, with its files and their times.
        std::vector<WatchedSource> sources;
        std::optional<std::chrono::steady_clock::time_point> lastCheck;
    };

    std::expected<MaterialReloader, ngen::Error> MaterialReloader::create()
    {
        auto compiler = MaterialCompiler::create();
        if (!compiler)
        {
            return std::unexpected(std::move(compiler.error()));
        }
        return MaterialReloader(std::make_unique<Impl>(std::move(*compiler)));
    }

    MaterialReloader::MaterialReloader(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
    MaterialReloader::~MaterialReloader() = default;
    MaterialReloader::MaterialReloader(MaterialReloader &&other) noexcept = default;
    MaterialReloader &MaterialReloader::operator=(MaterialReloader &&other) noexcept = default;

    std::expected<void, ngen::Error> MaterialReloader::watch(const MaterialHandle material, const MaterialSource &source,
                                                             const MaterialLayout &layout)
    {
        return impl_->watch(material, source, layout);
    }

    std::vector<MaterialReload> MaterialReloader::update(MaterialStore &store,
                                                         const std::chrono::steady_clock::time_point now)
    {
        return impl_->update(store, now);
    }

    std::expected<void, ngen::Error> enableMaterialReload(Renderer &renderer, rhi::MessageSink sink)
    {
        auto reloader = MaterialReloader::create();
        if (!reloader)
        {
            return std::unexpected(std::move(reloader.error()));
        }
        renderer.setFrameHook(std::make_unique<ReloadBeforeFrame>(
            std::move(*reloader), sink ? std::move(sink) : rhi::makeDefaultMessageSink()));
        return {};
    }
} // namespace ngen::renderer
