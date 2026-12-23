// The PSP's wall clock for libc. In a vsh plugin, libcglue's gettimeofday (so time(), and mbedTLS's certificate dates with it) answers
// 1970-01-01 plus the time of day, with no date, while the RTC is right (seen on hardware: time()=24046, a time of day, against a right RTC date).
// psp/source/pspos/clock.cpp, built with PSP_CLOCK_HOOKS, therefore defines gettimeofday, _gettimeofday, time and clock_gettime from
// sceRtcGetCurrentTick, the way heap.cpp defines malloc.
#pragma once
#include <cstdint>

namespace psp
{
    /// @brief sceRtcGetCurrentTick counts microseconds since 0001-01-01T00:00:00Z (UTC). Returns microseconds since 1970-01-01T00:00:00Z,
    /// negative before it.
    int64_t unix_micros_from_tick(uint64_t tick);
    /// @brief The same in whole seconds (rounded toward the past).
    int64_t unix_seconds_from_tick(uint64_t tick);
} // namespace psp
