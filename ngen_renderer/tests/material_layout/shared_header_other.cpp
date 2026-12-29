// Spec: material-build. Behaviour changes go through it.
// The second source file of shared_header_main.cpp's program.
#include <textured.h>

const ngen::renderer::MaterialLayout *otherLayout()
{
    return &textured_layout::kLayout;
}

const ngen::renderer::MaterialSource *otherSource()
{
    return &textured_layout::kSource;
}
