# Checks EXECUTABLE (a Windows PE file) has the Windows GUI subsystem (2), so it opens no console. The subsystem is the
# 16-bit field at offset 68 of the optional header, which follows the 4-byte signature and 20-byte file header at the
# offset stored at 0x3C.
file(READ "${EXECUTABLE}" header LIMIT 1024 HEX)

function(read_le value_var offset size)
    set(value 0)
    math(EXPR last "${size} - 1")
    foreach (i RANGE ${last})
        math(EXPR hex_index "(${offset} + ${size} - 1 - ${i}) * 2")
        string(SUBSTRING "${header}" ${hex_index} 2 byte)
        math(EXPR value "(${value} << 8) + 0x${byte}")
    endforeach()
    set(${value_var} ${value} PARENT_SCOPE)
endfunction()

read_le(pe_offset 0x3C 4)
math(EXPR subsystem_offset "${pe_offset} + 4 + 20 + 68")
read_le(subsystem ${subsystem_offset} 2)

if (NOT subsystem EQUAL 2)
    message(FATAL_ERROR "${EXECUTABLE} has subsystem ${subsystem}, expected 2 (Windows GUI).")
endif()
