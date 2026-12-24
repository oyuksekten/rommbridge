#pragma once
#include "rb/url.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace rb {

// GET, POST or DELETE. The body is JSON and is only sent with POST. A bearer with control characters is left out, here and
// in Fetch, so the server answers 401.
struct Request {
    std::string method, url, body, bearer;
    size_t maxBytes = 4u << 20;
    std::function<bool()> keepGoing = nullptr;  // optional, as in Fetch
};
struct Reply {
    long status = 0;
    std::string body;
};
enum class Net { Ok, Offline, BadCertificate, Stopped, TooLarge, Redirected, NoMemory };

struct Fetch {
    std::string url, bearer;
    uint64_t offset = 0, expectedSize = 0;
    const std::atomic<bool>* stop = nullptr;
    // Identifies the file's version. Set from the reply when offset is 0; keep it and pass it back to resume,
    // so a file that changed on the server gives Changed. Empty when the server sent nothing usable.
    std::string* validator = nullptr;
    // Optional. Asked at least every 100 ms until fetch returns, also while connecting or while the server is silent,
    // but on PS3 not during a DNS lookup. False ends the fetch as Stopped. It must not throw or call this Http.
    std::function<bool()> keepGoing = nullptr;
};
enum class FetchEnd {
    Complete,
    Offline,
    BadCertificate,
    Stopped,
    SinkFailed,
    Unauthorized,
    Missing,
    ServerBusy,
    Changed,
    Redirected
};
using Sink = std::function<bool(const char*, size_t)>;

// Use one Http per thread, and don't call it from its own sink.
class Http {
public:
    virtual ~Http() = default;
    // Ok means a whole reply arrived, whatever its status. Offline also for another method or an invalid address.
    virtual Net send(const Request&, Reply&) = 0;
    // Gives the sink the bytes from offset on, and nothing that isn't part of the expected file.
    virtual FetchEnd fetch(const Fetch&, const Sink&) = 0;
};
// While stop is set, send ends as Stopped within 0.1 seconds, but on PS3 not during a DNS lookup. fetch has its own.
std::unique_ptr<Http> curl_http(std::string caFile, const std::atomic<bool>* stop = nullptr);

}  // namespace rb
