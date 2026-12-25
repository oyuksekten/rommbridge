#include "net_psp.hpp"

#include "notices.hpp"

#include <kubridge.h>
#include <pspkernel.h>
#include <pspnet.h>
#include <pspnet_apctl.h>
#include <pspnet_inet.h>
#include <pspnet_resolver.h>
#include <psputility.h>
#include <pspwlan.h>

#include <cstring>
#include <iterator>

namespace net {
namespace {

constexpr unsigned alreadyLoaded = 0x80111102;
constexpr int networkMemory = 256 * 1024;  // as shared/psp/source/net.cpp
constexpr int connectionPriority = 48, networkPriority = 42;

int done = 0;  // steps of the start

int load(int module) {
    const int code = sceUtilityLoadModule(module);
    return static_cast<unsigned>(code) == alreadyLoaded ? 0 : code;
}

struct Step {
    int (*start)();
    int (*stop)();
};
const Step steps[] = {
    {[] { return load(PSP_MODULE_NET_COMMON); }, [] { return sceUtilityUnloadModule(PSP_MODULE_NET_COMMON); }},
    {[] { return load(PSP_MODULE_NET_INET); }, [] { return sceUtilityUnloadModule(PSP_MODULE_NET_INET); }},
    {[] { return sceNetInit(networkMemory, networkPriority, 0, networkPriority, 0); }, sceNetTerm},
    {sceNetInetInit, sceNetInetTerm},
    {sceNetResolverInit, sceNetResolverTerm},
    {[] { return sceNetApctlInit(10 * 1024, connectionPriority); }, sceNetApctlTerm},
};

bool started() { return done == static_cast<int>(std::size(steps)); }

std::string text_of(const char* text, size_t most) { return {text, strnlen(text, most)}; }

}  // namespace

int start() {
    while (!started()) {
        const int code = steps[done].start();
        if (code < 0) return code;
        ++done;
    }
    return 0;
}

void stop() {
    leave();
    for (int i = 0; i < 60 && radio().link != Radio::Link::None; ++i) sceKernelDelayThread(50'000);
    while (done > 0) steps[--done].stop();
}

bool join(int id) { return start() == 0 && sceNetApctlConnect(id) >= 0; }

void leave() {
    if (started()) sceNetApctlDisconnect();
}

Radio radio() {
    static const bool hasSwitch = kuKernelGetModel() != modelGo;
    Radio now;
    now.switchOn = !hasSwitch || sceWlanGetSwitchState() != 0;
    int state = PSP_NET_APCTL_STATE_DISCONNECTED;
    if (!started() || sceNetApctlGetState(&state) < 0) return now;
    now.link = state == PSP_NET_APCTL_STATE_GOT_IP         ? Radio::Link::Up
               : state == PSP_NET_APCTL_STATE_DISCONNECTED ? Radio::Link::None
                                                           : Radio::Link::Busy;
    return now;
}

std::vector<Connection> saved() {
    std::vector<Connection> all;
    for (int id = 1; id <= 10; ++id) {
        netData name = {}, network = {};
        if (sceUtilityCheckNetParam(id) != 0 || sceUtilityGetNetParam(id, PSP_NETPARAM_NAME, &name) != 0) continue;
        sceUtilityGetNetParam(id, PSP_NETPARAM_SSID, &network);
        all.push_back({id, text_of(name.asString, sizeof name.asString), text_of(network.asString, sizeof network.asString)});
    }
    return all;
}

Connection joined() {
    // The PSP fills in more than the SDK's union has room for in some firmware versions.
    union {
        SceNetApctlInfo info;
        char room[256];
    } name = {}, network = {}, length = {};
    if (!started() || sceNetApctlGetInfo(PSP_NET_APCTL_INFO_PROFILE_NAME, &name.info) != 0) return {};
    size_t most = sizeof network.info.ssid;
    if (sceNetApctlGetInfo(PSP_NET_APCTL_INFO_SSID, &network.info) != 0) most = 0;
    if (sceNetApctlGetInfo(PSP_NET_APCTL_INFO_SSID_LENGTH, &length.info) == 0 && length.info.ssidLength < most) most = length.info.ssidLength;
    return {0, text_of(name.info.name, sizeof name.info.name), text_of(reinterpret_cast<const char*>(network.info.ssid), most)};
}

}  // namespace net
