# Spec: material-build. Behaviour changes go through it.
cmake_minimum_required(VERSION 3.24)
#
# Checks a linked material's reflection (slangc's -reflection-json): every global parameter other than ngen's own must be
# the material's one ParameterBlock at set 2. Run by ngen_compile_material's link rule as
#   cmake -DREFLECTION=<file.json> -DSPIRV=<file.spv> -DOUTPUT_NAME=<name> -P material_reflection_check.cmake
# SPIRV is moved aside while the check runs and back only when it passes, so a failing check, or a script error, leaves
# no SPIR-V and the next build runs the rule again; a failure stops with a message naming the parameter.

# ngen's own parameters, each identified by name, binding kind, set and binding together, so a material resource
# placed at an engine binding still fails. The entries are name|kind|set|binding (set and binding are empty for the push
# constants, which have neither).
set(engineParameters
    "frame|descriptorTableSlot|0|0"
    "lightPool|descriptorTableSlot|0|1"
    "camera|descriptorTableSlot|1|0"
    "meshConstants|pushConstantBuffer||")

file(RENAME "${SPIRV}" "${SPIRV}.checking")
file(READ "${REFLECTION}" reflection)
string(JSON parameterCount LENGTH "${reflection}" parameters)

# Sets bindingKind, set and index from one binding object. slangc leaves "space" out for set 0, and a block's binding
# index is its set.
function(readBinding binding)
    string(JSON kind GET "${binding}" kind)
    set(set 0)
    set(index "")
    if (kind STREQUAL "subElementRegisterSpace")
        string(JSON set GET "${binding}" index)
    elseif (kind STREQUAL "descriptorTableSlot")
        string(JSON space ERROR_VARIABLE noSpace GET "${binding}" space)
        if (NOT noSpace)
            set(set ${space})
        endif()
        string(JSON index GET "${binding}" index)
    endif()
    set(bindingKind ${kind} PARENT_SCOPE)
    set(set ${set} PARENT_SCOPE)
    set(index ${index} PARENT_SCOPE)
endfunction()

set(blockCount 0)
set(problem)
math(EXPR last "${parameterCount} - 1")
foreach (i RANGE ${last})
    string(JSON parameter GET "${reflection}" parameters ${i})
    string(JSON name GET "${parameter}" name)
    string(JSON typeKind GET "${parameter}" type kind)

    # A variable of one category has a "binding"; one that uses several (a struct of a value and a texture) has a
    # "bindings" array, of which the descriptor slot, if any, says where it is.
    string(JSON binding ERROR_VARIABLE noBinding GET "${parameter}" binding)
    if (noBinding)
        set(bindingKind uniform)
        set(set 0)
        set(index "")
        string(JSON bindingCount LENGTH "${parameter}" bindings)
        math(EXPR lastBinding "${bindingCount} - 1")
        foreach (b RANGE ${lastBinding})
            string(JSON entry GET "${parameter}" bindings ${b})
            string(JSON entryKind GET "${entry}" kind)
            if (entryKind STREQUAL "descriptorTableSlot")
                readBinding("${entry}")
                break()
            endif()
        endforeach()
    else()
        readBinding("${binding}")
    endif()

    if (bindingKind STREQUAL "pushConstantBuffer")
        set(key "${name}|pushConstantBuffer||")
    else()
        set(key "${name}|${bindingKind}|${set}|${index}")
    endif()
    list(FIND engineParameters "${key}" engineIndex)
    if (NOT engineIndex EQUAL -1)
        continue()
    endif()

    if (typeKind STREQUAL "parameterBlock" AND bindingKind STREQUAL "subElementRegisterSpace")
        math(EXPR blockCount "${blockCount} + 1")
        if (set EQUAL 2 AND blockCount EQUAL 1)
            continue()
        endif()
        set(problem "'${name}' is a ParameterBlock at set ${set}")
    elseif (bindingKind STREQUAL "pushConstantBuffer")
        set(problem "'${name}' is a push constant")
    elseif (bindingKind STREQUAL "descriptorTableSlot")
        set(problem "'${name}' is at set ${set} binding ${index}")
    elseif (bindingKind STREQUAL "uniform")
        # A loose value: slangc gathers these into a global uniform buffer of its own, and reflection gives them an
        # offset in it but no set or binding.
        set(problem "'${name}' is a loose value in the global uniform buffer")
    else()
        set(problem "'${name}' is bound as ${bindingKind}")
    endif()
    break()
endforeach()

if (problem)
    file(REMOVE "${SPIRV}.checking")
    message(FATAL_ERROR
        "ngen_compile_material: ${OUTPUT_NAME}: ${problem}; a material's resources belong in its ParameterBlock at set 2")
endif()
file(RENAME "${SPIRV}.checking" "${SPIRV}")
