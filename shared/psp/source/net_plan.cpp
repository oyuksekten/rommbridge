#include "psp/net_plan.hpp"

psp::NetTeardown psp::net_teardown(const psp::NetParts &up, bool stopping)
{
    return psp::NetTeardown{.disconnect       = up.connecting,
                            .disconnectWaitMs = up.connecting ? (stopping ? 500 : 3000) : 0,
                            .apctlTerm        = up.apctl,
                            .resolverTerm = up.resolver,
                            .inetTerm     = up.inet,
                            .netTerm      = up.net,
                            // sceUtilityUnloadModule is the module manager's: never while a stop is raised.
                            .unloadInet   = up.utilInet && !stopping,
                            .unloadCommon = up.utilCommon && !stopping};
}

bool psp::may_load_modules(bool stopping) { return !stopping; }
