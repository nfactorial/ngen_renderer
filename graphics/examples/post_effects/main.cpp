// Spec: example-post-effects. Behaviour changes go through it.
#include "post_effects.h"

#include "../support/failure.h"
#include "../support/scene.h"
#include "../support/shader.h"

#include <SDL3/SDL_main.h> // on Windows and Android, renames main to SDL_main; elsewhere SDL_MAIN_HANDLED keeps it as is

#include <utility>

int main(int /*argc*/, char * /*argv*/[])
{
    // Both files are read before run starts SDL, so a missing one is reported before anything is created.
    auto materialBytes = example::loadShader(example::kGlowMaterialPath);
    if (!materialBytes)
    {
        example::reportFailure(materialBytes.error().message.c_str());
        return 1;
    }
    auto effectBytes = example::loadShader(example::kPostEffectsShaderPath);
    if (!effectBytes)
    {
        example::reportFailure(effectBytes.error().message.c_str());
        return 1;
    }

    example::PostEffects scene(std::move(*materialBytes), std::move(*effectBytes));
    return example::run(scene, {.renderer = example::postEffectsConfiguration()});
}
