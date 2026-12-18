// Spec: example. Behaviour changes go through it.
#include "failure.h"

#include <SDL3/SDL.h>

#include <cstdio>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace example
{
    namespace
    {
#ifdef _WIN32
        // A GUI program started by double-clicking has no standard error handle, so stderr would show nothing.
        bool hasStandardError()
        {
            const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
            return handle != nullptr && handle != INVALID_HANDLE_VALUE;
        }
#endif
    } // namespace

    void reportFailure(const char *const message)
    {
#if defined(__ANDROID__)
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", message);
#else
        std::fprintf(stderr, "%s\n", message);
#ifdef _WIN32
        if (!hasStandardError())
        {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "nGen - Vulkan Test", message, nullptr);
        }
#endif
#endif
    }
} // namespace example
