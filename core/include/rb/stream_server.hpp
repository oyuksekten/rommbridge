// Gives a package to the console's own installer, which fetches it from a web address but can't send RomM's token.
#pragma once
#include "rb/http.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace rb {

struct StreamSource {
    uint64_t size = 0;
    // Gives bytes [from, to). Called by up to 4 threads at once, so each needs its own Http. They aren't always the same threads:
    // each connection of the installer has one. It has to return soon after stop is set.
    std::function<FetchEnd(uint64_t from, uint64_t to, const Sink&, const std::atomic<bool>& stop)> fetch;
};
struct StreamState {
    uint64_t sent = 0;              // bytes given to the installer, repeats included
    uint64_t furthest = 0;          // the end of the last byte given
    bool waiting = false;           // RomM doesn't answer; trying again
    std::optional<FetchEnd> ended;  // set by Unauthorized, Missing, Changed, Redirected, BadCertificate: no more is sent
};

// Holds 8 connections. When a ninth client comes, the one that has been without a request longest ends, if there is one.
// On consoles the app should ignore SIGPIPE as well: the server asks the system for no signals on its own sockets, and refuses a
// connection when the system won't, but it can't answer for sockets that aren't its own.
class StreamServer {
public:
    // Waits, and says false when stop was set meanwhile.
    using Wait = std::function<bool(std::chrono::milliseconds, const std::atomic<bool>& stop)>;

    // port 0: any free one. wait: only for tests; the usual one notices stop within 0.1 seconds.
    explicit StreamServer(uint16_t port, Wait wait = nullptr);
    ~StreamServer();  // ends all connections within a second, and waits until each fetch has returned
    StreamServer(const StreamServer&) = delete;
    StreamServer& operator=(const StreamServer&) = delete;

    bool start();  // false when the port is taken
    uint16_t port() const;
    // name: letters, digits and '-' only, or nothing is offered. The address is http://127.0.0.1:<port>/<name>.pkg
    // A name that is offered already gets the new source, and its connections end.
    void offer(std::string name, StreamSource);
    // Its connections end. This doesn't wait for them: a fetch may still run for a moment, so what it uses has to live on.
    void withdraw(std::string_view name);
    std::optional<StreamState> state(std::string_view name) const;

private:
    struct Impl;
    const std::unique_ptr<Impl> impl_;
};

}  // namespace rb
