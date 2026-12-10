// Spec: example. Behaviour changes go through it.
#include "failure.h"

#include <SDL3/SDL.h>

#include <cstdio>

namespace example
{
    void reportFailure(const char *const message)
    {
#ifdef __ANDROID__
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", message);
#else
        std::fprintf(stderr, "%s\n", message);
#endif
    }
} // namespace example
