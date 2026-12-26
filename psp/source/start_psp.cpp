#include "start_psp.hpp"

#include <pspkernel.h>
#include <psploadexec_kernel.h>
#include <systemctrl.h>
#include <systemctrl_ark.h>
#include <systemctrl_se.h>

namespace {

// All of it stays where it is, because the thread can go on when nobody waits for it any more.
SceKernelLoadExecVSHParam parameters;
const std::function<void()>* running;

int run_it(SceSize, void*) {
    (*running)();
    return 0;
}

int load(const rb::GameStart& game) {
    parameters = {};
    parameters.size = sizeof parameters;
    parameters.args = game.arguments.size() + 1;
    parameters.argp = const_cast<char*>(game.arguments.c_str());
    parameters.key = game.key.c_str();
    return sctrlKernelLoadExecVSHWithApitype(game.apitype, game.file.c_str(), &parameters);
}

int run(const std::function<void()>& what, int milliseconds) {
    running = &what;
    const SceUID thread = sceKernelCreateThread("rb-start", run_it, 30, 0x8000, THREAD_ATTR_USER, nullptr);
    if (thread < 0) return thread;
    if (const int code = sceKernelStartThread(thread, 0, nullptr); code < 0) return code;
    SceUInt timeout = static_cast<SceUInt>(milliseconds) * 1000;
    return sceKernelWaitThreadEnd(thread, &timeout);
}

}  // namespace

bool ark_is_here() {
    const int version = sctrlSEGetVersion();
    return version == 4 || version == 5;
}

bool extra_memory_is_off() {
    if (sctrlSEGetVersion() != 5) return false;  // ARK-4 gives it to every program that asks, whatever is set
    // ARK-5 copies its settings only for exactly this size, and says nothing when it doesn't. So the first word tells.
    static SEConfig settings;
    settings = {};
    sctrlSEGetConfigEx(&settings, sizeof settings.ark);
    return settings.ark.magic == ARK_CONFIG_MAGIC && settings.ark.high_memory_use == HIGHMEM_FORCE_OFF;
}

GameStarter::Console start_calls(std::function<void(const char*)> log) {
    return {.discType = [](int type) { sctrlSESetDiscType(type); },
            .driver = [](int driver) { sctrlSESetBootConfFileIndex(driver); },
            .disc = [](const char* path) { sctrlSESetUmdFile(path); },
            .load = load,
            .run = run,
            .log = std::move(log)};
}
