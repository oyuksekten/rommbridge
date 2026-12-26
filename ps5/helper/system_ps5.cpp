#include "system_ps5.hpp"

#include <cstddef>
#include <cstdio>

// The SDK has the system's functions without their types. This one is as SaveBridge's launcher has it.
struct NotifyRequest {
    char head[45];
    char message[3075];
};
extern "C" {
int sceKernelSendNotificationRequest(int, NotifyRequest*, size_t, int);
int sceKernelAvailableFlexibleMemorySize(size_t* size);
}

namespace rb::ps5 {

int32_t Ps5System::install(const std::string&, const PackageInfo&, uint64_t) { return notBuiltYet; }
InstallStatus Ps5System::status(const PackageInfo&) { return {InstallPhase::Failed, 0, 0, notBuiltYet}; }
int32_t Ps5System::pause(const PackageInfo&) { return notBuiltYet; }
int32_t Ps5System::resume(const PackageInfo&) { return notBuiltYet; }
int32_t Ps5System::cancel(const PackageInfo&) { return notBuiltYet; }
Running Ps5System::game_open(std::string&) { return Running::Unknown; }
int32_t Ps5System::start(const std::string&) { return notBuiltYet; }
int32_t Ps5System::uninstall(const PackageInfo&) { return notBuiltYet; }

void Ps5System::notify(const std::string& text) { show(text.c_str()); }

void show(const char* text) noexcept {
    NotifyRequest request{};
    std::snprintf(request.message, sizeof request.message, "%s", text);
    sceKernelSendNotificationRequest(0, &request, sizeof request, 0);
}

uint64_t free_memory() {
    size_t size = 0;
    return sceKernelAvailableFlexibleMemorySize(&size) == 0 ? size : 0;
}

}  // namespace rb::ps5
