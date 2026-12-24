# Spec: material-build. Behaviour changes go through it.
cmake_minimum_required(VERSION 3.24)
#
# Checks a linked material's reflection (slangc's -reflection-json): every global parameter other than ngen's own must be
# the material's one ParameterBlock at set 2. Run by ngen_compile_material's link rule as
#   cmake -DREFLECTION=<file.json> -DSPIRV=<file.spv> -DOUTPUT_NAME=<name> -P material_reflection_check.cmake
# SPIRV is moved aside while the check runs and back only when it passes, so a failing check, or a script error, leaves
# no SPIR-V and the next build runs the rule again; a failure stops with a message naming the parameter.
#
# With -DLAYOUT_HEADER=<file.h> -DLAYOUT_NAMESPACE=<name>, the check passing, the script also writes the C++ header of the
# material's layout from the same reflection: the block's value size, each value field's offset and size, and each
# texture or sampler's binding. A block it cannot describe fails like a failed check, leaving no SPIR-V.

# ngen's own parameters, each identified by name, binding kind, set and binding together, so a material resource
# placed at an engine binding still fails. The entries are name|kind|set|binding (set and binding are empty for the push
# constants, which have neither; a specialization constant has no set, and its binding is its id).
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

if (LAYOUT_HEADER)
    # The block's value size is the uniform entry of its element type's sizes, absent when it has no values.
    set(parameterSize 0)
    set(fieldLines)
    set(resourceLines)
    set(layoutProblem)
    if (materialBlock)
        string(JSON element GET "${materialBlock}" type elementType)
        string(JSON sizeCount LENGTH "${element}" sizes)
        if (sizeCount GREATER 0)
            math(EXPR lastSize "${sizeCount} - 1")
            foreach (i RANGE ${lastSize})
                string(JSON sizeKind GET "${element}" sizes ${i} kind)
                if (sizeKind STREQUAL "uniform")
                    string(JSON parameterSize GET "${element}" sizes ${i} value)
                endif()
            endforeach()
        endif()

        string(JSON fieldCount LENGTH "${element}" fields)
        if (fieldCount GREATER 0)
            math(EXPR lastField "${fieldCount} - 1")
            foreach (i RANGE ${lastField})
                string(JSON field GET "${element}" fields ${i})
                string(JSON fieldName GET "${field}" name)
                string(JSON fieldType GET "${field}" type kind)
                # A field of a value and a resource (a struct) has no "binding", only a "bindings" array.
                string(JSON fieldBinding ERROR_VARIABLE noFieldBinding GET "${field}" binding)
                set(fieldBindingKind)
                if (NOT noFieldBinding)
                    string(JSON fieldBindingKind GET "${fieldBinding}" kind)
                endif()

                if (fieldBindingKind STREQUAL "uniform")
                    string(JSON offset GET "${fieldBinding}" offset)
                    string(JSON size GET "${fieldBinding}" size)
                    string(APPEND fieldLines
                        "        inline constexpr ngen::renderer::MaterialField ${fieldName}{${offset}, ${size}};\n")
                    continue()
                endif()

                set(resourceKind)
                if (fieldType STREQUAL "samplerState")
                    set(resourceKind Sampler)
                elseif (fieldType STREQUAL "resource")
                    # Texture2D is a texture2D with none of the keys that make it another texture type.
                    string(JSON shape GET "${field}" type baseShape)
                    set(textureKind "${shape}")
                    foreach (modifier IN ITEMS access array multisample feedback combined)
                        string(JSON modifierValue ERROR_VARIABLE noModifier GET "${field}" type ${modifier})
                        if (NOT noModifier)
                            if (modifier STREQUAL "access")
                                set(textureKind "${modifierValue} ${textureKind}")
                            else()
                                set(textureKind "${textureKind} ${modifier}")
                            endif()
                        endif()
                    endforeach()
                    if (textureKind STREQUAL shape AND shape STREQUAL "texture2D")
                        set(resourceKind SampledTexture)
                    else()
                        set(layoutProblem "'${fieldName}' is a ${textureKind} resource")
                    endif()
                elseif (fieldType STREQUAL "array")
                    set(layoutProblem "'${fieldName}' is an array of resources")
                elseif (fieldType STREQUAL "struct")
                    set(layoutProblem "'${fieldName}' is a struct holding resources")
                else()
                    set(layoutProblem "'${fieldName}' is a ${fieldType}")
                endif()
                if (layoutProblem)
                    break()
                endif()
                string(JSON resourceBinding GET "${fieldBinding}" index)
                string(APPEND resourceLines "        inline constexpr ngen::renderer::MaterialResource ${fieldName}"
                       "{${resourceBinding}, ngen::rhi::BindingKind::${resourceKind}};\n")
            endforeach()
        endif()
    endif()

    if (layoutProblem)
        file(REMOVE "${SPIRV}.checking")
        message(FATAL_ERROR
            "ngen_compile_material: ${OUTPUT_NAME}: ${layoutProblem}; LAYOUT_HEADER describes only value fields, "
            "Texture2D and SamplerState fields in a material's block")
    endif()
    file(WRITE "${LAYOUT_HEADER}"
"// Generated by ngen_compile_material from ${OUTPUT_NAME}'s reflection; do not edit.
#pragma once

#include <ngen/renderer/material_layout.h>

#include <cstddef>

namespace ${LAYOUT_NAMESPACE}
{
    inline constexpr std::size_t kParameterSize = ${parameterSize};

    namespace fields
    {
${fieldLines}    }

    namespace resources
    {
${resourceLines}    }
}
")
endif()
file(RENAME "${SPIRV}.checking" "${SPIRV}")
