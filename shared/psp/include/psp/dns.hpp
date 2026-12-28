// The PSP's own DNS lookup, its hardware half (psp/source/pspos/dns.cpp): what curl's gethostbyname reaches in the app and the plugin
// (both link with -Wl,--wrap=gethostbyname). It asks the servers psp::dns_servers names in turn over TCP (UDP replies never arrived on hardware), DNS_SERVER_MS each, so a lookup
// ends within a few seconds, answered or not, instead of waiting in sceNetResolver, which sometimes never returns (seen in plugin.log).
#pragma once

#include <atomic>
#include <string>

namespace psp
{
    /// @brief How long one server is waited for. A lookup that gets no answer ends within about 10 s (psp/dns_threads.hpp).
    constexpr int DNS_SERVER_MS = 3000;

    /// @brief One line per lookup (the name, the address and the server that answered, the time; or that none did) to this log.
    void dns_set_log(void (*log)(const char *line));

    /// @brief A lookup gives up, unanswered, as soon as this is raised (the plugin's halt: USB, a sleep, the XMB going away).
    void dns_set_stop(const std::atomic<bool> *stop);

    /// @brief The same for the lookups of the calling thread alone, beside the one for all. nullptr: it has none any more. One thread
    /// at a time can have one. RomMBridge's own.
    void dns_set_own_stop(const std::atomic<bool> *stop);

    /// @brief Whether the calling thread's last lookup was for this name and got the clear answer that it doesn't exist. False when
    /// no server answered.
    bool dns_name_missing(const std::string &name);
} // namespace psp
