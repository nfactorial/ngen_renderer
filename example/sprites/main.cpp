// Spec: example-sprites. Behaviour changes go through it.
#include "sprites.h"

#include "../support/scene.h"

#include <SDL3/SDL_main.h> // on Windows and Android, renames main to SDL_main; elsewhere SDL_MAIN_HANDLED keeps it as is

int main(int /*argc*/, char * /*argv*/[])
{
    example::Sprites scene;
    return example::run(scene);
}
