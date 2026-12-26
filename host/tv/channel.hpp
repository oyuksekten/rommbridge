#pragma once
// Linux host transport only. Both processes run in the same private session
// directory. One bounded packet in each direction, no network listener.
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <cstring>
#include <string_view>

namespace rb::host {
constexpr char endpoint[] = "bridge.sock";
constexpr size_t limit = 4096;
inline bool privateDirectory() {
    struct stat st{};
    return !stat(".", &st) && st.st_uid == geteuid() && !(st.st_mode & 0077);
}
inline sockaddr_un address() {
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, endpoint, sizeof endpoint);
    return addr;
}
struct Socket {
    int fd;
    explicit Socket(int value) : fd(value) {}
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    ~Socket() { if (fd >= 0) close(fd); }
    bool ready(bool awaitCommit = false) const {
        ucred peer{};
        socklen_t size = sizeof peer;
        // A client may wait for durable storage. Idle senders get a shorter deadline.
        const timeval timeout = awaitCommit ? timeval{2, 0} : timeval{0, 300000};
        return fd >= 0 && !getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) &&
               size == sizeof peer && peer.uid == geteuid() &&
               !setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) &&
               !setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    }
    bool put(std::string_view data) const {
        return data.size() <= limit && send(fd, data.data(), data.size(), MSG_NOSIGNAL) == ssize_t(data.size());
    }
    std::string_view get(char (&buf)[limit]) const {
        const auto n = recv(fd, buf, sizeof buf, MSG_TRUNC);
        if (n <= 0 || n > ssize_t(sizeof buf)) return {};
        return {buf, size_t(n)};
    }
};
}
