// The PSP's own DNS lookup, its pure half (psp/source/dns_message.cpp, host tested): the query a lookup sends, the answer it reads back,
// and the servers it asks in turn. The hardware half (psp/source/pspos/dns.cpp) sends it over TCP with a time limit per server, and is
// what curl's gethostbyname reaches (linked with --wrap): the PSP's sceNetResolver sometimes never returns, whatever timeout it is given
// (plugin.log: a lookup with 5 s and 2 retries still waiting minutes later), and a run stuck there holds the Wi-Fi.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace psp
{
    using Ipv4 = std::array<uint8_t, 4>;

    /// @brief A standard query (recursion desired) for name's A record, with this id. Empty when name can't be asked: empty, a label
    /// that is empty or longer than 63 bytes, or more than 253 bytes in all. One trailing dot is allowed.
    std::vector<uint8_t> dns_query(uint16_t id, const std::string &name);

    /// @brief The first A record (class IN, 4 bytes) in an answer to the query with this id. nullopt when the bytes aren't that answer:
    /// too short, another id, not a response, an error code, cut short anywhere, or no A record among the answers (a CNAME alone,
    /// say). Names may be compressed (RFC 1035 4.1.4); a pointer loop or a pointer past the end is a bad answer, never a hang.
    std::optional<Ipv4> dns_first_a(const uint8_t *data, size_t size, uint16_t id);

    /// @brief What an answer to the query with this id says of the name (RFC 1035 4.1.1). Nothing: it isn't that answer, or the server
    /// couldn't or didn't want to say (SERVFAIL, REFUSED). Exists: also without an A record.
    enum class DnsName { Nothing, Exists, Missing };
    DnsName dns_name_state(const uint8_t *data, size_t size, uint16_t id);

    /// @brief A dotted IPv4 literal ("142.250.1.1"): four decimal parts 0..255, nothing else. nullopt otherwise.
    std::optional<Ipv4> parse_ipv4(const std::string &text);

    /// @brief The servers a lookup asks, in turn: the network's first and second DNS server (Wi-Fi's DHCP or the connection's manual
    /// setting, as text), then 1.1.1.1. Each once, in that order; text that isn't an address, and 0.0.0.0, is left out.
    std::vector<Ipv4> dns_servers(const std::string &primary, const std::string &secondary);

    /// @brief "a.b.c.d".
    std::string ipv4_text(const Ipv4 &address);
} // namespace psp
