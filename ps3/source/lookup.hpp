// Name lookups that a quit can end. libnet's own lookup asks a silent server again for 31 seconds, and nothing ends it earlier.
// Without anything of the console, so that the PC tests cover it. lookup_ps3.cpp has the rest.
#pragma once
#include <atomic>
#include <cstdint>

// Set it when quitting: a lookup that goes on ends within a second for each DNS server of the console, and no new one starts.
extern std::atomic<bool> stopLookups;

inline constexpr int lookupTries = 10;

// Calls look() until it finds something, and gives that or nullptr. Only a try that waited in vain is repeated: after an
// answer such as "no such name" another one would say the same.
template <typename Look, typename Again, typename Clock>
auto look_up_in_tries(const std::atomic<bool>& stop, Look look, Again again, Clock milliseconds) -> decltype(look()) {
    constexpr int64_t waited = 900;  // of the second that lookup_ps3.cpp gives a try
    for (int i = 0; i < lookupTries && !stop; ++i) {
        const int64_t start = milliseconds();
        if (const auto found = look()) return found;
        if (!again() || milliseconds() - start < waited) break;
    }
    return nullptr;
}
