# Spec: material-build. Behaviour changes go through it.
cmake_minimum_required(VERSION 3.24)
#
# Checks a linked material's reflection (slangc's -reflection-json): every global parameter other than ngen's own must be
# the material's one ParameterBlock at set 2. Run by ngen_compile_material's link rule as
#   cmake -DREFLECTION=<file.json> -DSPIRV=<file.spv> -DOUTPUT_NAME=<name> -P material_reflection_check.cmake
# SPIRV is moved aside while the check runs and back only when it passes, so a failing check, or a script error, leaves
# no SPIR-V and the next build runs the rule again; a failure stops with a message naming the parameter.
#
# The check then goes through the block's fields (material_block_check.cmake): each must be a value or a resource shaders
# only read and ngen can bind.
#
# With -DLAYOUT_HEADER=<file.h> -DLAYOUT_NAMESPACE=<name> -DMATERIAL_SOURCE=<file.slang> -DMODEL_SOURCE=<model.slang>,
# the checks passing, the script also writes the C++ header of the material's layout from the same reflection, and of
# those sources (material_layout_header.cmake). Both sources are relative to the top project's folder. MODEL_SOURCE is
# empty for one of ngen's models, and both are empty for a material that cannot be reloaded.

# ngen's own parameters, each identified by name, binding kind, set and binding together, so a material resource
# placed at an engine binding still fails. The entries are name|kind|set|binding (set and binding are empty for the push
# constants, which have neither; a specialization constant has no set, and its binding is its id).
# ngen_material_reload/source/material_compiler.cpp lists them too.
set(engineParameters
    "frame|descriptorTableSlot|0|0"
    "lightPool|descriptorTableSlot|0|1"
    "camera|descriptorTableSlot|1|0"
    "meshConstants|pushConstantBuffer||"
    "alphaTest|specializationConstant||0"
    "alphaCutoff|specializationConstant||1"
    "alphaFades|specializationConstant||2")

file(RENAME "${SPIRV}" "${SPIRV}.checking")
file(READ "${REFLECTION}" reflection)
string(JSON parameterCount LENGTH "${reflection}" parameters)

# Sets bindingKind, set and index from one binding object. slangc leaves "space" out for set 0, a block's binding
# index is its set, and a specialization constant's is its id.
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
    elseif (kind STREQUAL "specializationConstant")
        set(set "")
        string(JSON index GET "${binding}" index)
    endif()
    set(bindingKind ${kind} PARENT_SCOPE)
    set(set ${set} PARENT_SCOPE)
    set(index ${index} PARENT_SCOPE)
endfunction()

set(blockCount 0)
set(materialBlock)
set(problem)
if (parameterCount GREATER 0)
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
            if (bindingCount GREATER 0)
                math(EXPR lastBinding "${bindingCount} - 1")
                foreach (b RANGE ${lastBinding})
                    string(JSON entry GET "${parameter}" bindings ${b})
                    string(JSON entryKind GET "${entry}" kind)
                    if (entryKind STREQUAL "descriptorTableSlot")
                        readBinding("${entry}")
                        break()
                    endif()
                endforeach()
            endif()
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
                set(materialBlock "${parameter}")
                continue()
            endif()
            set(problem "'${name}' is a ParameterBlock at set ${set}")
        elseif (bindingKind STREQUAL "pushConstantBuffer")
            set(problem "'${name}' is a push constant")
        elseif (bindingKind STREQUAL "descriptorTableSlot")
            set(problem "'${name}' is at set ${set} binding ${index}")
        elseif (bindingKind STREQUAL "uniform")
            # A loose value: reflection gives it an offset but no set or binding, so no buffer is named.
            set(problem "'${name}' is a loose value")
        else()
            set(problem "'${name}' is bound as ${bindingKind}")
        endif()
        break()
    endforeach()
endif()

if (problem)
    file(REMOVE "${SPIRV}.checking")
    message(FATAL_ERROR
        "ngen_compile_material: ${OUTPUT_NAME}: ${problem}; a material's resources belong in its ParameterBlock at set 2")
endif()

# Included only now, with the SPIR-V moved aside, so that an error in either leaves none.
include("${CMAKE_CURRENT_LIST_DIR}/material_block_check.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/material_layout_header.cmake")

checkMaterialBlock("${materialBlock}")
if (blockProblem)
    file(REMOVE "${SPIRV}.checking")
    message(FATAL_ERROR
        "ngen_compile_material: ${OUTPUT_NAME}: ${blockProblem}; a material's block holds values, "
        "textures, samplers, read-only buffers and fixed-size arrays of these")
endif()

if (LAYOUT_HEADER)
    readParameterSize("${materialBlock}")
    writeLayoutHeader("${parameterSize}" "${valueFields}" "${resourceFields}")
endif()
file(RENAME "${SPIRV}.checking" "${SPIRV}")
