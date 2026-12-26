// Spec: example. Behaviour changes go through it.
#pragma once

#include <cstddef>
#include <span>
#include <type_traits>
#include <vector>

namespace example
{
    // The bytes of a material's parameter struct, as a MaterialDescription's or an instance's `parameters` takes them.
    // Only a trivially copyable struct or class is accepted: anything else does not compile.
    template <typename T>
        requires std::is_class_v<T> && std::is_trivially_copyable_v<T>
    [[nodiscard]] std::vector<std::byte> parameterBytes(const T &parameters)
    {
        const auto bytes = std::as_bytes(std::span(&parameters, 1));
        return {bytes.begin(), bytes.end()};
    }
} // namespace example
