// Spec: example. Behaviour changes go through it.
#include "message_sink.h"

#include <cstdio>
#include <string_view>

namespace example
{
    ngen::rhi::MessageSink makeMessageSink(const bool verbose)
    {
        return [verbose, standard = ngen::rhi::makeDefaultMessageSink()](const ngen::rhi::Severity severity,
                                                                         const std::string_view message) {
            if (verbose && severity == ngen::rhi::Severity::Info)
            {
                std::fprintf(stderr, "info: %.*s\n", static_cast<int>(message.size()), message.data());
                return;
            }
            standard(severity, message);
        };
    }
} // namespace example
