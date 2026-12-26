// The PS5 as the helper needs it.
#pragma once
#include <cstdint>
#include <string>

#include "rb/installer.hpp"

namespace rb::ps5 {

// Only notify works. The others answer notBuiltYet, as a failure, and nothing on the console is changed.
class Ps5System final : public Installer {
public:
    static constexpr int32_t notBuiltYet = 0x52420001;  // "RB" and 1: none of the console's own codes, which are negative

    int32_t install(const std::string& source, const PackageInfo&, uint64_t size) override;
    InstallStatus status(const PackageInfo&) override;
    int32_t pause(const PackageInfo&) override;
    int32_t resume(const PackageInfo&) override;
    int32_t cancel(const PackageInfo&) override;
    Running game_open(std::string& titleId) override;
    int32_t start(const std::string& titleId) override;
    int32_t uninstall(const PackageInfo&) override;
    void notify(const std::string& text) override;
};

// The same as notify, but without needing memory.
void show(const char* text) noexcept;

// What this program can still get. 0 when the system doesn't say.
uint64_t free_memory();

}  // namespace rb::ps5
