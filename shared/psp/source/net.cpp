#include "psp/net.hpp"
#include "psp/net_plan.hpp"

#include <pspkernel.h>
#include <pspnet.h>
#include <pspnet_apctl.h>
#include <pspnet_inet.h>
#include <pspnet_resolver.h>
#include <psputility.h>
#include <pspwlan.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
    /// sceUtilityLoadModule's answer when the module is already resident (the XMB or another plugin loaded it).
    constexpr unsigned UTIL_ALREADY_LOADED = 0x80111102u;
    constexpr int NET_POOL_SIZE            = 256 * 1024; // room for larger receive buffers
    constexpr int APCTL_STACK              = 10 * 1024;
    constexpr int APCTL_PRIORITY           = 48;

    /// What net_up brought up; the utility modules only when it loaded them, so they are its to unload.
    psp::NetParts g{};
    void (*g_log)(const char *line){};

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

    bool stopped(const std::atomic<bool> *stop) { return stop && stop->load(); }

    /// sceUtilityLoadModule goes through the module manager: never once a stop is raised (psp::may_load_modules).
    bool load_modules(const std::atomic<bool> *stop)
    {
        if (!psp::may_load_modules(stopped(stop))) { return false; }
        // The margin the modules load into (the app's heap leaves SB_OUTSIDE_HEAP_KB; inet once failed with 0x800200D9 for want of it).
        say("memory before net modules: free %u KB, largest block %u KB", static_cast<unsigned>(sceKernelTotalFreeMemSize() / 1024),
            static_cast<unsigned>(sceKernelMaxFreeMemSize() / 1024));
        const unsigned common = static_cast<unsigned>(sceUtilityLoadModule(PSP_MODULE_NET_COMMON));
        if (common == 0) { g.utilCommon = true; }
        unsigned inet = 0xFFFFFFFFu;
        if ((common == 0 || common == UTIL_ALREADY_LOADED) && psp::may_load_modules(stopped(stop)))
        {
            inet = static_cast<unsigned>(sceUtilityLoadModule(PSP_MODULE_NET_INET));
            if (inet == 0) { g.utilInet = true; }
        }
        say("net modules: common=0x%08x inet=0x%08x", common, inet);
        return (common == 0 || common == UTIL_ALREADY_LOADED) && (inet == 0 || inet == UTIL_ALREADY_LOADED);
    }

    constexpr int STOPPED = -6;

    /// One apctl fact as text ("" when apctl doesn't tell).
    std::string apctl_info(int code)
    {
        union SceNetApctlInfo info;
        std::memset(&info, 0, sizeof(info));
        if (sceNetApctlGetInfo(code, &info) != 0) { return {}; }
        switch (code)
        {
            case PSP_NET_APCTL_INFO_STRENGTH: return std::to_string(info.strength) + "%";
            case PSP_NET_APCTL_INFO_CHANNEL: return std::to_string(info.channel);
            case PSP_NET_APCTL_INFO_POWER_SAVE: return info.powerSave ? "on" : "off";
            default: info.ip[sizeof(info.ip) - 1] = '\0'; return info.ip;
        }
    }

    /// Diagnostic (the on-and-off "address but nothing answers" runs): what the joined link looks like, once per join.
    void say_link()
    {
        say("link: ip %s mask %s gateway %s dns %s / %s, signal %s, channel %s, WLAN power save %s",
            apctl_info(PSP_NET_APCTL_INFO_IP).c_str(), apctl_info(PSP_NET_APCTL_INFO_SUBNETMASK).c_str(),
            apctl_info(PSP_NET_APCTL_INFO_GATEWAY).c_str(), apctl_info(PSP_NET_APCTL_INFO_PRIMDNS).c_str(),
            apctl_info(PSP_NET_APCTL_INFO_SECDNS).c_str(), apctl_info(PSP_NET_APCTL_INFO_STRENGTH).c_str(),
            apctl_info(PSP_NET_APCTL_INFO_CHANNEL).c_str(), apctl_info(PSP_NET_APCTL_INFO_POWER_SAVE).c_str());
    }

    /// 0 connected, -4 failed, -5 timed out, -6 stopped.
    int join_wifi(int profile, int timeoutMs, const std::atomic<bool> *stop)
    {
        const uint64_t start = sceKernelGetSystemTimeWide();
        const int started    = sceNetApctlConnect(profile);
        say("apctl connect(profile %d) = 0x%08x", profile, static_cast<unsigned>(started));
        if (started < 0) { return -4; }
        g.connecting = true;
        bool seen_active = false;
        while (static_cast<int>(ms_since(start)) < timeoutMs)
        {
            if (stopped(stop))
            {
                say("apctl wait stopped after %u ms", ms_since(start));
                return STOPPED;
            }
            int state = -1;
            if (sceNetApctlGetState(&state) < 0) { return -4; }
            if (state == PSP_NET_APCTL_STATE_GOT_IP)
            {
                say("apctl got an address after %u ms", ms_since(start));
                say_link();
                return 0;
            }
            if (state != 0) { seen_active = true; }
            else if (seen_active)
            {
                say("apctl fell back to idle (authentication or DHCP failed)");
                return -4;
            }
            sceKernelDelayThread(50 * 1000);
        }
        say("apctl timed out after %u ms", ms_since(start));
        return -5;
    }
} // namespace

