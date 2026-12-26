// Spec: material-build. Behaviour changes go through it.
// An array of four textures checked as three.
#include <ngen/renderer/material_layout.h>

#include <every_kind.h>

NGEN_CHECK_MATERIAL_TEXTURE(11, set, Texture2D, 3, every_kind_layout);
