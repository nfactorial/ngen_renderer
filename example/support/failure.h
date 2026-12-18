// Spec: example. Behaviour changes go through it.
#pragma once

namespace example
{
    // Prints a failure once: to stderr, or on Android, where stderr goes nowhere useful, to logcat. On Windows it is also
    // shown in a message box (returning once dismissed) when the process has no standard error handle.
    void reportFailure(const char *message);
} // namespace example
