// Spec: audio-device. Behaviour changes go through it.
#pragma once

#include "miniaudio.h"

#include <ngen/error.h>

#include <string>

namespace ngen::audio
{
    // An error naming the miniaudio call that failed and its result.
    inline Error maError(const char *const call, const ma_result result)
    {
        return makeError(ErrorCode::Internal,
                         std::string(call) + " failed: " + ma_result_description(result) + " (" +
                             std::to_string(static_cast<int>(result)) + ")");
    }
} // namespace ngen::audio
