# Spec: renderer. Behaviour changes go through it.
# Writes a C++ source file defining a binary file's bytes as an array.
# Run with: cmake -DINPUT=<file> -DOUTPUT=<cpp> -DSYMBOL=<name> -P embed_binary.cmake
# The source defines `const unsigned char <SYMBOL>[]` and `const size_t <SYMBOL>Size` in namespace ngen::renderer.
file(READ "${INPUT}" contents HEX)
string(LENGTH "${contents}" hexLength)
math(EXPR byteCount "${hexLength} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${contents}")
file(WRITE "${OUTPUT}"
"// Generated from ${INPUT}; do not edit.
#include <cstddef>

namespace ngen::renderer
{
    extern const unsigned char ${SYMBOL}[];
    extern const size_t ${SYMBOL}Size;

    const unsigned char ${SYMBOL}[] = {${bytes}};
    const size_t ${SYMBOL}Size = ${byteCount};
} // namespace ngen::renderer
")
