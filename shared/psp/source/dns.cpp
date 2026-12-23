#include "psp/dns.hpp"
#include "psp/dns_message.hpp"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pspkernel.h>
#include <pspnet_apctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace
{
    /// The PSP's SO_NONBLOCK (pspsdk's sys/socket.h has it as 0x1009; not every header set names it).
    constexpr int SOCKET_NONBLOCK = 0x1009;

    void (*g_log)(const char *line){};
    const std::atomic<bool> *g_stop{};

    void say(const char *format, ...)
    {
        if (!g_log) { return; }
        char line[200];
        va_list args;
        va_start(args, format);
        std::vsnprintf(line, sizeof(line), format, args);
        va_end(args);
        g_log(line);
    }

    unsigned ms_since(uint64_t start) { return static_cast<unsigned>((sceKernelGetSystemTimeWide() - start) / 1000); }

    bool stopped() { return g_stop && g_stop->load(); }

    /// One of the network's DNS servers as apctl reports it (Wi-Fi's DHCP, or the connection's manual setting); "" when not known.
    std::string apctl_text(int code)
    {
        union SceNetApctlInfo info;
        std::memset(&info, 0, sizeof(info));
        if (sceNetApctlGetInfo(code, &info) != 0) { return {}; }
        info.ip[sizeof(info.ip) - 1] = '\0';
        return info.ip;
    }

    bool out_of_time(uint64_t start) { return ms_since(start) >= static_cast<unsigned>(psp::DNS_SERVER_MS) || stopped(); }

    /// One query to one server over TCP (RFC 1035 4.2.2: a two-byte length, then the message): the address, or nullopt when it didn't
    /// answer within DNS_SERVER_MS (or the stop came). TCP, not UDP: from the plugin on hardware no UDP reply ever arrived (plugin.log:
    /// the query sent whole 6 times to 1.1.1.1 and 8.8.8.8, bound, polled 60 times, nothing), while the same bytes from the
    /// PC were answered in 5 ms, and curl's TCP connections work.
    std::optional<psp::Ipv4> ask(const psp::Ipv4 &server, const std::vector<uint8_t> &query, uint16_t id)
    {
        const uint64_t start = sceKernelGetSystemTimeWide();
        const int s          = socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0)
        {
            say("server %s: socket failed (errno %d)", psp::ipv4_text(server).c_str(), errno);
            return std::nullopt;
        }
        int one = 1;
        setsockopt(s, SOL_SOCKET, SOCKET_NONBLOCK, &one, sizeof(one));
        struct sockaddr_in to = {};
        to.sin_len            = sizeof(to); // the PSP's sockaddr_in is BSD's: its length comes first
        to.sin_family         = AF_INET;
        to.sin_port           = htons(53);
        std::memcpy(&to.sin_addr, server.data(), 4);
        const char *step = "connect";
        int error        = 0;
        std::optional<psp::Ipv4> found;
        // Connect: done at once, or in progress until select says the socket can be written (the diagnostic's TCP probe worked this
        // way on hardware), then SO_ERROR says how it went.
        if (connect(s, reinterpret_cast<struct sockaddr *>(&to), sizeof(to)) != 0)
        {
            error = errno;
            if (error == EINPROGRESS || error == EALREADY || error == EWOULDBLOCK)
            {
                error = ETIMEDOUT;
                while (!out_of_time(start))
                {
                    fd_set out;
                    FD_ZERO(&out);
                    FD_SET(s, &out);
                    struct timeval wait = {0, 100 * 1000};
                    if (select(s + 1, nullptr, &out, nullptr, &wait) > 0)
                    {
                        socklen_t length = sizeof(error);
                        if (getsockopt(s, SOL_SOCKET, SO_ERROR, &error, &length) != 0) { error = errno; }
                        break;
                    }
                }
            }
        }
        // Send: the length, then the query, in one buffer.
        if (error == 0)
        {
            step = "send";
            std::vector<uint8_t> framed{static_cast<uint8_t>(query.size() >> 8), static_cast<uint8_t>(query.size() & 0xFF)};
            framed.insert(framed.end(), query.begin(), query.end());
            size_t done = 0;
            while (done < framed.size() && !out_of_time(start))
            {
                const ssize_t n = send(s, framed.data() + done, framed.size() - done, 0);
                if (n > 0) { done += static_cast<size_t>(n); }
                else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
                {
                    error = errno;
                    break;
                }
                else { sceKernelDelayThread(20 * 1000); }
            }
            if (error == 0 && done < framed.size()) { error = ETIMEDOUT; }
        }
        // Receive: the two-byte length, then that many bytes; read as they come (non-blocking), every 20 ms.
        if (error == 0)
        {
            step = "receive";
            uint8_t reply[2 + 1024];
            size_t have = 0;
            size_t want = 2;
            error       = ETIMEDOUT;
            while (have < want && !out_of_time(start))
            {
                const ssize_t n = recv(s, reply + have, want - have, 0);
                if (n > 0)
                {
                    have += static_cast<size_t>(n);
                    if (have == 2 && want == 2)
                    {
                        want = 2 + ((static_cast<size_t>(reply[0]) << 8) | reply[1]);
                        if (want > sizeof(reply) || want == 2) { break; } // longer than an A answer needs, or empty: no address
                    }
                }
                else if (n == 0) { break; } // closed by the server
                else if (errno != EAGAIN && errno != EWOULDBLOCK) { break; }
                else { sceKernelDelayThread(20 * 1000); }
            }
            if (have == want && want > 2)
            {
                error = 0;
                found = psp::dns_first_a(reply + 2, want - 2, id);
            }
        }
        if (!found)
        {
            say("server %s: no address (%s, errno %d, %u ms)", psp::ipv4_text(server).c_str(), step, error, ms_since(start));
        }
        close(s);
        return found;
    }

    struct hostent g_host{};
    struct in_addr g_address{};
    char *g_addresses[2]{};
    char *g_aliases[1]{};
    char g_name[256]{};

    struct hostent *answer(const char *name, const psp::Ipv4 &address)
    {
        std::snprintf(g_name, sizeof(g_name), "%s", name);
        std::memcpy(&g_address, address.data(), 4);
        g_addresses[0]    = reinterpret_cast<char *>(&g_address);
        g_addresses[1]    = nullptr;
        g_aliases[0]      = nullptr;
        g_host.h_name     = g_name;
        g_host.h_aliases  = g_aliases;
        g_host.h_addrtype = AF_INET;
        g_host.h_length   = 4;
        g_host.h_addr_list = g_addresses;
        return &g_host;
    }
} // namespace

