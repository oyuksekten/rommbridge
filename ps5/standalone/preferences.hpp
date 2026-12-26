#pragma once
#include <sys/stat.h>
#include <unistd.h>

extern "C" int sceUserServiceGetForegroundUser(int*);
#include "shared/ui/ps/server.hpp"
#include <cerrno>
#include <cstdio>

namespace rb::tv {
// Only the explicitly saved host and optional port go to disk. No automatic connection.
class Preferences {
    int user_ = -1;
    char folder_[128]{};
    char path_[160]{};
    char temp_[168]{};
    preview::ServerAddress saved_{};
    const char* error_ = nullptr;
    bool fail(const char* message) {
        error_ = message;
        return false;
    }
    bool read(preview::ServerAddress& out, bool first) {
        struct stat info{};
        if (lstat(path_, &info) == 0 && !S_ISREG(info.st_mode))
            return fail("Invalid settings file.");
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
    // Use only an app-owned directory. Never create a user home or the data mount.
#ifdef RB_SDL_PC
    static constexpr const char* root = "/tmp/download0";
#else
    static constexpr const char* root = "/download0";
#endif
    bool mounted() {
        struct stat info{};
        if (stat(root, &info) == 0 && S_ISDIR(info.st_mode)) return true;
        return fail("App storage is unavailable. You can still pair.");
    }
    bool directory(const char* path, bool create) {
        struct stat info{};
        if (lstat(path, &info) == 0)
            return S_ISDIR(info.st_mode) || fail("A settings path is not a folder.");
        if (errno == ENOENT && !create) return false;
        if (errno == ENOENT && create) {
            if (mkdir(path, 0700) == 0) return true;
            if (errno == EEXIST && lstat(path, &info) == 0 && S_ISDIR(info.st_mode)) return true;
        }
        if (errno == ENOENT) return fail("The app data location is unavailable.");
        if (errno == EROFS) return fail("The app data location is read-only.");
        if (errno == EACCES || errno == EPERM) return fail("Access to app storage was denied.");
        if (errno == ENOSPC) return fail("No free space for settings.");
        return fail("Could not open the settings folder.");
    }
public:
    Preferences() {
        if (sceUserServiceGetForegroundUser(&user_) || user_ <= 0) {
            fail("No active user. Reopen RomMBridge after signing in.");
            return;
        }
        std::snprintf(folder_, sizeof folder_, "%s/user-%08x", root, unsigned(user_));
        std::snprintf(path_, sizeof path_, "%s/server-v1.txt", folder_);
        std::snprintf(temp_, sizeof temp_, "%s.tmp", path_);
        if (mounted() && directory(folder_, false)) read(saved_, true);
    }
    const preview::ServerAddress& saved() const { return saved_; }
    const char* status() const {
        if (error_) return error_;
        if (*saved_.host) return "Server address saved on this console. Pairing is temporary.";
        return "After the version check, press Square to save only the address.";
    }
    bool remember(const preview::ServerAddress& address) {
        if (!*path_) return false;
        int current = -1;
        if (sceUserServiceGetForegroundUser(&current) || current != user_)
            return fail("Active user changed. Reopen RomMBridge.");
        const size_t n = std::strlen(address.host);
        if (n && !preview::ServerAddress::valid(address.host)) return fail("Check the server address.");
        if (!mounted() || !directory(folder_, true)) return false;
        // An interrupted write can leave our temporary file. Never follow a link.
        struct stat temp{};
        if (lstat(temp_, &temp) == 0 && (!S_ISREG(temp.st_mode) || std::remove(temp_)))
            return fail("Could not clear the temporary settings file.");
        auto* file = std::fopen(temp_, "wbx");
        if (!file) {
            if (errno == ENOENT) return fail("The settings folder is missing.");
            if (errno == EACCES || errno == EPERM) return fail("Access to the settings folder was denied.");
            if (errno == EROFS) return fail("The settings folder is read-only.");
            return fail("Could not create the temporary address file.");
        }
        const bool ok = std::fwrite(address.host, 1, n, file) == n &&
                        std::fflush(file) == 0 && fsync(fileno(file)) == 0;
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
