#pragma once
#include "shared/ui/ps/server.hpp"
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" int sceUserServiceGetForegroundUser(int*);

namespace rb::tv {
// One file per foreground user in the system-provided title mount.
// Only explicit Save persists the HTTPS host. Loading does not connect.
class Preferences {
#ifdef RB_SDL_PC
    static constexpr const char* root = "/tmp/download0";
#else
    static constexpr const char* root = "/download0";
#endif
    int user_ = -1;
    char path_[128]{}, probe_[128]{};
    preview::ServerAddress saved_{};
    char message_[144]{};

    bool fail(const char* what, int code = 0) {
        if (code) std::snprintf(message_, sizeof message_, "%s (error %d)", what, code);
        else std::snprintf(message_, sizeof message_, "%s", what);
        return false;
    }
    bool active() {
        if (!*path_) return false;
        int current = -1;
        if (sceUserServiceGetForegroundUser(&current) || current != user_)
            return fail("Active user changed. Reopen RomMBridge.");
        return true;
    }
    bool read(const char* path, preview::ServerAddress& out, bool first = false) {
        auto* file = std::fopen(path, "rb");
        if (!file) {
            if (first && errno == ENOENT) return true;
            return fail(first ? "Could not load settings." : "Could not reopen the file.", errno);
        }
        char input[preview::ServerAddress::capacity + 1]{};
        const size_t size = std::fread(input, 1, sizeof input, file);
        const bool ok = !std::ferror(file);
        if (std::fclose(file) || !ok) return fail("Could not read the file.");
        if (size && !preview::ServerAddress::valid({input, size}))
            return fail("Invalid saved address. Enter it again.");
        std::memcpy(out.host, input, size);
        return true;
    }
    bool writeVerified(const char* path, const char* host) {
        if (!active()) return false;
        const size_t n = std::strlen(host);
        if (n && !preview::ServerAddress::valid(host)) return fail("Check the server address.");
        char temp[136];
        std::snprintf(temp, sizeof temp, "%s.tmp", path);
        constexpr int flags = O_WRONLY | O_CREAT | O_EXCL;
        int fd = open(temp, flags, 0600);
        if (fd < 0 && errno == EEXIST) {
            // Recover an incomplete write only for this profile's own temporary file.
            struct stat info{};
            if (lstat(temp, &info) || !S_ISREG(info.st_mode) || std::remove(temp))
                return fail("Could not clear the temporary file.");
            fd = open(temp, flags, 0600);
        }
        if (fd < 0) {
            const int code = errno;
            if (code == ENOENT) return fail("App storage is missing.", code);
            if (code == EACCES || code == EPERM) return fail("File creation denied in app storage.", code);
            if (code == EROFS) return fail("App storage is read-only.", code);
            return fail("Could not create the temporary file.", code);
        }
        bool ok = true;
        for (size_t pos = 0; pos < n;) {
            const auto count = ::write(fd, host + pos, n - pos);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) { ok = fail("File write failed.", errno); break; }
            pos += size_t(count);
        }
        if (ok && fsync(fd)) ok = fail("File sync failed.", errno);
        if (close(fd) && ok) ok = fail("File close failed.", errno);
        if (ok && std::rename(temp, path)) ok = fail("File rename failed.", errno);
        if (!ok) { std::remove(temp); return false; }
        preview::ServerAddress verified{};
        if (!read(path, verified)) return false;
        if (std::strcmp(host, verified.host)) return fail("File verification failed.");
        message_[0] = 0;
        return true;
    }
public:
    Preferences() {
        if (sceUserServiceGetForegroundUser(&user_) || user_ <= 0) {
            fail("No active user. Reopen RomMBridge after signing in.");
            return;
        }
        std::snprintf(path_, sizeof path_, "%s/server-v1-%08x.txt", root, unsigned(user_));
        std::snprintf(probe_, sizeof probe_, "%s/check-v1-%08x.txt", root, unsigned(user_));
        read(path_, saved_, true);
    }
    const preview::ServerAddress& saved() const { return saved_; }
    const char* status() const {
        if (*message_) return message_;
        if (*saved_.host) return "Server address saved on this console. Pairing is temporary.";
        return "Press Options to test storage, or Square after connecting to save the address.";
    }
    void test() {
        if (!writeVerified(probe_, "storage.invalid")) return;
        if (std::remove(probe_)) { fail("Test file cleanup failed.", errno); return; }
        std::snprintf(message_, sizeof message_, "Storage test passed. The test file was removed.");
    }
    bool remember(const preview::ServerAddress& address) {
        if (!writeVerified(path_, address.host)) return false;
        saved_ = address;
        return true;
    }
};
}
