// Spec: example. Behaviour changes go through it.
#pragma once

#include <ngen/rhi/device.h>

namespace example
{
    // The sink an example's device reports to: warnings and errors as the default sink writes them, and, when
    // `verbose`, Info messages to stderr as "info: <message>".
    [[nodiscard]] ngen::rhi::MessageSink makeMessageSink(bool verbose);
} // namespace example
