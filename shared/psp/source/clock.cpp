#include "psp/clock.hpp"

namespace
{
    /// Microseconds from 0001-01-01 to 1970-01-01: 719162 days.
    constexpr uint64_t UNIX_EPOCH_TICK = 62135596800000000ULL;
} // namespace

int64_t psp::unix_micros_from_tick(uint64_t tick) { return static_cast<int64_t>(tick) - static_cast<int64_t>(UNIX_EPOCH_TICK); }

int64_t psp::unix_seconds_from_tick(uint64_t tick)
{
    const int64_t micros = unix_micros_from_tick(tick);
    return micros >= 0 ? micros / 1000000 : -((-micros + 999999) / 1000000);
}

#ifdef PSP_CLOCK_HOOKS
// The plugin's and the app's clock: everything in libc, libstdc++, libcurl and mbedTLS that asks the time ends up here.
#include <psprtc.h>
#include <pspthreadman.h>
#include <sys/time.h>
#include <time.h>

namespace
{
    bool now(int64_t &seconds, int32_t &micros)
    {
        u64 tick = 0;
        if (sceRtcGetCurrentTick(&tick) < 0) { return false; }
        const int64_t total = psp::unix_micros_from_tick(tick);
        seconds             = total / 1000000;
        micros              = static_cast<int32_t>(total % 1000000);
        return true;
    }
} // namespace

extern "C"
{
    int gettimeofday(struct timeval *tv, void *)
    {
        int64_t seconds{};
        int32_t micros{};
        if (!now(seconds, micros)) { return -1; }
        if (tv)
        {
            tv->tv_sec  = static_cast<time_t>(seconds);
            tv->tv_usec = micros;
        }
        return 0;
    }
    int _gettimeofday(struct timeval *tv, void *zone) { return gettimeofday(tv, zone); }

    time_t time(time_t *out)
    {
        int64_t seconds{};
        int32_t micros{};
        const time_t value = now(seconds, micros) ? static_cast<time_t>(seconds) : static_cast<time_t>(-1);
        if (out) { *out = value; }
        return value;
    }

    int clock_gettime(clockid_t id, struct timespec *ts)
    {
        if (!ts) { return -1; }
        // The monotonic clock (std::chrono::steady_clock: the session's token age, the app's frame times) is the time since boot.
        if (id == CLOCK_MONOTONIC)
        {
            const SceInt64 micros = sceKernelGetSystemTimeWide();
            ts->tv_sec            = static_cast<time_t>(micros / 1000000);
            ts->tv_nsec           = static_cast<long>(micros % 1000000) * 1000;
            return 0;
        }
        int64_t seconds{};
        int32_t micros{};
        if (id != CLOCK_REALTIME || !now(seconds, micros)) { return -1; }
        ts->tv_sec  = static_cast<time_t>(seconds);
        ts->tv_nsec = static_cast<long>(micros) * 1000;
        return 0;
    }
}
#endif
