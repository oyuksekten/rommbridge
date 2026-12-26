#include "rb/http.hpp"

#include "rb/console.hpp"
#include "text.hpp"

#include <curl/curl.h>
#include <unistd.h>
#ifdef __PPU__
#include <net/socket.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <optional>
#include <utility>

namespace rb {
namespace {

constexpr long connectTimeoutSeconds = 20;
constexpr long stallSeconds = noDataSeconds;
constexpr int waitMilliseconds = 50;

bool strong_tag(std::string_view text) { return text.size() > 2 && text.starts_with('"') && text.ends_with('"'); }

struct Head {
    long status = 0;
    std::string contentType, contentRange, etag, lastModified;
    std::optional<uint64_t> length;

    void read_line(std::string_view line) {
        if (line.starts_with("HTTP/")) {
            *this = {};
            const std::string_view rest = split(line, ' ').second.value_or("");
            status = number<long>(rest.substr(0, 3)).value_or(0);
            return;
        }
        const auto [name, rest] = split(line, ':');
        std::string_view value = rest.value_or("");
        value.remove_prefix(std::min(value.find_first_not_of(" \t"), value.size()));
        value = value.substr(0, value.find_last_not_of(" \t") + 1);
        const std::string key = lower(name);
        if (key == "content-type") contentType = lower(value);
        if (key == "content-range") contentRange = value;
        if (key == "content-length") length = number<uint64_t>(value);
        if (key == "etag") etag = value;
        if (key == "last-modified") lastModified = value;
    }

    std::string validator() const {
        const std::string& best = strong_tag(etag) ? etag : lastModified;
        return safe_in_header(best) ? best : "";
    }
};

struct Range {
    uint64_t first, last, total;
};
std::optional<Range> parse_range(std::string_view text) {
    const auto [unit, rest] = split(text, ' ');
    const auto [span, total] = split(rest.value_or(""), '/');
    const auto [first, last] = split(span, '-');
    const auto a = number<uint64_t>(first), b = number<uint64_t>(last.value_or("")),
               c = number<uint64_t>(total.value_or(""));
    if (lower(unit) != "bytes" || !a || !b || !c || *a > *b || *b >= *c) return {};
    return Range{*a, *b, *c};
}

// One request in progress. onHead and onBody return false to end it early.
struct Transfer {
    std::function<bool(const Head&)> onHead;
    std::function<bool(const char*, size_t)> onBody;
    const std::atomic<bool>* stop = nullptr;
    std::function<bool()> keepGoing;
    Activity* activity = nullptr;
    Head head;
    bool headDone = false;
    bool stopped = false;
    bool threw = false;

    bool stop_now() {
        try {
            return stopped = stopped || (stop && *stop) || (keepGoing && !keepGoing());
        } catch (...) {
            return stopped = threw = true;
        }
    }
};

// Nothing may throw through curl, which is C. Returning less than `size` makes curl end the transfer.
template <typename Function>
size_t guarded(Transfer& transfer, size_t size, Function function) {
    try {
        return function() ? size : 0;
    } catch (...) {
        transfer.threw = true;
        return 0;
    }
}

size_t header_callback(char* data, size_t, size_t size, void* user) {
    auto& transfer = *static_cast<Transfer*>(user);
    if (transfer.activity) transfer.activity->reach(Step::Body);
    return guarded(transfer, size, [&] {
        if (transfer.headDone) return true;  // trailers
        std::string_view line(data, size);
        while (line.ends_with('\n') || line.ends_with('\r')) line.remove_suffix(1);
        if (!line.empty()) {
            transfer.head.read_line(line);
            return true;
        }
        if (transfer.head.status < 200) return true;  // "100 Continue": the real reply follows
        transfer.headDone = true;
        return transfer.onHead(transfer.head);
    });
}

size_t body_callback(char* data, size_t, size_t size, void* user) {
    auto& transfer = *static_cast<Transfer*>(user);
    return guarded(transfer, size, [&] {
        if (size == 0) return true;
        return transfer.headDone && !transfer.stop_now() && transfer.onBody(data, size);
    });
}

// For each new socket, before it connects.
int socket_callback(void* user, [[maybe_unused]] curl_socket_t socket, curlsocktype) {
    Activity* const activity = static_cast<Transfer*>(user)->activity;
    if (activity) activity->reach(Step::Connect);
#ifdef __PPU__
    // On a socket that blocks, a silent server would hold the thread for ever, and curl doesn't look whether its own call
    // failed. See shared/ps3/socket_flags.c.
    const int on = 1;
    const int error = setsockopt(socket, SOL_SOCKET, SO_NBIO, &on, sizeof on) == 0 ? 0 : errno;
    if (activity) activity->socketError = error;
    if (error != 0) return CURL_SOCKOPT_ERROR;
#endif
    return CURL_SOCKOPT_OK;
}

// Right before a handshake.
CURLcode handshake_callback(CURL*, void*, void* user) {
    static_cast<Activity*>(user)->reach(Step::Handshake);
    return CURLE_OK;
}

bool certificate_error(CURLcode code) {
    return code == CURLE_PEER_FAILED_VERIFICATION || code == CURLE_SSL_CACERT_BADFILE ||
           code == CURLE_SSL_ISSUER_ERROR;
}

struct Free {
    void operator()(CURL* easy) const { curl_easy_cleanup(easy); }
    void operator()(curl_slist* list) const { curl_slist_free_all(list); }
};

class CurlHttp final : public Http {
public:
    CurlHttp(std::string caFile, const std::atomic<bool>* stop, Activity* activity, std::function<bool(const std::string&)> nameMissing)
        : caFile_(std::move(caFile)), stop_(stop), activity_(activity), nameMissing_(std::move(nameMissing)) {
        static const CURLcode ready = curl_global_init(CURL_GLOBAL_DEFAULT);
        if (ready == CURLE_OK) multi_ = curl_multi_init();
    }
    ~CurlHttp() override {
        if (multi_) curl_multi_cleanup(multi_);
    }
    CurlHttp(const CurlHttp&) = delete;
    CurlHttp& operator=(const CurlHttp&) = delete;

