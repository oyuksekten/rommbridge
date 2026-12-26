// What a helper needs from the console it runs on.
#pragma once
#include <cstdint>
#include <string>

#include "package.hpp"

namespace rb {

enum class InstallPhase { None, Working, Paused, Done, Failed };
struct InstallStatus { InstallPhase phase; uint64_t done = 0, total = 0; int32_t code = 0; };  // code: the console's own
enum class Running { No, Yes, Unknown };
class Installer {
public:
    virtual ~Installer() = default;
    // source: an http address on 127.0.0.1, or a path. Returns the console's code, 0 for success.
    virtual int32_t install(const std::string& source, const PackageInfo&, uint64_t size) = 0;
    virtual InstallStatus status(const PackageInfo&) = 0;  // also finds a task from before a restart
    virtual int32_t pause(const PackageInfo&) = 0;
    virtual int32_t resume(const PackageInfo&) = 0;
    virtual int32_t cancel(const PackageInfo&) = 0;
    virtual Running game_open(std::string& titleId) = 0;   // open or suspended
    virtual int32_t start(const std::string& titleId) = 0;
    virtual int32_t uninstall(const PackageInfo&) = 0;
    virtual void notify(const std::string& text) = 0;
};

}  // namespace rb
