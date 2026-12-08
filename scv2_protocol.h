#pragma once
#include <stddef.h>
#include <string.h>

namespace Scv2Protocol {
// Explicit allowlist: arbitrary debug/CLI output is never treated as telemetry.
inline bool isTelemetry(const char *text, size_t size) {
    return size >= 3 && (memcmp(text, "T1,", 3) == 0 ||
                         memcmp(text, "T2,", 3) == 0 ||
                         memcmp(text, "D1,", 3) == 0);
}
} // namespace Scv2Protocol