    Net send(const Request& request, Reply& reply) override {
        reply = {};
        const bool post = request.method == "POST";
        if (!post && request.method != "GET" && request.method != "DELETE") return Net::Offline;

        Easy easy;
        easy.bearer(request.bearer);
        if (post) {
            easy.header("Content-Type: application/json");
            easy.header("Expect:");  // otherwise curl may wait a second for "100 Continue"
            easy.set(CURLOPT_POST, 1L);
            easy.set(CURLOPT_POSTFIELDS, request.body.c_str());
            easy.set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.size()));
        } else if (request.method == "DELETE") {
            easy.set(CURLOPT_CUSTOMREQUEST, "DELETE");
        }

        std::string body;
        bool redirected = false, tooLarge = false;
        Transfer transfer;
        transfer.stop = stop_;
        transfer.keepGoing = request.keepGoing;
        transfer.onHead = [&](const Head& head) {
            reply.status = head.status;
            redirected = head.status >= 300 && head.status < 400;
            return !redirected;
        };
        transfer.onBody = [&](const char* data, size_t size) {
            tooLarge = size > request.maxBytes - body.size();
            if (!tooLarge) body.append(data, size);
            return !tooLarge;
        };
        const CURLcode code = run(easy, request.url, transfer);
        if (redirected) return Net::Redirected;
        if (tooLarge) return Net::TooLarge;
        if (transfer.threw) return Net::NoMemory;
        if (transfer.stopped) return Net::Stopped;
        if (certificate_error(code)) return Net::BadCertificate;
        if (code == CURLE_COULDNT_RESOLVE_HOST && nameMissing_) reply.nameMissing = nameMissing_(name_of(request.url));
        if (code != CURLE_OK) return Net::Offline;
        reply.body = std::move(body);
        return Net::Ok;
    }

