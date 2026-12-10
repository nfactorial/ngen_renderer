// Spec: example. Behaviour changes go through it.
#include "shader.h"

#include <SDL3/SDL.h>

#include <memory>
#include <string>

namespace example
{
    std::expected<std::vector<std::byte>, ngen::Error> loadShader(const char *const path)
    {
        // SDL_LoadFile reads the APK's assets on Android, and a plain file elsewhere.
        size_t size = 0;
        const std::unique_ptr<void, decltype(&SDL_free)> data(SDL_LoadFile(path, &size), &SDL_free);
        if (!data)
        {
            return std::unexpected(ngen::makeError(ngen::ErrorCode::NotFound,
                                                   std::string("could not read the shader \"") + path + "\": " +
                                                       SDL_GetError()));
        }

        const auto *const first = static_cast<const std::byte *>(data.get());
        std::vector<std::byte> bytes(first, first + size);
        return bytes;
    }
} // namespace example
