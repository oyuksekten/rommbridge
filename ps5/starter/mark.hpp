// The place where the starter waits to be turned into the app.
#pragma once
#include <cstdint>

#include "../launcher/starter_mark.h"

extern "C" {

// Shows the helper this mark with this nonce until the processor's clock is there. When the helper comes, this never returns, and the app
// runs in this thread, on this stack. The wait is a loop and no call of the system: a thread that is stopped inside a call would first
// finish it when it goes on, with registers that the helper has already changed.
__attribute__((visibility("hidden"))) void rb_wait_at_mark(rb_mark* mark, uint64_t nonce, uint64_t clockEnd);

// Written by whoever uses it: the app that was put here has returned. It must not return itself.
__attribute__((visibility("hidden"))) void rb_app_returned(void);
}

namespace rb::ps5 {

inline uint64_t processor_clock() { return __builtin_ia32_rdtsc(); }

}  // namespace rb::ps5