void psp::dns_set_log(void (*log)(const char *line)) { g_log = log; }

void psp::dns_set_stop(const std::atomic<bool> *stop) { g_stop = stop; }

// curl's lookup (libcurl's hostip4.c calls gethostbyname: the build has no threaded resolver and no getaddrinfo), and anything else in
// these programs that calls gethostbyname, lands here instead of in sceNetResolver. Not reentrant, as gethostbyname never is.
extern "C" struct hostent *__wrap_gethostbyname(const char *name)
{
    if (!name || !*name) { return nullptr; }
    if (const std::optional<psp::Ipv4> literal = psp::parse_ipv4(name)) { return answer(name, *literal); }
    static uint16_t counter = 0;
    const uint16_t id = static_cast<uint16_t>(sceKernelGetSystemTimeLow() ^ (++counter * 0x9E37u));
    const std::vector<uint8_t> query = psp::dns_query(id, name);
    if (query.empty())
    {
        say("lookup %.80s: not a name that can be asked", name);
        return nullptr;
    }
    const uint64_t start = sceKernelGetSystemTimeWide();
    std::vector<psp::Ipv4> servers = psp::dns_servers(apctl_text(PSP_NET_APCTL_INFO_PRIMDNS), apctl_text(PSP_NET_APCTL_INFO_SECDNS));
    // The router last, when it isn't one of them already: home routers answer DNS, and it is on the PSP's own network, so it answers
    // even when the way out to the internet doesn't (or shows that the Wi-Fi link itself passes nothing).
    if (const std::optional<psp::Ipv4> gateway = psp::parse_ipv4(apctl_text(PSP_NET_APCTL_INFO_GATEWAY)))
    {
        if (*gateway != psp::Ipv4{0, 0, 0, 0} && std::find(servers.begin(), servers.end(), *gateway) == servers.end())
        {
            servers.push_back(*gateway);
        }
    }
    for (const psp::Ipv4 &server : servers)
    {
        if (stopped()) { break; }
        if (const std::optional<psp::Ipv4> found = ask(server, query, id))
        {
            say("lookup %.80s = %s (server %s, %u ms)", name, psp::ipv4_text(*found).c_str(), psp::ipv4_text(server).c_str(), ms_since(start));
            return answer(name, *found);
        }
        say("lookup %.80s: no answer from %s", name, psp::ipv4_text(server).c_str());
    }
    say("lookup %.80s: %s after %u ms", name, stopped() ? "stopped" : "no server answered", ms_since(start));
    return nullptr;
}
