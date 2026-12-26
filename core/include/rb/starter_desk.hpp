// Where the console's installed starter asks the helper to be turned into the app.
#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace rb {

struct StarterRequest {
    int32_t pid = 0;      // only what the request says: whoever acts on it has to check the process
    std::string version;  // the starter's
    std::string modules;  // the system modules that it couldn't load, with their codes. Empty: it has all
    uint64_t nonce = 0;   // the answer to this request had it, so only the process that asked can show it
};

// pid=<number>&version=<text>&modules=<text>, nothing else. No nonce yet. Nothing when it is wrong.
std::optional<StarterRequest> read_starter_request(std::string_view query);

// From the server's thread to the one that does the work, one request at a time: nothing waits behind it.
class StarterDesk {
public:
    using Random = std::function<uint64_t()>;  // 0: there is none

    explicit StarterDesk(Random random) : random_(std::move(random)) {}

    // The server's thread. "wait <16 hexadecimal digits>\n": the starter has to wait at its mark with this nonce. "busy\n": it may ask
    // again. Nothing for a wrong request.
    std::optional<std::string> answer(std::string_view query);

    // The working thread. The request stays the only one until done.
    std::optional<StarterRequest> wait(std::chrono::milliseconds atMost);
    // After one that came to nothing the desk is closed for a second, so that a flood of them costs little.
    void done(bool good);
    // From here on nobody is told to wait. The request that nobody has taken yet, if there is one.
    std::optional<StarterRequest> close();

private:
    const Random random_;
    std::mutex mutex_;
    std::condition_variable came_;
    std::optional<StarterRequest> request_;
    bool taken_ = false, closed_ = false;
    std::chrono::steady_clock::time_point closedUntil_{};
};

// For a line in the log that anybody can cause.
class Seldom {
public:
    explicit Seldom(std::chrono::seconds pause) : pause_(pause) {}
    // Whether it may be written now: then not again before the pause is over.
    bool due(std::chrono::steady_clock::time_point now);

private:
    const std::chrono::seconds pause_;
    std::optional<std::chrono::steady_clock::time_point> last_;
};

}  // namespace rb
