// Spec: example-upscaled. Behaviour changes go through it.
#include "upscaled.h"

#include "../support/failure.h"
#include "../support/scene.h"
#include "../support/shader.h"

#include <SDL3/SDL_main.h> // on Windows and Android, renames main to SDL_main; elsewhere SDL_MAIN_HANDLED keeps it as is

#include <span>
#include <utility>

int main(const int argc, char *argv[])
{
    // The arguments without the program's name.
    const std::span<const char *const> arguments =
        std::span<const char *const>(argv, static_cast<size_t>(argc)).subspan(argc > 0 ? 1 : 0);
    const auto options = example::parseUpscaledOptions(arguments);
    if (!options)
    {
        example::reportFailure(options.error().message.c_str());
        return 1;
    }

    // The material is read before run starts SDL, so a missing one is reported before anything is created.
    auto materialBytes = example::loadShader(example::kDieMaterialPath);
    if (!materialBytes)
    {
        example::reportFailure(materialBytes.error().message.c_str());
        return 1;
    }

    example::Upscaled scene(std::move(*materialBytes), *options);
    return example::run(scene, {.renderer = example::upscaledConfiguration(options->sampleCount)});
}
