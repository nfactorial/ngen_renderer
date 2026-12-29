// Spec: material-reload. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>
#include <ngen/renderer/material_layout.h>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace ngen::renderer
{
    // When the file was last written; empty when there is no file of that path.
    [[nodiscard]] std::optional<std::filesystem::file_time_type> modificationTime(const std::filesystem::path &path);

    // A file a load or a compile asked for, and its modification time read just before the file was. The time is empty
    // for a file that could not be read.
    struct SourceFile
    {
        std::filesystem::path path;
        std::optional<std::filesystem::file_time_type> time;
    };

    // `files` is every path asked for, each once, whether or not the file exists and whether or not the load or the
    // compile succeeded. The material's source and forward.slang are always among them.
    struct Loading
    {
        std::expected<void, ngen::Error> result;
        std::vector<SourceFile> files;
    };

    struct Compilation
    {
        std::expected<std::vector<std::byte>, ngen::Error> spirv;
        std::vector<SourceFile> files;
    };

    // Compiles a material from its Slang source, ngen's own modules included, to the SPIR-V ngen_compile_material would
    // make of it. The only code of the library that uses Slang. Each call reads every file again.
    class MaterialCompiler
    {
    public:
        // Makes Slang's global session, which serves the compiler's life; Internal when it cannot be made.
        [[nodiscard]] static std::expected<MaterialCompiler, ngen::Error> create();

        // A moved-from compiler may only be destroyed or assigned to.
        ~MaterialCompiler();
        MaterialCompiler(const MaterialCompiler &) = delete;
        MaterialCompiler &operator=(const MaterialCompiler &) = delete;
        MaterialCompiler(MaterialCompiler &&other) noexcept;
        MaterialCompiler &operator=(MaterialCompiler &&other) noexcept;

        // InvalidArgument holding Slang's diagnostics for a source that does not load, link or generate code, or naming
        // the first difference for one whose parameter layout is not `expected`; Internal when Slang fails and does not
        // say why.
        [[nodiscard]] Compilation compile(const MaterialSource &source, const MaterialLayout &expected);

        // Loads the modules compile would, failing as it does, and goes no further.
        [[nodiscard]] Loading load(const MaterialSource &source);

    private:
        // Holds the global session, so that this header names no Slang type.
        struct Impl;

        explicit MaterialCompiler(std::unique_ptr<Impl> impl);

        std::unique_ptr<Impl> impl_;
    };
} // namespace ngen::renderer
