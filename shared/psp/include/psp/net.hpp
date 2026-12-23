// Wi-Fi up and down for the PSP app and plugin, lifted from the spike's sb_psp.c (which ran in the XMB on a real PSP): load the net
// modules with sceUtilityLoadModule, start the net stack, connect to a saved profile and wait for an address; undo it all in reverse.
// libcurl (libcglue's sockets and resolver) runs on top of it.
#pragma once
#include <atomic>
#include <string>

namespace psp
{
    /// @brief Where net_up and net_down report each step, one line without a newline. Optional.
    void net_set_log(void (*log)(const char *line));

    /// @brief net_up's answer for any failure before the Wi-Fi join (the net modules' load, sceNetInit, sceNetInetInit, the resolver's
    /// or apctl's init): on a PSP whose XMB is online (the Internet Browser, the Store, Remote Play) that is what the spike saw, the
    /// network in use by someone else, so the plugin's stub tries again later (SB_RUN_NET_IN_USE) and nothing is said.
    inline constexpr int NET_IN_USE = -7;

    /// @brief 0 when the PSP has an address. Otherwise nothing is left running (nothing it didn't bring up was touched), and the code
    /// says why: -1 the WLAN switch is off, NET_IN_USE (-7) the net modules wouldn't load or the net stack wouldn't start, -4 the
    /// connection failed or dropped, -5 no address within timeoutMs, -6 stop was raised (checked between the steps and every 50 ms of the
    /// wait). (-2 and -3, the old split of NET_IN_USE, are no longer answered.)
    /// @param profile The saved Infrastructure profile, 1 to 10 (Settings > Network Settings).
    /// @param stop Optional: the plugin's stop flag (module_stop), so a stop during the wait for an address ends at once, cleanly.
    /// @param on_joining Optional: called once every check before the join has passed (the WLAN switch, the modules' load, the net
    /// stack's init, no stop), just before the Wi-Fi join starts; never when net_up ends before it (the switch off, the network in use).
    int net_up(int profile, int timeoutMs, const std::atomic<bool> *stop = nullptr, void (*on_joining)() = nullptr);

    /// @brief Disconnects and stops everything net_up started. Harmless when it isn't up.
    /// @param stopping A stop is raised (the plugin's module_stop, or its worker once the stop flag is up): nothing goes through the module
    /// manager, so the utility net modules net_up loaded stay loaded (psp::net_teardown).
    void net_down(bool stopping = false);

    /// @brief What net_up's code means, in words for the app's note and the plugin's log.
    std::string net_text(int code, int profile);
} // namespace psp
