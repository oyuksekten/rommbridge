// A small HTTP client, and with it what the PS5's installer asks for, as section 5 of PKG Manager's ARCHITECTURE.md describes it.
#pragma once
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>

namespace sim {

struct Answer {
    int status = 0;  // 0: the connection ended before a whole head came
    std::map<std::string, std::string> headers;  // names in lower case
    std::string header(const std::string& name) const {
        const auto at = headers.find(name);
        return at == headers.end() ? "" : at->second;
    }
    uint64_t length() const { return std::strtoull(header("content-length").c_str(), nullptr, 10); }
};

// One connection. Whatever takes longer than 10 s fails.
class Client {
public:
    explicit Client(uint16_t port, int receiveBuffer = 0) : fd_(socket(AF_INET, SOCK_STREAM, 0)) {
        const timeval limit{10, 0};
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
        setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
        if (receiveBuffer) setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, &receiveBuffer, sizeof receiveBuffer);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(fd_, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) throw std::runtime_error("cannot connect");
    }
    ~Client() { leave(); }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    void send(const std::string& text) {
        for (size_t at = 0; at < text.size();) {
            const ssize_t sent = ::send(fd_, text.data() + at, text.size() - at, MSG_NOSIGNAL);
            if (sent <= 0) throw std::runtime_error("cannot send");
            at += static_cast<size_t>(sent);
        }
    }
    // extra: more header lines, each with its line end.
    void ask(const std::string& method, const std::string& target, const std::string& range = "", const std::string& extra = "") {
        send(method + " " + target + " HTTP/1.1\r\nHost: 127.0.0.1\r\n" + (range.empty() ? "" : "Range: " + range + "\r\n") + extra + "\r\n");
    }
    // Takes not one byte of the body: on a connection that is used again they would be missing there.
    Answer head() {
        std::string text;
        for (char c; !text.ends_with("\r\n\r\n"); text += c)
            if (recv(fd_, &c, 1, 0) != 1) return {};
        Answer answer;
        if (!text.starts_with("HTTP/1.1 ")) throw std::runtime_error("not an answer: " + text);
        answer.status = std::atoi(text.c_str() + 9);
        for (size_t at = text.find("\r\n") + 2; at < text.size() - 2;) {
            const size_t end = text.find("\r\n", at), colon = text.find(": ", at);
            if (colon >= end) throw std::runtime_error("not a header: " + text);
            std::string name = text.substr(at, colon - at);
            for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            answer.headers[name] = text.substr(colon + 2, end - colon - 2);
            at = end + 2;
        }
        return answer;
    }
    // Fewer bytes when the connection ends before.
    std::string body(uint64_t length) {
        std::string data(length, '\0');
        size_t have = 0;
        while (have < length) {
            const ssize_t got = recv(fd_, data.data() + have, length - have, 0);
            if (got <= 0) break;
            have += static_cast<size_t>(got);
        }
        data.resize(have);
        return data;
    }
    // Waits until the server has ended the connection. False when a byte came, or nothing for 10 s. cleanly: not with an error.
    bool ended(bool cleanly = false) {
        char c;
        const ssize_t got = recv(fd_, &c, 1, 0);
        return got == 0 || (!cleanly && got < 0 && errno == ECONNRESET);
    }
    bool nothing_comes(int milliseconds) {
        const timeval limit{0, milliseconds * 1000}, usual{10, 0};
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
        char c;
        const ssize_t got = recv(fd_, &c, 1, MSG_PEEK);
        const bool nothing = got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &usual, sizeof usual);
        return nothing;
    }
    void finish_sending() { shutdown(fd_, SHUT_WR); }
    void leave() {
        if (fd_ >= 0) close(fd_);
        fd_ = -1;
    }
    // The server gets an error and not the end of the data.
    void break_off() {
        const linger now{1, 0};
        setsockopt(fd_, SOL_SOCKET, SO_LINGER, &now, sizeof now);
        leave();
    }

private:
    int fd_;
};

// Installs http://127.0.0.1:<port>/<name>.pkg and returns the package. Throws when an answer isn't what the installer needs.
inline std::string install(uint16_t port, const std::string& name, const std::string& contentId, uint64_t size) {
    constexpr uint64_t start = 64 << 10, piece = 16 << 20;
    const std::string query = "?product=0287&serverIpAddr=127.0.0.1&r=00000000", target = "/" + name + ".pkg" + query;
    std::string package(size, '\0');
    const auto get = [&](Client& client, uint64_t from, uint64_t to) {
        const std::string span = std::to_string(from) + "-" + std::to_string(to - 1);
        client.ask("GET", target, "bytes=" + span);
        const Answer answer = client.head();
        if (answer.status != 206 || answer.length() != to - from ||
            answer.header("content-range") != "bytes " + span + "/" + std::to_string(size))
            throw std::runtime_error("wrong answer for " + span);
        const std::string data = client.body(to - from);
        if (data.size() != to - from) throw std::runtime_error("too few bytes for " + span);
        std::copy(data.begin(), data.end(), package.begin() + static_cast<ptrdiff_t>(from));
    };

    for (int i = 0; i < 5; ++i) {
        Client client(port);
        get(client, 0, start);
    }
    {
        Client client(port);
        client.ask("GET", "/" + contentId + ".crc" + query);
        if (client.head().status != 404) throw std::runtime_error("there is no .crc file");
    }
    // Two connections, and each takes every second piece.
    std::atomic<bool> failed = false;
    const auto take = [&](uint64_t first) {
        try {
            Client client(port);
            for (uint64_t at = first; at < size; at += 2 * piece) get(client, at, std::min(at + piece, size));
        } catch (const std::exception& error) {
            std::printf("  %s\n", error.what());
            failed = true;
        }
    };
    std::thread other(take, start + piece);
    take(start);
    other.join();
    if (failed) throw std::runtime_error("the package didn't come whole");
    return package;
}

}  // namespace sim
