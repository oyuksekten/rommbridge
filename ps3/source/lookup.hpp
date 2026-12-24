// Name lookups that a quit can end. libnet's own lookup asks a silent server again for 31 seconds, and nothing ends it earlier.
// Without anything of the console, so that the PC tests cover it. lookup_ps3.cpp has the rest.
#pragma once
#include <atomic>
#include <cstdint>

// Set it when quitting: a lookup that goes on ends within a second for each DNS server of the console, and no new one starts.
extern std::atomic<bool> stopLookups;

// Of all tries together: none starts after it. When the console ignores the setting for the length of a try, one can take 31
// seconds, and it is the only one then.
inline constexpr int64_t lookupMilliseconds = 10000;

// Calls look() until it finds something, and gives that or nullptr. Only a try that waited in vain is repeated: after an
// answer such as "no such name" another one would say the same.
template <typename Look, typename Again, typename Clock>
auto look_up_in_tries(const std::atomic<bool>& stop, Look look, Again again, Clock milliseconds) -> decltype(look()) {
    constexpr int64_t waited = 900;  // of the second that lookup_ps3.cpp gives a try
    const int64_t first = milliseconds();
    for (int64_t start = first; !stop && start - first < lookupMilliseconds; start = milliseconds()) {
        if (const auto found = look()) return found;
        if (!again() || milliseconds() - start < waited) break;
    }
    return nullptr;
}
