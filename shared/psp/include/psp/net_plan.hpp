// What psp::net_up and psp::net_down may call, decided apart from the calls so the host tests cover it. The one rule: while a stop is
// raised (the plugin's module_stop, or its worker once the stop flag is up), nothing goes through the module manager. sceUtilityLoadModule
// and sceUtilityUnloadModule do; module_stop runs inside the module manager's stop of this plugin, so a call into it from there waits for
// itself (the XMB hangs), and from the worker it waits behind the stop. The net stack's own init and term calls don't.
#pragma once

namespace psp
{
    /// @brief What net_up brought up (psp/source/pspos/net.cpp keeps one).
    struct NetParts
    {
            /// @brief The utility net modules net_up loaded itself (not already resident), so they are its to unload.
            bool utilCommon{};
            bool utilInet{};
            bool net{};
            bool inet{};
            bool resolver{};
            bool apctl{};
            /// @brief sceNetApctlConnect was started.
            bool connecting{};
            bool operator==(const NetParts &) const = default;
    };

    /// @brief The calls net_down makes, in this order.
    struct NetTeardown
    {
            /// @brief sceNetApctlDisconnect, then a wait of at most disconnectWaitMs for apctl to go idle.
            bool disconnect{};
            /// @brief 3 s normally; 500 ms while stopping, so module_stop's own net_down stays short. 0 without a disconnect.
            int disconnectWaitMs{};
            bool apctlTerm{};
            bool resolverTerm{};
            bool inetTerm{};
            bool netTerm{};
            /// @brief sceUtilityUnloadModule: the module manager.
            bool unloadInet{};
            bool unloadCommon{};
            bool operator==(const NetTeardown &) const = default;
    };

    /// @brief Each part that is up is taken down; the utility modules only when net_up loaded them and no stop is raised (stopping:
    /// they stay loaded, and the XMB going away unloads them anyway).
    psp::NetTeardown net_teardown(const psp::NetParts &up, bool stopping);

    /// @brief sceUtilityLoadModule may be called: not while a stop is raised.
    bool may_load_modules(bool stopping);
} // namespace psp