    FetchEnd fetch(const Fetch& request, const Sink& sink) override {
        const bool ranged = request.end != 0;
        if (ranged && (request.end <= request.offset || request.end > request.expectedSize)) return FetchEnd::Changed;
        if (request.offset == request.expectedSize) return FetchEnd::Complete;
        if (request.offset > request.expectedSize) return FetchEnd::Changed;
        if (origin_of(request.url).empty()) return FetchEnd::Missing;

        const bool resuming = request.offset > 0;
        const uint64_t wanted = ranged ? request.end : request.expectedSize;
        Easy easy;
        easy.bearer(request.bearer);
        if (resuming || ranged) {
            const std::string last = ranged ? std::to_string(request.end - 1) : "";
            easy.set(CURLOPT_RANGE, (std::to_string(request.offset) + "-" + last).c_str());
            if (request.validator && !request.validator->empty()) {
                // Without If-Range two versions of the file could be joined, so start over instead.
                if (!safe_in_header(*request.validator)) return FetchEnd::Changed;
                easy.header("If-Range: " + *request.validator);
            }
        }

        std::optional<FetchEnd> end;
        uint64_t position = request.offset, limit = request.offset;
        Transfer transfer;
        transfer.stop = request.stop;
        transfer.keepGoing = request.keepGoing;
        transfer.onHead = [&](const Head& head) {
            end = refusal(head, request, limit);
            if (end) return false;
            // Ranges come in any order, so with an end the first reply that has one sets it.
            if (request.validator && (ranged ? request.validator->empty() : !resuming))
                *request.validator = head.validator();
            return true;
        };
        transfer.onBody = [&](const char* data, size_t size) {
            if (size > limit - position)
                end = FetchEnd::Changed;
            else if (!sink(data, size))
                end = FetchEnd::SinkFailed;
            else
                position += size;
            return !end;
        };
        const CURLcode code = run(easy, request.url, transfer);
        if (end) return *end;
        if (transfer.threw) return FetchEnd::SinkFailed;
        if (position == wanted) return FetchEnd::Complete;
        if (transfer.stopped) return FetchEnd::Stopped;
        return certificate_error(code) ? FetchEnd::BadCertificate : FetchEnd::Offline;
    }

private:
    // A curl handle with its headers. One failed option fails the whole request.
    struct Easy {
        std::unique_ptr<curl_slist, Free> headers;
        std::unique_ptr<CURL, Free> handle{curl_easy_init()};
        bool ok = handle != nullptr;

        template <typename Value>
        void set(CURLoption option, Value value) {
            ok = ok && curl_easy_setopt(handle.get(), option, value) == CURLE_OK;
        }
        void header(const std::string& line) {
            curl_slist* longer = curl_slist_append(headers.get(), line.c_str());
            if (!longer) {
                ok = false;
                return;
            }
            (void)headers.release();
            headers.reset(longer);
        }
        void bearer(const std::string& token) {
            // A token with a line break can't be valid: the server answers 401 when it is left out.
            if (!token.empty() && safe_in_header(token)) header("Authorization: Bearer " + token);
        }
    };

    // Why the reply can't be used, or nothing. Sets limit to where its bytes must end.
    static std::optional<FetchEnd> refusal(const Head& head, const Fetch& request, uint64_t& limit) {
        const long status = head.status;
        if (status == 401) return FetchEnd::Unauthorized;
        if (status == 416) return FetchEnd::Changed;
        if (status == 408 || status == 429 || status >= 500) return FetchEnd::ServerBusy;
        if (status >= 400) return FetchEnd::Missing;
        if (status >= 300) return FetchEnd::Redirected;
        if ((status == 200 || status == 206) && head.contentType.starts_with("text/html")) return FetchEnd::ServerBusy;

        limit = request.expectedSize;
        if (request.offset == 0 && !request.end) {
            if (status != 200) return FetchEnd::Changed;
        } else {
            const auto range = parse_range(head.contentRange);
            if (status != 206 || !range || range->first != request.offset || range->total != request.expectedSize)
                return FetchEnd::Changed;
            // Some servers ignore If-Range.
            if (request.validator && strong_tag(*request.validator) && strong_tag(head.etag) &&
                *request.validator != head.etag)
                return FetchEnd::Changed;
            limit = range->last + 1;
            if (request.end) {
                if (limit != request.end) return FetchEnd::Changed;
                // A 206 has the tag that a 200 would have, so another one, a weak one or none is another version.
                if (request.validator && strong_tag(*request.validator) && *request.validator != head.etag)
                    return FetchEnd::Changed;
                // A validator that is a date.
                if (request.validator && !request.validator->empty() && !strong_tag(*request.validator) &&
                    !head.lastModified.empty() && *request.validator != head.lastModified)
                    return FetchEnd::Changed;
            }
        }
        if (head.length && *head.length != limit - request.offset) return FetchEnd::Changed;
        return {};
    }

    // "https://romm.example.com:443" without the rest.
    static std::string name_of(const std::string& url) {
        const std::string origin = origin_of(url);
        const size_t start = origin.find("://") + 3;
        return origin.substr(start, origin.rfind(':') - start);
    }

    // Checked before connecting, so a missing file is never reported as a server that is offline.
    bool ca_file_readable() const { return std::ifstream(caFile_, std::ios::binary).peek() != EOF; }

