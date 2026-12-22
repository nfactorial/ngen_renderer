// Spec: material-build. Behaviour changes go through it.
// unlit_textured's first texture checked as the second.
#include <ngen/renderer/material_layout.h>

#include <textured.h>

NGEN_CHECK_MATERIAL_TEXTURE(1, baseTexture, baseSampler, textured_layout);
