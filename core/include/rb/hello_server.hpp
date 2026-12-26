// Tells the test app that the console test helper runs.
#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace rb {

// Answers GET /hello?key=<key> on 127.0.0.1 with two lines: the version, and the seconds since the helper's start. 403 without the
// right key.
class HelloServer {
public:
    using Clock = std::function<std::chrono::milliseconds()>;  // since the helper's start

    // port 0: any free one. With an empty key it refuses everybody.
    HelloServer(uint16_t port, std::string key, std::string version, Clock);
    ~HelloServer();  // within about 0.1 seconds
    HelloServer(const HelloServer&) = delete;
    HelloServer& operator=(const HelloServer&) = delete;

    bool start();  // false when the port is taken
    uint16_t port() const;

private:
    struct Impl;
    const std::unique_ptr<Impl> impl_;
};

}  // namespace rb
