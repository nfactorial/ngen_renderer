// Spec: example. Behaviour changes go through it.
#include "pipeline_cache_file.h"

#include <SDL3/SDL.h>

#include <memory>

namespace example
{
    std::expected<std::vector<std::byte>, ngen::Error> readPipelineCacheFile(const std::string &path)
    {
        size_t size = 0;
        const std::unique_ptr<void, decltype(&SDL_free)> data(SDL_LoadFile(path.c_str(), &size), &SDL_free);
        if (!data)
        {
            // Taken before SDL_GetPathInfo, which sets its own error when there is nothing there.
            const std::string reason = SDL_GetError();
            SDL_PathInfo info;
            if (!SDL_GetPathInfo(path.c_str(), &info))
            {
                return std::vector<std::byte>{};
            }
            return std::unexpected(ngen::makeError(
                ngen::ErrorCode::Internal, "could not read the pipeline cache \"" + path + "\": " + reason));
        }

        const auto *const first = static_cast<const std::byte *>(data.get());
        return std::vector<std::byte>(first, first + size);
    }

    std::expected<void, ngen::Error> writePipelineCacheFile(const std::string &path,
                                                            const std::span<const std::byte> data)
    {
        if (!SDL_SaveFile(path.c_str(), data.data(), data.size()))
        {
            return std::unexpected(ngen::makeError(
                ngen::ErrorCode::Internal, "could not write the pipeline cache \"" + path + "\": " + SDL_GetError()));
        }
        return {};
    }
} // namespace example
