// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>

#include <cstddef>
#include <expected>
#include <vector>

namespace example
{
    // Reads a compiled shader, relative to the working directory; on Android, resolved in the APK's assets.
    // NotFound, naming the path, when it cannot be read (SDL's error appended).
    [[nodiscard]] std::expected<std::vector<std::byte>, ngen::Error> loadShader(const char *path);
} // namespace example