    CURLcode run(Easy& easy, const std::string& url, Transfer& transfer) {
        const std::string origin = origin_of(url);
        if (!multi_ || origin.empty()) return CURLE_FAILED_INIT;
        if (transfer.stop_now()) return CURLE_ABORTED_BY_CALLBACK;
        if (origin.starts_with("https:") && !ca_file_readable()) return CURLE_SSL_CACERT_BADFILE;

        transfer.activity = activity_;
        easy.set(CURLOPT_URL, url.c_str());
        easy.set(CURLOPT_HTTPHEADER, easy.headers.get());
        easy.set(CURLOPT_HEADERFUNCTION, header_callback);
        easy.set(CURLOPT_HEADERDATA, &transfer);
        easy.set(CURLOPT_WRITEFUNCTION, body_callback);
        easy.set(CURLOPT_WRITEDATA, &transfer);
        easy.set(CURLOPT_SOCKOPTFUNCTION, socket_callback);
        easy.set(CURLOPT_SOCKOPTDATA, &transfer);
        easy.set(CURLOPT_HTTP_VERSION, static_cast<long>(CURL_HTTP_VERSION_1_1));
        easy.set(CURLOPT_HTTP09_ALLOWED, 0L);
        easy.set(CURLOPT_FOLLOWLOCATION, 0L);
        easy.set(CURLOPT_PROXY, "");  // empty: also ignore the proxy environment variables
        easy.set(CURLOPT_NETRC, static_cast<long>(CURL_NETRC_IGNORED));
        easy.set(CURLOPT_NOSIGNAL, 1L);
        easy.set(CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
        easy.set(CURLOPT_SSL_VERIFYPEER, 1L);
        easy.set(CURLOPT_SSL_VERIFYHOST, 2L);
        easy.set(CURLOPT_CAINFO, caFile_.c_str());
        easy.set(CURLOPT_CAPATH, static_cast<const char*>(nullptr));
        easy.set(CURLOPT_CONNECTTIMEOUT, connectTimeoutSeconds);
        easy.set(CURLOPT_LOW_SPEED_LIMIT, 1L);
        easy.set(CURLOPT_LOW_SPEED_TIME, stallSeconds);
        if (!easy.ok || curl_multi_add_handle(multi_, easy.handle.get()) != CURLM_OK) return CURLE_FAILED_INIT;
        if (activity_) {
            // Not with set: a curl that can't do this only leaves the step out of the log.
            curl_easy_setopt(easy.handle.get(), CURLOPT_SSL_CTX_FUNCTION, handshake_callback);
            curl_easy_setopt(easy.handle.get(), CURLOPT_SSL_CTX_DATA, activity_);
            activity_->begin();
        }
        const CURLcode code = drive(easy.handle.get(), origin.starts_with("https:"), transfer);
        curl_multi_remove_handle(multi_, easy.handle.get());
        if (activity_) activity_->end(code);
        return code;
    }

    // Tells activity_ when only the answer is still to come.
    void note_step(CURL* easy, bool secure) {
        if (!activity_ || activity_->now().step >= Step::FirstByte) return;
        double seconds = 0;
        const CURLINFO last = secure ? CURLINFO_APPCONNECT_TIME : CURLINFO_CONNECT_TIME;
        if (curl_easy_getinfo(easy, last, &seconds) == CURLE_OK && seconds > 0) activity_->reach(Step::FirstByte);
    }

    // The multi interface with short waits, because curl_easy_perform can take over a second to notice a stop.
    CURLcode drive(CURL* easy, bool secure, Transfer& transfer) {
        while (!transfer.stop_now()) {
            int running = 0, ready = 0, left = 0;
            if (curl_multi_perform(multi_, &running) != CURLM_OK) return CURLE_FAILED_INIT;
            note_step(easy, secure);
            if (running == 0) {
                const CURLMsg* message = curl_multi_info_read(multi_, &left);
                return message ? message->data.result : CURLE_FAILED_INIT;
            }
            if (curl_multi_wait(multi_, nullptr, 0, waitMilliseconds, &ready) != CURLM_OK) return CURLE_FAILED_INIT;
            // With no socket open yet, curl_multi_wait returns at once.
            if (ready == 0) usleep(5000);
        }
        return CURLE_ABORTED_BY_CALLBACK;
    }

    std::string caFile_;
    const std::atomic<bool>* const stop_;  // for send
    Activity* const activity_;
    const std::function<bool(const std::string&)> nameMissing_;
    CURLM* multi_ = nullptr;
};

}  // namespace

std::unique_ptr<Http> curl_http(std::string caFile, const std::atomic<bool>* stop, Activity* activity,
                                std::function<bool(const std::string& name)> nameMissing) {
    return std::make_unique<CurlHttp>(std::move(caFile), stop, activity, std::move(nameMissing));
}

}  // namespace rb
