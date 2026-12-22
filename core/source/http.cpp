#include "rb/http.hpp"

#include <curl/curl.h>
#include <unistd.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <optional>
#include <utility>

namespace rb {
namespace {

constexpr long connectTimeoutSeconds = 20;
constexpr long stallSeconds = 30;
constexpr int waitMilliseconds = 100;

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) c = lower(c);
    return result;
}

template <typename Number>
std::optional<Number> number(std::string_view text) {
    Number value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || text[0] == '-' || error != std::errc() || end != text.data() + text.size()) return {};
    return value;
}

// Splits text at the first separator. Without one, the second part has no value.
std::pair<std::string_view, std::optional<std::string_view>> split(std::string_view text, char separator) {
    const size_t at = text.find(separator);
    if (at == text.npos) return {text, {}};
    return {text.substr(0, at), text.substr(at + 1)};
}

bool safe_in_header(std::string_view text) {
    return std::ranges::none_of(text, [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}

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
        const bool strong = etag.size() > 2 && etag.starts_with('"') && etag.ends_with('"');
        const std::string& best = strong ? etag : lastModified;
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
    Head head;
    bool headDone = false;
    bool stopped = false;
    bool threw = false;

    bool stop_now() { return stopped = stopped || (stop && *stop); }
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
    explicit CurlHttp(std::string caFile) : caFile_(std::move(caFile)) {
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
        if (tooLarge || transfer.threw) return Net::TooLarge;
        if (certificate_error(code)) return Net::BadCertificate;
        if (code != CURLE_OK) return Net::Offline;
        reply.body = std::move(body);
        return Net::Ok;
    }

    FetchEnd fetch(const Fetch& request, const Sink& sink) override {
        if (request.offset == request.expectedSize) return FetchEnd::Complete;
        if (request.offset > request.expectedSize) return FetchEnd::Changed;
        if (origin_of(request.url).empty()) return FetchEnd::Missing;

        const bool resuming = request.offset > 0;
        Easy easy;
        easy.bearer(request.bearer);
        if (resuming) {
            easy.set(CURLOPT_RANGE, (std::to_string(request.offset) + "-").c_str());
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
        transfer.onHead = [&](const Head& head) {
            end = refusal(head, request, limit);
            if (end) return false;
            if (!resuming && request.validator) *request.validator = head.validator();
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
        if (position == request.expectedSize) return FetchEnd::Complete;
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
        if (request.offset == 0) {
            if (status != 200) return FetchEnd::Changed;
        } else {
            const auto range = parse_range(head.contentRange);
            if (status != 206 || !range || range->first != request.offset || range->total != request.expectedSize)
                return FetchEnd::Changed;
            limit = range->last + 1;
        }
        if (head.length && *head.length != limit - request.offset) return FetchEnd::Changed;
        return {};
    }

    // Checked before connecting, so a missing file is never reported as a server that is offline.
    bool ca_file_readable() const { return std::ifstream(caFile_, std::ios::binary).peek() != EOF; }

    CURLcode run(Easy& easy, const std::string& url, Transfer& transfer) {
        const std::string origin = origin_of(url);
        if (!multi_ || origin.empty()) return CURLE_FAILED_INIT;
        if (transfer.stop_now()) return CURLE_ABORTED_BY_CALLBACK;
        if (origin.starts_with("https:") && !ca_file_readable()) return CURLE_SSL_CACERT_BADFILE;

        easy.set(CURLOPT_URL, url.c_str());
        easy.set(CURLOPT_HTTPHEADER, easy.headers.get());
        easy.set(CURLOPT_HEADERFUNCTION, header_callback);
        easy.set(CURLOPT_HEADERDATA, &transfer);
        easy.set(CURLOPT_WRITEFUNCTION, body_callback);
        easy.set(CURLOPT_WRITEDATA, &transfer);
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
        const CURLcode code = drive(transfer);
        curl_multi_remove_handle(multi_, easy.handle.get());
        return code;
    }

    // The multi interface with short waits, because curl_easy_perform can take over a second to notice a stop.
    CURLcode drive(Transfer& transfer) {
        while (!transfer.stop_now()) {
            int running = 0, ready = 0, left = 0;
            if (curl_multi_perform(multi_, &running) != CURLM_OK) return CURLE_FAILED_INIT;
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
    CURLM* multi_ = nullptr;
};

bool valid_host(std::string_view host) {
    if (host.starts_with('[')) {
        if (!host.ends_with(']')) return false;
        host = host.substr(1, host.size() - 2);
        return std::ranges::count(host, ':') >= 2 && host.find_first_not_of("0123456789abcdef:.") == host.npos;
    }
    return !host.empty() && host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-._") == host.npos;
}

}  // namespace

std::unique_ptr<Http> curl_http(std::string caFile) { return std::make_unique<CurlHttp>(std::move(caFile)); }

// Stricter than curl on purpose: a URL that two parsers could read differently has no origin.
std::string origin_of(std::string_view url) {
    if (!safe_in_header(url) || url.find(' ') != url.npos) return {};
    const size_t mark = url.find("://");
    if (mark == url.npos) return {};
    const std::string scheme = lower(url.substr(0, mark));
    if (scheme != "http" && scheme != "https") return {};

    std::string_view authority = url.substr(mark + 3);
    authority = authority.substr(0, authority.find_first_of("/?#"));
    if (authority.find('\\') != authority.npos) return {};
    if (const auto [user, rest] = split(authority, '@'); rest) authority = *rest;

    const size_t bracket = authority.rfind(']');
    const size_t colon = authority.find(':', bracket == authority.npos ? 0 : bracket);
    const std::string host = lower(authority.substr(0, colon));
    if (!valid_host(host)) return {};
    unsigned port = scheme == "https" ? 443 : 80;
    if (colon != authority.npos && colon + 1 < authority.size())
        port = number<uint16_t>(authority.substr(colon + 1)).value_or(0);
    if (port == 0) return {};
    return scheme + "://" + host + ":" + std::to_string(port);
}

}  // namespace rb
