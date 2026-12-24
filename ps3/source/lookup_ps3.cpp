// curl's gethostbyname on the PS3. ps3/Makefile puts it in with --wrap.
#include "lookup.hpp"

#include <net/net.h>
#include <net/netdb.h>
#include <sys/systime.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>

// Not in PSL1GHT's headers. Seconds of the first wait, which doubles, and how many times each server is asked. libnet keeps
// the setting for each thread.
extern "C" s32 netSetResolverConfigurations(s32 seconds, s32 times, s32 flags);
extern "C" void* __netMemory;  // of PSL1GHT: null when libnet didn't start, and then no call to it is safe

std::atomic<bool> stopLookups{false};

namespace {

// For each thread, as libnet's own result. PSL1GHT's gethostbyname has one for all of them, so that a thread could get the
// address that another one asked for.
struct Found {
    hostent host;
    char name[256];
    char addresses[8][4];
    char* list[9];
    char* aliases[1];
};
thread_local Found found;

template <typename T>
T* pointer(u32 address) {
    return reinterpret_cast<T*>(static_cast<uintptr_t>(address));
}

hostent* copy_of(const net_hostent& from) {
    if (from.h_addrtype != AF_INET || from.h_length != 4) return nullptr;
    std::snprintf(found.name, sizeof found.name, "%s", from.h_name ? pointer<const char>(from.h_name) : "");
    const u32* addresses = pointer<const u32>(from.h_addr_list);
    size_t count = 0;
    for (; count < std::size(found.addresses) && addresses[count] != 0; ++count) {
        std::memcpy(found.addresses[count], pointer<const char>(addresses[count]), 4);
        found.list[count] = found.addresses[count];
    }
    found.list[count] = nullptr;
    found.aliases[0] = nullptr;
    found.host = {found.name, found.aliases, AF_INET, 4, found.list};
    return &found.host;
}

}  // namespace

extern "C" hostent* __wrap_gethostbyname(const char* name) {
    if (!__netMemory) return nullptr;
    // When this fails, a lookup takes as long as libnet likes.
    netSetResolverConfigurations(1, 1, 0);
    const net_hostent* host = look_up_in_tries(
        stopLookups, [name] { return netGetHostByName(name); }, [] { return net_h_errno == TRY_AGAIN; },
        [] { return static_cast<int64_t>(sysGetSystemTime()) / 1000; });
    return host ? copy_of(*host) : nullptr;
}
