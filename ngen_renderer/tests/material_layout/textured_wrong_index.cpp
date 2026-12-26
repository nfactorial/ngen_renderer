// Spec: material-build. Behaviour changes go through it.
// unlit_textured's first texture checked at the second's index.
#include <ngen/renderer/material_layout.h>

#include <textured.h>

NGEN_CHECK_MATERIAL_TEXTURE(2, baseTexture, Texture2D, 1, textured_layout);
