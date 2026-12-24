// The SDK's fcntl always fails on a socket, and the SDK's curl ignores that: every connection stayed blocking, so a network that went
// silent held a transfer for ever, whatever its time limits and the player's Cancel said. The app is linked with --wrap=fcntl.
// curl sets the flag here, and mbedTLS reads it back before it takes "would block" for an answer.
#include <errno.h>
#include <fcntl.h>
#include <net/socket.h>
#include <stdarg.h>

int __real_fcntl(int fd, int action, ...);

int __wrap_fcntl(int fd, int action, ...)
{
    va_list rest;
    va_start(rest, action);
    const int flags = va_arg(rest, int);
    va_end(rest);
    if (fd < 0 || !(fd & SOCKET_FD_MASK)) { return __real_fcntl(fd, action, flags); }
    int on = 0;
    socklen_t size = sizeof(on);
    switch (action)
    {
        case F_GETFL: return getsockopt(fd, SOL_SOCKET, SO_NBIO, &on, &size) ? -1 : on ? O_RDWR | O_NONBLOCK : O_RDWR;
        case F_SETFL: on = (flags & O_NONBLOCK) != 0; return setsockopt(fd, SOL_SOCKET, SO_NBIO, &on, sizeof(on));
        default: errno = EINVAL; return -1;
    }
}
