// Spec: material-build. Behaviour changes go through it.
// A material with no ParameterBlock: nothing in its layout.
// The generated header comes first, to show it compiles on its own.
#include <no_block.h>

static_assert(no_block_layout::kParameterSize == 0);
static_assert(no_block_layout::kLayout.parameterSize == 0);
static_assert(no_block_layout::kLayout.fields.empty());
static_assert(no_block_layout::kLayout.resources.empty());
static_assert(no_block_layout::kSource.model.empty());

// A default MaterialBuild names no build; a header's does.
static_assert(ngen::renderer::MaterialBuild{}.source.material.empty());
static_assert(!no_block_layout::kBuild.source.material.empty());
