// Plain BSD sockets for the small servers that only this machine reaches.
#pragma once
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>

namespace rb {

// Without these, sending to a client that has gone would end the program with SIGPIPE. No flags for send and recv on consoles:
// OpenOrbis has Linux's values for them, and the PS4 takes its MSG_DONTWAIT for "wait for all".
#ifdef __FreeBSD__
inline constexpr int sendFlags = 0;
inline constexpr int noSignalOption = 0x0800;  // SO_NOSIGPIPE, which OpenOrbis doesn't have
#else
inline constexpr int sendFlags = MSG_NOSIGNAL;
#endif

// False when the system refuses it.
inline bool without_signals([[maybe_unused]] int socket) {
#ifdef __FreeBSD__
    const int on = 1;
    return setsockopt(socket, SOL_SOCKET, noSignalOption, &on, sizeof on) == 0;
#else
    return true;
#endif
}

inline bool ready(int socket, short events, int milliseconds) {
    pollfd wait{socket, events, 0};
    return poll(&wait, 1, milliseconds) > 0;
}

// A socket that listens on 127.0.0.1 and doesn't block. -1 when the port is taken. port 0: any free one, which is then put there.
inline int listen_here(uint16_t& port) {
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) return -1;
    // Only for the connections of a server before this one, which the system remembers for a while: a port in use stays taken.
    const int on = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof address;
    // Not blocking: a client may be gone again between poll and accept.
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), size) != 0 || listen(listener, 16) != 0 ||
        getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) != 0 || fcntl(listener, F_SETFL, O_NONBLOCK) != 0) {
        close(listener);
        return -1;
    }
    port = ntohs(address.sin_port);
    return listener;
}

}  // namespace rb
