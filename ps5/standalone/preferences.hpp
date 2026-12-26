#pragma once
#include <SDL2/SDL.h>
#include "shared/ui/ps/server.hpp"
#include <cerrno>
#include <cstdio>

namespace rb::tv {
// Only the explicitly saved host and optional port go to disk. No automatic connection.
class Preferences {
    char path_[512]{};
    char temp_[520]{};
    preview::ServerAddress saved_{};
    const char* error_ = nullptr;
    bool fail(const char* message) {
        error_ = message;
        return false;
    }
    bool read(preview::ServerAddress& out, bool first) {
        auto* file = std::fopen(path_, "rb");
        if (!file) {
            if (first && errno == ENOENT) return true;
            return fail("Could not reopen the address file.");
        }
        char input[preview::ServerAddress::capacity + 1]{};
        const size_t size = std::fread(input, 1, sizeof input, file);
        const bool ok = !std::ferror(file);
        if (std::fclose(file) || !ok) return fail("Could not read the saved address.");
        if (size && !preview::ServerAddress::valid({input, size}))
            return fail("Invalid saved address. Enter it again.");
        std::memcpy(out.host, input, size);
        return true;
    }
public:
    Preferences() {
        char* dir = SDL_GetPrefPath("", "RomMBridge");
        if (!dir) { fail("No settings folder available."); return; }
#ifndef RB_SDL_PC
        if (!std::string_view(dir).starts_with("/user/home/")) {
            SDL_free(dir);
            fail("User folder unavailable. Shared storage was skipped.");
            return;
        }
#endif
        const int n = std::snprintf(path_, sizeof path_, "%sserver-v1.txt", dir);
        SDL_free(dir);
        if (n < 1 || n >= int(sizeof path_)) { path_[0] = 0; fail("Settings path too long."); return; }
        std::snprintf(temp_, sizeof temp_, "%s.tmp", path_);
        read(saved_, true);
    }
    const preview::ServerAddress& saved() const { return saved_; }
    const char* status() const {
        if (error_) return error_;
        if (*saved_.host) return "Server address saved on this console. Pairing is temporary.";
        return "After the version check, press Square to save only the address.";
    }
    bool remember(const preview::ServerAddress& address) {
        if (!*path_) return false;
        const size_t n = std::strlen(address.host);
        if (n && !preview::ServerAddress::valid(address.host)) return fail("Check the server address.");
        auto* file = std::fopen(temp_, "wb");
        if (!file) {
            if (errno == ENOENT) return fail("The settings folder is missing.");
            if (errno == EACCES || errno == EPERM) return fail("Access to the settings folder was denied.");
            if (errno == EROFS) return fail("The settings folder is read-only.");
            return fail("Could not create the temporary address file.");
        }
        const bool ok = std::fwrite(address.host, 1, n, file) == n;
        if (std::fclose(file) || !ok) {
            std::remove(temp_);
            return fail("Could not finish writing the address.");
        }
        if (std::rename(temp_, path_)) {
            std::remove(temp_);
            return fail("Could not rename the temporary address file.");
        }
        preview::ServerAddress verified{};
        if (!read(verified, false)) return false;
        if (std::strcmp(address.host, verified.host)) return fail("Saved address verification failed.");
        saved_ = verified;
        error_ = nullptr;
        return true;
    }
};
}
