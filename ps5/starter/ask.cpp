#include "ask.hpp"

#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "../../core/install/local_socket.hpp"

namespace rb::ps5 {

namespace {

constexpr int pauseMilliseconds = 200;

// The time for each call, not for all of them. In the sandbox the console refuses fcntl for sockets, so this one blocks.
bool limit(int socket, int milliseconds) {
    const timeval time{milliseconds / 1000, milliseconds % 1000 * 1000};
#ifdef __FreeBSD__
    // The console's own option for connect, in microseconds. Without it, connect to this machine still answers at once.
    const int micro = milliseconds * 1000;
    setsockopt(socket, SOL_SOCKET, 0x1109, &micro, sizeof micro);
#endif
    return setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &time, sizeof time) == 0 &&
           setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &time, sizeof time) == 0;
}

// The whole answer, up to the end of the connection. False when there is none in this time.
bool talk(int socket, uint16_t port, const char* question, char* answer, size_t size, int64_t end) {
    // The time that is left for the next call. One look at the clock: a limit of 0 would be none.
    const auto limited = [&] {
        const auto left = static_cast<int>(end - now_milliseconds());
        return left > 0 && limit(socket, left);
    };
    if (!without_signals(socket) || !limited()) return false;
    sockaddr_in address{};
#ifdef __FreeBSD__
    address.sin_len = sizeof address;
#endif
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(socket, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) return false;
    for (size_t done = 0, all = strlen(question); done < all;) {
        if (!limited()) return false;
        const ssize_t sent = send(socket, question + done, all - done, sendFlags);
        if (sent > 0) done += static_cast<size_t>(sent);
        else if (sent == 0 || errno != EINTR) return false;
    }
    size_t have = 0;
    while (have + 1 < size) {
        if (!limited()) return false;
        const ssize_t got = recv(socket, answer + have, size - 1 - have, 0);
        if (got == 0) break;
        if (got > 0) have += static_cast<size_t>(got);
        // The helper stops this process for a moment when it looks for the mark too early.
        else if (errno != EINTR) return false;
    }
    answer[have] = 0;
    return true;
}

HelperAnswer read_answer(const char* answer) {
    const char* const body = strstr(answer, "\r\n\r\n");
    if (strncmp(answer, "HTTP/1.1 ", 9) != 0 || !body) return {};
    if (strncmp(answer + 9, "200 ", 4) != 0 || strncmp(body + 4, "wait ", 5) != 0) return {Helper::Busy, 0};
    char* end = nullptr;
    const uint64_t nonce = strtoull(body + 9, &end, 16);
    if (end != body + 25 || *end != '\n' || nonce == 0) return {Helper::Busy, 0};
    return {Helper::Comes, nonce};
}

}  // namespace

int64_t now_milliseconds() {
    timespec time{};
    clock_gettime(CLOCK_MONOTONIC, &time);
    return static_cast<int64_t>(time.tv_sec) * 1000 + time.tv_nsec / 1'000'000;
}

HelperAnswer ask_helper(uint16_t port, int pid, const char* version, const char* modules, int milliseconds) {
    char question[600], text[600];
    const int length = snprintf(question, sizeof question, "GET /start?pid=%d&version=%s&modules=%s HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", pid,
                                version, modules);
    HelperAnswer last;
    if (length < 0 || static_cast<size_t>(length) >= sizeof question) return last;
    const int64_t end = now_milliseconds() + milliseconds;
    while (now_milliseconds() < end) {
        const int one = socket(AF_INET, SOCK_STREAM, 0);
        if (one >= 0) {
            const bool answered = talk(one, port, question, text, sizeof text, end);
            close(one);
            if (answered) {
                const HelperAnswer answer = read_answer(text);
                if (answer.helper == Helper::Comes) return answer;
                if (answer.helper == Helper::Busy) last = answer;
            }
        }
        usleep(pauseMilliseconds * 1000);
    }
    return last;
}

}  // namespace rb::ps5
