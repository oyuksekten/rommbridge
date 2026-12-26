#pragma once
#include <SDL2/SDL.h>
#include "shared/ui/ps/server.hpp"
#include <cstdio>

namespace rb::tv {
// The only persistent data is an explicitly saved HTTPS host (and optional port).
// Never serialize the Session, device code or account. Loading does not connect.
class Preferences {
    char path_[512]{};
    char temp_[520]{};
    preview::ServerAddress saved_{};
    bool failed_ = false;
public:
    Preferences() {
        char* dir = SDL_GetPrefPath("", "RomMBridge");
        if (!dir) return;
#ifndef RB_SDL_PC
        // SDL falls back to a shared directory if the foreground user is unknown.
        if (!std::string_view(dir).starts_with("/user/home/")) { SDL_free(dir); return; }
#endif
        const int n = std::snprintf(path_, sizeof path_, "%sserver-v1.txt", dir);
        SDL_free(dir);
        if (n < 1 || n >= int(sizeof path_)) { path_[0] = 0; return; }
        std::snprintf(temp_, sizeof temp_, "%s.tmp", path_);
        auto* file = std::fopen(path_, "rb");
        if (!file) return;
        char input[preview::ServerAddress::capacity + 1]{};
        const size_t size = std::fread(input, 1, sizeof input, file);
        const bool ok = !std::ferror(file);
        if (std::fclose(file) == 0 && ok && preview::ServerAddress::valid({input, size}))
            std::memcpy(saved_.host, input, size);
    }
    const preview::ServerAddress& saved() const { return saved_; }
    const char* status() const {
        if (failed_) return "Could not update this console's settings. You can still connect.";
        if (*saved_.host) return "Server address saved on this console. Pairing is temporary.";
        return "Saving remembers only the server address on this console.";
    }
    bool remember(const preview::ServerAddress& address) {
        failed_ = true;
        if (!*path_) return false;
        const size_t n = std::strlen(address.host);
        if (n && !preview::ServerAddress::valid(address.host)) return false;
        auto* file = std::fopen(temp_, "wb");
        if (!file) return false;
        const bool ok = std::fwrite(address.host, 1, n, file) == n;
        if (std::fclose(file) || !ok || std::rename(temp_, path_)) {
            std::remove(temp_);
            return false;
        }
        saved_ = address;
        failed_ = false;
        return true;
    }
};
}
