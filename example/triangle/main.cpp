// Spec: example-triangle. Behaviour changes go through it.
#include "triangle.h"

#include "../support/failure.h"
#include "../support/scene.h"
#include "../support/shader.h"

#include <SDL3/SDL_main.h> // on Windows and Android, renames main to SDL_main; elsewhere SDL_MAIN_HANDLED keeps it as is

int main(int /*argc*/, char * /*argv*/[])
{
    // The shader is read before run starts SDL, so a missing one is reported before anything is created.
    auto shaderBytes = example::loadShader(example::kTriangleShaderPath);
    if (!shaderBytes)
    {
        example::reportFailure(shaderBytes.error().message.c_str());
        return 1;
    }

    example::Triangle scene(std::move(*shaderBytes));
    return example::run(scene);
}
