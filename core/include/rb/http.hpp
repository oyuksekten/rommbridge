#pragma once
#include "rb/url.hpp"

#include <atomic>
#include <chrono>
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
    bool nameMissing = false;  // with Offline: the network said clearly that no server has this name. PSP only, see curl_http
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
    // but on PS3 not during a DNS lookup (see ps3/source/lookup.hpp). False ends the fetch as Stopped. It must not throw or call this Http.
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

// How far a request has come. FirstByte: the server has it, or nearly, and hasn't answered yet.
enum class Step : uint8_t { None, Lookup, Connect, Handshake, FirstByte, Body };
// What an Http is doing, for the log: only numbers. The Http writes it and any thread may read it, also while the Http hangs.
class Activity {
public:
    // number: which request it is, from 1. code: curl's, once it has ended.
    struct Request {
        uint16_t number = 0;
        Step step = Step::None;
        uint8_t code = 0;
    };
    // Step None: nothing now, and number is the last one's.
    Request now() const { return unpacked(now_); }
    // The last request that has ended, with the step in which it did. It is there before now() says None.
    Request ended() const { return unpacked(ended_); }

    static constexpr int unknown = -1;
    // PS3 only: 0 when the last socket was told not to block, or errno.
    std::atomic<int> socketError{unknown};

    void begin() { now_ = packed({static_cast<uint16_t>(now().number + 1), Step::Lookup}); }
    // Does nothing when it is there already.
    void reach(Step step) {
        if (const Request request = now(); request.step < step) now_ = packed({request.number, step});
    }
    void end(int code) {
        const Request request = now();
        ended_ = packed({request.number, request.step, static_cast<uint8_t>(code)});
        now_ = packed({request.number});
    }

private:
    static uint32_t packed(Request request) {
        return uint32_t{request.number} << 16 | static_cast<uint32_t>(request.step) << 8 | request.code;
    }
    static Request unpacked(uint32_t value) {
        return {static_cast<uint16_t>(value >> 16), static_cast<Step>(value >> 8 & 255), static_cast<uint8_t>(value)};
    }
    std::atomic<uint32_t> now_{0}, ended_{0};  // each in one piece, so that a reader never gets half of it
};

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
// activity: optional, and only for this Http.
// nameMissing: optional. Whether this thread's last lookup of the name got the clear answer that it doesn't exist: curl has only
// one error for that and for a network that doesn't answer.
// longestRest: when this Http had no request for longer, none of its connections is used again. A router or a server may have
// dropped them without a word, and then a request gets no answer until its time is up. The consoles' curl, 7.64.1, has no such limit
// of its own. It isn't counted for each connection: requests to one server also keep a rested connection to another one.
std::unique_ptr<Http> curl_http(std::string caFile, const std::atomic<bool>* stop = nullptr, Activity* activity = nullptr,
                                std::function<bool(const std::string& name)> nameMissing = nullptr,
                                std::chrono::milliseconds longestRest = std::chrono::seconds(60));

}  // namespace rb
