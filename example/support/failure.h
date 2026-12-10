// Spec: example. Behaviour changes go through it.
#pragma once

namespace example
{
    // Prints a failure once: to stderr, or on Android, where stderr goes nowhere useful, to logcat.
    void reportFailure(const char *message);
} // namespace example
