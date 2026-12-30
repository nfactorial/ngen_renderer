// Spec: renderer. Behaviour changes go through it.
#pragma once

#include <ngen/error.h>

#include <string>

namespace ngen::renderer::tests
{
    inline bool mentions(const ngen::Error &error, const std::string &text)
    {
        return error.message.find(text) != std::string::npos;
    }
} // namespace ngen::renderer::tests
