#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace rb {

// GET, POST or DELETE. The body is JSON and is only sent with POST.
struct Request {
    std::string method, url, body, bearer;
    size_t maxBytes = 4u << 20;
};
struct Reply {
    long status = 0;
    std::string body;
};
enum class Net { Ok, Offline, BadCertificate, Stopped, TooLarge, Redirected };

struct Fetch {
    std::string url, bearer;
    uint64_t offset = 0, expectedSize = 0;
    const std::atomic<bool>* stop = nullptr;
    // Identifies the file's version. Set from the reply when offset is 0; keep it and pass it back to resume,
    // so a file that changed on the server gives Changed. Empty when the server sent nothing usable.
    std::string* validator = nullptr;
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
    // Ok means a whole reply arrived, whatever its status.
    virtual Net send(const Request&, Reply&) = 0;
    // Gives the sink the bytes from offset on, and nothing that isn't part of the expected file.
    virtual FetchEnd fetch(const Fetch&, const Sink&) = 0;
};
std::unique_ptr<Http> curl_http(std::string caFile);

// "https://host:port", default port included. Empty when the URL is not a valid http(s) one.
std::string origin_of(std::string_view url);

}  // namespace rb
