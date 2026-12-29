// Spec: material-reload. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/material.h>
#include <ngen/renderer/material_layout.h>
#include <ngen/renderer/renderer.h>
#include <ngen/rhi/device.h>

#include <chrono>
#include <expected>
#include <memory>
#include <string>
#include <vector>

namespace ngen::renderer
{
    // One source `update` tried: the path of the material's source, as the source gave it, and whether every material
    // watched with it now draws with it.
    struct MaterialReload
    {
        std::string material;
        std::expected<void, ngen::Error> result;
    };

    // Changes what a running game's materials draw when their Slang source is saved: it watches the files each material
    // is compiled from, compiles a changed one in process and gives the result to the material store. An edit that does
    // not compile, or that changes the parameter layout, is reported and the old look stays. For desktop development
    // builds: a game ships without the compiler by not linking this library.
    //
    // It finds in the store each material created with a `build`, whenever that was, and reloads its source until the
    // last material sharing its shader is destroyed. One created without must be given to watch. A game that draws
    // through a Renderer needs neither this class nor its calls: enableMaterialReload, below, makes them.
    //
    // Everything runs on the calling thread, which a reload blocks for about 0.1 s for each source.
    class MaterialReloader
    {
    public:
        // Starts Slang, which takes about 0.1 s; Internal when it cannot be started.
        [[nodiscard]] static std::expected<MaterialReloader, ngen::Error> create();

        // A moved-from reloader may only be destroyed or assigned to.
        ~MaterialReloader();
        MaterialReloader(const MaterialReloader &) = delete;
        MaterialReloader &operator=(const MaterialReloader &) = delete;
        MaterialReloader(MaterialReloader &&other) noexcept;
        MaterialReloader &operator=(MaterialReloader &&other) noexcept;

        // For a material whose shader has no `build` in the store. Watching one that has is the caller's mistake, which
        // nothing checks: update finds those itself.
        //
        // Watches a material built from that source, with that layout: kSource and kLayout of the layout header
        // ngen_compile_material writes. Both are copied. A relative path of the source is taken from the folder of the
        // top CMake project this library was built in, as the header's are, whatever the working directory. Of
        // materials that share a shader, one is watched. Watching a handle again replaces what it was watched with.
        //
        // A source not watched yet is loaded, to learn which files it reads. One that does not load is watched all the
        // same, and the next update that looks at the files returns the failure. What the material draws is left as it
        // was built until a file changes, unless update has reloaded the source already: then the next look reloads it,
        // so that this material catches up with the others.
        //
        // InvalidArgument naming `material` for a null handle, or `source` for one with no material path.
        [[nodiscard]] std::expected<void, ngen::Error> watch(MaterialHandle material, const MaterialSource &source,
                                                             const MaterialLayout &layout);

        // Called between frames, typically before each: looks at the files when 250 ms or more have passed since it
        // last did, by `now`, and reloads each source of which a file has changed, once its changed files are no longer
        // being written. Returns one entry for each source it tried, in the order first watched, a failure's message
        // beginning `update: <the material's path>: `; between looks it is empty and reads no file.
        //
        // Each look first watches, as watch does, the materials of the store's builtMaterials() not watched yet. So an
        // edit saved before the first look after a material is made counts as part of what it was built from, and shows
        // with the next edit.
        //
        // `store` is the one the handles are of. A material it no longer contains is forgotten. One whose shader cannot
        // be replaced keeps its old look, the source's other materials are still replaced, and the entry holds the
        // first error.
        [[nodiscard]] std::vector<MaterialReload> update(
            MaterialStore &store, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    private:
        // Holds the compiler and the sources watched.
        struct Impl;

        explicit MaterialReloader(std::unique_ptr<Impl> impl);

        std::unique_ptr<Impl> impl_;
    };

    // Reloads the renderer's materials from here on: makes a reloader and gives it to the renderer as its frame hook, so
    // that every render first calls its update. The renderer owns it, and calling this again replaces it. Each entry of
    // update goes to the sink, a failure as an Error holding its message and a success as an Info, `reloaded <the
    // material's path>`. An empty sink means makeDefaultMessageSink(), which drops the Info.
    //
    // MaterialReloader::create's error when Slang cannot be started, leaving the renderer's hook as it was.
    [[nodiscard]] std::expected<void, ngen::Error> enableMaterialReload(Renderer &renderer, rhi::MessageSink sink = {});
} // namespace ngen::renderer
