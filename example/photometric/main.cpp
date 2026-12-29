// Spec: example-photometric. Behaviour changes go through it.
#include "photometric.h"

#include "../support/failure.h"
#include "../support/scene.h"
#include "../support/shader.h"

#include <SDL3/SDL_main.h> // on Windows and Android, renames main to SDL_main; elsewhere SDL_MAIN_HANDLED keeps it as is

#include <utility>

int main(int /*argc*/, char * /*argv*/[])
{
    // The material is read before run starts SDL, so a missing one is reported before anything is created.
    auto materialBytes = example::loadShader(example::kIvoryMaterialPath);
    if (!materialBytes)
    {
        example::reportFailure(materialBytes.error().message.c_str());
        return 1;
    }

    example::Photometric scene(std::move(*materialBytes));
    return example::run(scene, {.renderer = example::photometricConfiguration()});
}
