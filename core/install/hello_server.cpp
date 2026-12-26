// One client after the other, each for a second at most.
#include "rb/hello_server.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <string_view>
#include <thread>
#include <utility>

#include "../source/text.hpp"
#include "local_socket.hpp"

namespace rb {

using namespace std::chrono_literals;

constexpr int stepMilliseconds = 100;  // the longest time in which nobody looks at ending

struct HelloServer::Impl {
    Impl(uint16_t port, std::string key, std::string version, Clock now, Starter starter)
        : port(port), key(std::move(key)), version(std::move(version)), now(std::move(now)), starter(std::move(starter)) {}

    uint16_t port;
    const std::string key, version;
    const Clock now;
    const Starter starter;
    int listener = -1;
    std::thread thread;
    std::atomic<bool> ending = false;

    // How long it takes says nothing about where the first wrong letter is.
    bool right_key(std::string_view given) const {
        unsigned different = given.size() != key.size() || key.empty();
        for (size_t i = 0; i < key.size(); ++i)
            different |= static_cast<unsigned char>(key[i]) ^ static_cast<unsigned char>(i < given.size() ? given[i] : 0);
        return different == 0;
    }

    std::string answer(std::string_view question) const {
        const auto [method, rest] = split(question.substr(0, question.find("\r\n")), ' ');
        const auto [target, protocol] = split(rest.value_or(""), ' ');
        const auto [path, query] = split(target, '?');
        const std::string_view given = query.value_or("");
        constexpr std::string_view name = "key=";
        std::string status = "200 OK", body;
        if (!protocol || protocol->substr(0, 7) != "HTTP/1.") status = "400 Bad Request";
        else if (method != "GET") status = "405 Method Not Allowed\r\nAllow: GET";
        else if (path == "/start" && starter) {
            if (auto text = starter(query.value_or(""))) body = std::move(*text);
            else status = "400 Bad Request";
        } else if (path != "/hello") status = "404 Not Found";
        else if (given.substr(0, name.size()) != name || !right_key(given.substr(name.size()))) status = "403 Forbidden";
        else body = version + "\n" + std::to_string(now().count() / 1000) + "\n";
        return "HTTP/1.1 " + status + "\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(body.size()) +
               "\r\nConnection: close\r\n\r\n" + body;
    }

    void talk(int socket) const {
        if (!without_signals(socket) || fcntl(socket, F_SETFL, O_NONBLOCK) != 0) return;
        const auto end = std::chrono::steady_clock::now() + 1s;
        const auto going = [&] { return !ending && std::chrono::steady_clock::now() < end; };
        const auto may_work = [] { return errno == EAGAIN || errno == EINTR; };

        std::string question;
        while (question.find("\r\n\r\n") == question.npos) {
            if (!going() || question.size() > 2048) return;
            if (!ready(socket, POLLIN, stepMilliseconds)) continue;
            char piece[1024];
            const ssize_t got = recv(socket, piece, sizeof piece, 0);
            if (got == 0 || (got < 0 && !may_work())) return;
            if (got > 0) question.append(piece, static_cast<size_t>(got));
        }
        const std::string text = answer(question);
        for (size_t done = 0; done < text.size() && going();) {
            const ssize_t sent = send(socket, text.data() + done, text.size() - done, sendFlags);
            if (sent > 0) done += static_cast<size_t>(sent);
            else if (sent < 0 && may_work()) ready(socket, POLLOUT, stepMilliseconds);
            else return;
        }
    }

    void serve() {
        while (!ending) {
            if (!ready(listener, POLLIN, stepMilliseconds)) continue;
            const int socket = accept(listener, nullptr, nullptr);
            if (socket < 0) {
                // For example too many open files: not again at once.
                std::this_thread::sleep_for(std::chrono::milliseconds(stepMilliseconds));
                continue;
            }
            try {
                talk(socket);
            } catch (...) {
                // No memory: the app asks again.
            }
            close(socket);
        }
    }
};

HelloServer::HelloServer(uint16_t port, std::string key, std::string version, Clock now, Starter starter)
    : impl_(new Impl(port, std::move(key), std::move(version), std::move(now), std::move(starter))) {}

HelloServer::~HelloServer() {
    impl_->ending = true;
    if (impl_->thread.joinable()) impl_->thread.join();
    if (impl_->listener >= 0) close(impl_->listener);
}

bool HelloServer::start() {
    if (impl_->listener >= 0) return true;
    uint16_t port = impl_->port;
    impl_->listener = listen_here(port);
    if (impl_->listener < 0) return false;
    try {
        impl_->thread = std::thread([impl = impl_.get()] { impl->serve(); });
    } catch (...) {
        close(std::exchange(impl_->listener, -1));
        return false;
    }
    impl_->port = port;
    return true;
}

uint16_t HelloServer::port() const { return impl_->port; }

}  // namespace rb
