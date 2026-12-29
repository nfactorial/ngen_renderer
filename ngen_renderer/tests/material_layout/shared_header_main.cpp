// Spec: material-build. Behaviour changes go through it.
// Two source files including one generated header: each of its constants is one object in the program.
#include <textured.h>

const ngen::renderer::MaterialLayout *otherLayout();
const ngen::renderer::MaterialSource *otherSource();

int main()
{
    return otherLayout() == &textured_layout::kLayout && otherSource() == &textured_layout::kSource ? 0 : 1;
}
