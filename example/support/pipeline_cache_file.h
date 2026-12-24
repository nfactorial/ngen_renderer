// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace example
{
    // The bytes of the saved pipeline cache at `path` (UTF-8), or none when there is no file there. Internal, naming
    // the path, when there is one and it cannot be read.
    [[nodiscard]] std::expected<std::vector<std::byte>, ngen::Error> readPipelineCacheFile(const std::string &path);

    // Replaces the file at `path` with `data`. Internal, naming the path, when it cannot be written.
    [[nodiscard]] std::expected<void, ngen::Error> writePipelineCacheFile(const std::string &path,
                                                                          std::span<const std::byte> data);
} // namespace example