void psp::net_set_log(void (*log)(const char *line)) { g_log = log; }

int psp::net_up(int profile, int timeoutMs, const std::atomic<bool> *stop, void (*on_joining)())
{
    g = psp::NetParts{};
    if (sceWlanGetSwitchState() == 0)
    {
        say("WLAN switch is off");
        return -1;
    }
    // Every failure before the join is NET_IN_USE: with the XMB online (the browser, say) the modules' load or the stack's init is
    // refused, and what the XMB brought up is never ours to take down (net_down only undoes what g says this call made).
    int code = psp::NET_IN_USE;
    int init = 0;
    if (!load_modules(stop)) { goto fail; }
    code = STOPPED;
    if (stopped(stop)) { goto fail; }
    code = psp::NET_IN_USE;
    if ((init = sceNetInit(NET_POOL_SIZE, 42, 0, 42, 0)) < 0)
    {
        say("sceNetInit = 0x%08x", static_cast<unsigned>(init));
        goto fail;
    }
    g.net = true;
    if ((init = sceNetInetInit()) < 0)
    {
        say("sceNetInetInit = 0x%08x", static_cast<unsigned>(init));
        goto fail;
    }
    g.inet = true;
    if ((init = sceNetResolverInit()) < 0)
    {
        say("sceNetResolverInit = 0x%08x", static_cast<unsigned>(init));
        goto fail;
    }
    g.resolver = true;
    if ((init = sceNetApctlInit(APCTL_STACK, APCTL_PRIORITY)) < 0)
    {
        say("sceNetApctlInit = 0x%08x", static_cast<unsigned>(init));
        goto fail;
    }
    g.apctl = true;
    code = STOPPED;
    if (stopped(stop)) { goto fail; }
    // Everything before the join passed: from here the caller may say it is working (the plugin's busy line).
    if (on_joining) { on_joining(); }
    code = join_wifi(profile, timeoutMs, stop);
    if (code == 0) { return 0; }

fail:
    // A load refused because the stop came meanwhile (psp::may_load_modules) is a stop, not the network in use.
    if (code == psp::NET_IN_USE && stopped(stop)) { code = STOPPED; }
    say("net_up failed: %d", code);
    net_down(stopped(stop));
    return code;
}

void psp::net_down(bool stopping)
{
    // Never the module manager while stopping (psp::net_teardown): only the net stack's own term calls, and apctl's disconnect with a
    // short wait. Each part is marked down as soon as its call returns, so a net_down that follows (module_stop's, after it terminated
    // a worker that was in here) does only what is still up.
    const psp::NetTeardown down = psp::net_teardown(g, stopping);
    // One line naming each part this call takes down (only what net_up brought up: g), so plugin.log shows it never touched the XMB's own
    // connection. Fixed buffer: module_stop runs this too.
    char parts[160]{};
    size_t used = 0;
    const auto part = [&](bool taken, const char *name)
    {
        if (!taken || used + std::strlen(name) + 2 >= sizeof(parts)) { return; }
        used += static_cast<size_t>(std::snprintf(parts + used, sizeof(parts) - used, "%s%s", used ? ", " : "", name));
    };
    part(down.disconnect, "disconnect");
    part(down.apctlTerm, "apctl");
    part(down.resolverTerm, "resolver");
    part(down.inetTerm, "inet");
    part(down.netTerm, "net");
    part(down.unloadInet, "inet module");
    part(down.unloadCommon, "common module");
    part(stopping && (g.utilInet || g.utilCommon), "(modules left loaded: stopping)");
    say("net_down: %s", used ? parts : "nothing of ours was up");
    if (down.disconnect)
    {
        sceNetApctlDisconnect();
        g.connecting         = false;
        const uint64_t start = sceKernelGetSystemTimeWide();
        int state            = -1;
        while (static_cast<int>(ms_since(start)) < down.disconnectWaitMs)
        {
            if (sceNetApctlGetState(&state) < 0 || state == 0) { break; }
            sceKernelDelayThread(50 * 1000);
        }
    }
    if (down.apctlTerm)
    {
        sceNetApctlTerm();
        g.apctl = false;
    }
    if (down.resolverTerm)
    {
        sceNetResolverTerm();
        g.resolver = false;
    }
    if (down.inetTerm)
    {
        sceNetInetTerm();
        g.inet = false;
    }
    if (down.netTerm)
    {
        sceNetTerm();
        g.net = false;
    }
    if (down.unloadInet)
    {
        sceUtilityUnloadModule(PSP_MODULE_NET_INET);
        g.utilInet = false;
    }
    if (down.unloadCommon)
    {
        sceUtilityUnloadModule(PSP_MODULE_NET_COMMON);
        g.utilCommon = false;
    }
    // Modules left loaded while stopping are forgotten too: the XMB going away unloads them.
    g = psp::NetParts{};
}

std::string psp::net_text(int code, int profile)
{
    switch (code)
    {
        case 0: return "Wi-Fi up";
        case -1: return "The Wi-Fi switch is off";
        case psp::NET_IN_USE: return "Wi-Fi could not start (the network may be in use)";
        case -4: return "Could not join Wi-Fi profile " + std::to_string(profile);
        case -5: return "No address from Wi-Fi profile " + std::to_string(profile);
        case -6: return "Wi-Fi stopped";
        default: return "No Wi-Fi";
    }
}
