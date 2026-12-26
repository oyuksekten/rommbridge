#include "check.hpp"
#include "rb/http.hpp"

#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using rb::Fetch;
using rb::FetchEnd;
using rb::Net;

namespace {

std::string port(const std::string& server) {
    const char* value = std::getenv(("RB_PORT_" + server).c_str());
    if (!value) throw std::runtime_error("run the tests with tests/run.sh");
    return value;
}
std::string at(const std::string& path) { return "http://127.0.0.1:" + port("MAIN") + path; }
// By name: mbedTLS 2.28, used on PS3, ignores the IP addresses listed in a certificate.
std::string tls_at(const std::string& server, const std::string& path) {
    return "https://localhost:" + port(server) + path;
}
std::string certificate(const std::string& name) {
    return std::string(std::getenv("RB_CERTIFICATES")) + "/" + name + ".pem";
}

char pattern(uint64_t position) { return static_cast<char>(position * 7 % 251); }
bool matches(const std::string& data, uint64_t offset) {
    for (size_t i = 0; i < data.size(); ++i)
        if (data[i] != pattern(offset + i)) return false;
    return true;
}

std::string get(const std::string& url) {
    rb::Reply reply;
    const Net net = rb::curl_http("")->send({"GET", url, "", ""}, reply);
    if (net != Net::Ok || reply.status != 200) throw std::runtime_error("GET " + url + " failed");
    return reply.body;
}
// Every request the fake server got for a path, with lower-case header names.
std::string requests(const std::string& path, const std::string& server = "main") {
    return get(at("/_requests/" + server + path));
}
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

struct Result {
    FetchEnd end;
    std::string body;
    int sinkCalls = 0;
};
Result fetch(const Fetch& request, const std::string& caFile = "") {
    Result result{};
    result.end = rb::curl_http(caFile)->fetch(request, [&](const char* data, size_t size) {
        ++result.sinkCalls;
        result.body.append(data, size);
        return true;
    });
    return result;
}
Fetch file(const std::string& url, uint64_t size, uint64_t offset = 0) {
    Fetch request;
    request.url = url;
    request.offset = offset;
    request.expectedSize = size;
    return request;
}
bool refused(const Fetch& request, FetchEnd end) {
    const Result result = fetch(request);
    if (result.end != end) std::printf("  ended with %d\n", static_cast<int>(result.end));
    return result.end == end && result.sinkCalls == 0;
}

struct Socket {
    int fd = -1;
    explicit Socket(int flags = 0) : fd(socket(AF_INET, SOCK_STREAM | flags, 0)) {}
    ~Socket() { close(fd); }
    Socket(const Socket&) = delete;
};
// Accepts nobody: the kernel answers `backlog` + 1 connections and ignores the rest.
struct DeafServer {
    Socket socket;
    sockaddr_in address{};
    explicit DeafServer(int backlog) {
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(address);
        if (bind(socket.fd, reinterpret_cast<sockaddr*>(&address), size) != 0 || listen(socket.fd, backlog) != 0 ||
            getsockname(socket.fd, reinterpret_cast<sockaddr*>(&address), &size) != 0)
            throw std::runtime_error("cannot listen");
    }
    std::string host() const { return "127.0.0.1:" + std::to_string(ntohs(address.sin_port)); }
    bool answers(const Socket& client) const {
        connect(client.fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
        pollfd wait{client.fd, POLLOUT, 0};
        return poll(&wait, 1, 100) == 1;
    }
};

// Stops the fetch a moment after `bodyBytes` have arrived, and checks that no others did. from: that moment begins only in this
// step. An https request first reads the certificates' file, and a busy disk can take seconds for that.
bool stops_quickly(Fetch request, size_t bodyBytes = 0, rb::Step from = rb::Step::None) {
    constexpr int longestWait = 10'000;  // milliseconds for the step
    rb::Activity activity;
    std::atomic<bool> stop = false, over = false;
    bool begun = false;
    std::atomic<size_t> arrived = 0;
    request.stop = &stop;
    Clock::time_point asked;
    std::thread other([&] {
        for (int i = 0; i < 500 && arrived < bodyBytes; ++i) std::this_thread::sleep_for(10ms);
        for (int i = 0; i < longestWait && !over && activity.now().step < from; ++i) std::this_thread::sleep_for(1ms);
        begun = activity.now().step >= from;
        if (begun) std::this_thread::sleep_for(200ms);
        asked = Clock::now();
        stop = true;
    });
    const FetchEnd end = rb::curl_http(certificate("tls_good"), nullptr, &activity)->fetch(request, [&](const char*, size_t size) {
        arrived += size;
        return true;
    });
    const auto ended = Clock::now();
    const bool endedBeforeStop = !stop;
    over = true;
    other.join();
    if (!begun) {
        std::printf("  the request %s step %d\n", endedBeforeStop ? "ended before" : "took more than 10 s to come to", static_cast<int>(from));
        return false;
    }
    return end == FetchEnd::Stopped && !endedBeforeStop && ended - asked < 1s && arrived == bodyBytes;
}

struct Asked {
    int times = 0;
    Clock::duration longestGap{};
};
// Lets the fetch go on for half a second. Notes how often it was asked.
FetchEnd fetch_for_a_while(Fetch request, Asked& asked) {
    const auto start = Clock::now();
    auto last = start;
    request.keepGoing = [&] {
        const auto now = Clock::now();
        asked.longestGap = std::max(asked.longestGap, now - last);
        last = now;
        ++asked.times;
        return now - start < 500ms;
    };
    const FetchEnd end = fetch(request, certificate("tls_good")).end;
    asked.longestGap = std::max(asked.longestGap, Clock::now() - last);
    return end;
}
bool keeps_asking(const Fetch& request) {
    Asked asked;
    const FetchEnd end = fetch_for_a_while(request, asked);
    // 100 ms, and some time for a busy PC.
    return end == FetchEnd::Stopped && asked.times >= 5 && asked.longestGap < 200ms;
}

}  // namespace

TEST(whole_file) {
    const Result result = fetch(file(at("/file/300000/whole"), 300000));
    CHECK(result.end == FetchEnd::Complete);
    CHECK(result.body.size() == 300000);
    CHECK(matches(result.body, 0));
    CHECK(!has(requests("/file/300000/whole"), "range:"));
}

TEST(starts_a_file_over_4gib) {
    std::atomic<bool> stop = false;
    Fetch request = file(at("/file/5368709120/large"), 5ull << 30);
    request.stop = &stop;
    std::string body;
    const FetchEnd end = rb::curl_http("")->fetch(request, [&](const char* data, size_t length) {
        body.append(data, length);
        stop = true;
        return true;
    });
    CHECK(end == FetchEnd::Stopped);
    CHECK(!body.empty() && matches(body, 0));
}

TEST(resume_past_4gib) {
    constexpr uint64_t offset = 4294967296 + 5, size = 5ull << 30;
    static_assert(offset * 7 % 251 != uint32_t(offset) * 7 % 251);
    std::atomic<bool> stop = false;
    Fetch request = file(at("/file/5368709120/big"), size, offset);
    request.stop = &stop;
    std::string body;
    const FetchEnd end = rb::curl_http("")->fetch(request, [&](const char* data, size_t length) {
        body.append(data, length);
        stop = true;
        return true;
    });
    CHECK(end == FetchEnd::Stopped);
    CHECK(!body.empty() && body[0] == pattern(offset));
    CHECK(matches(body, offset));
    CHECK(has(requests("/file/5368709120/big"), "range: bytes=4294967301-"));
}

TEST(drop_then_resume) {
    const Result first = fetch(file(at("/drop/70000/file/100000/dropped"), 100000));
    CHECK(first.end == FetchEnd::Offline);
    CHECK(first.body.size() == 70000);
    const Result second = fetch(file(at("/file/100000/dropped"), 100000, first.body.size()));
    CHECK(second.end == FetchEnd::Complete);
    const std::string joined = first.body + second.body;
    CHECK(joined.size() == 100000);
    CHECK(matches(joined, 0));
}

TEST(short_range_is_offline_after_its_bytes) {
    const Result result = fetch(file(at("/shortrange/30/file/1000/short"), 1000, 100));
    CHECK(result.end == FetchEnd::Offline);
    CHECK(result.body.size() == 30);
    CHECK(matches(result.body, 100));
}

TEST(no_range_support) { CHECK(refused(file(at("/norange/file/1000/a"), 1000, 100), FetchEnd::Changed)); }
TEST(wrong_offset) { CHECK(refused(file(at("/shift/file/1000/a"), 1000, 100), FetchEnd::Changed)); }
TEST(size_differs) { CHECK(refused(file(at("/total/1001/file/1000/a"), 1000, 100), FetchEnd::Changed)); }
TEST(unknown_total) { CHECK(refused(file(at("/total/unknown/file/1000/a"), 1000, 100), FetchEnd::Changed)); }

TEST(length_disagrees_with_the_range) {
    for (const std::string length : {"899", "901", "1000"})
        CHECK(refused(file(at("/length/" + length + "/file/1000/a"), 1000, 100), FetchEnd::Changed));
}

TEST(bad_content_range) {
    for (const std::string value : {"none", "bytes", "bytes_100-999", "bytes_-100-999~1000", "bytes_100-~1000",
                                    "items_100-999~1000", "bytes_100-1000~1000", "bytes_100-99~1000",
                                    "bytes_100-999~1000x", "bytes_18446744073709551716-999~1000"})
        CHECK(refused(file(at("/contentrange/" + value + "/file/1000/a"), 1000, 100), FetchEnd::Changed));
}

TEST(size_differs_at_start) {
    CHECK(refused(file(at("/file/1000/a"), 999), FetchEnd::Changed));
    CHECK(refused(file(at("/file/1000/a"), 1001), FetchEnd::Changed));
}

TEST(no_length_counts_bytes) {
    for (const std::string fault : {"/nolength", "/chunked"}) {
        const std::string url = at(fault + "/file/50000/counted");
        const Result exact = fetch(file(url, 50000));
        CHECK(exact.end == FetchEnd::Complete);
        CHECK(exact.body.size() == 50000 && matches(exact.body, 0));
        const Result excess = fetch(file(url, 49999));
        CHECK(excess.end == FetchEnd::Changed);
        CHECK(excess.body.size() <= 49999 && matches(excess.body, 0));
        const Result fewer = fetch(file(url, 50001));
        CHECK(fewer.end == FetchEnd::Offline);
        CHECK(fewer.body.size() == 50000);
    }
}

TEST(nothing_left_needs_no_request) {
    CHECK(refused(file(at("/file/1000/done"), 1000, 1000), FetchEnd::Complete));
    CHECK(refused(file(at("/file/1000/done"), 1000, 1001), FetchEnd::Changed));
    CHECK(refused(file(at("/file/1000/done"), 0), FetchEnd::Complete));
    CHECK(requests("/file/1000/done").empty());
}

TEST(changed_file_of_same_size) {
    std::string validator = "from an older download";
    Fetch request = file(at("/changing/drop/400/file/1000/edited"), 1000);
    request.validator = &validator;
    CHECK(fetch(request).end == FetchEnd::Offline);
    CHECK(validator.starts_with("\"version-"));
    CHECK(!has(requests("/changing/drop/400/file/1000/edited"), "range:"));  // neither Range nor If-Range
    const std::string saved = validator;
    request.offset = 400;
    CHECK(refused(request, FetchEnd::Changed));
    CHECK(validator == saved);
    CHECK(has(requests("/changing/drop/400/file/1000/edited"), "if-range: " + saved));
}

TEST(changed_file_when_the_server_ignores_if_range) {
    std::string validator = "\"an older version\"";
    Fetch request = file(at("/noifrange/file/1000/ignored"), 1000, 400);
    request.validator = &validator;
    CHECK(refused(request, FetchEnd::Changed));
    CHECK(validator == "\"an older version\"");
}

TEST(resumes_when_versions_cant_be_compared) {
    const std::string tag = "\"an older version\"", date = "Mon, 01 Jan 2001 00:00:00 GMT";
    const std::pair<std::string, std::string> cases[] = {{"/notags", tag}, {"/weaktag", tag}, {"", date}};
    for (const auto& [fault, saved] : cases) {
        std::string validator = saved;
        Fetch request = file(at("/noifrange" + fault + "/file/1000/unknown"), 1000, 400);
        request.validator = &validator;
        const Result result = fetch(request);
        CHECK(result.end == FetchEnd::Complete);
        CHECK(result.body.size() == 600 && matches(result.body, 400));
    }
}

TEST(unchanged_file_resumes) {
    const std::string date = "Tue, 14 Nov 2023 22:13:20 GMT";
    const std::pair<std::string, std::string> cases[] = {{"", "\"1000-same\""}, {"/weaktag", date}};
    for (const auto& [fault, expected] : cases) {
        std::string validator;
        Fetch request = file(at(fault + "/drop/400/file/1000/same"), 1000);
        request.validator = &validator;
        CHECK(fetch(request).end == FetchEnd::Offline);
        CHECK(validator == expected);
        request.url = at(fault + "/file/1000/same");
        request.offset = 400;
        const Result result = fetch(request);
        CHECK(result.end == FetchEnd::Complete);
        CHECK(result.body.size() == 600 && matches(result.body, 400));
        CHECK(validator == expected);
        CHECK(has(requests(fault + "/file/1000/same"), "if-range: " + expected));
    }
}

TEST(validator_is_set_before_the_sink) {
    std::string validator = "old", seen;
    Fetch request = file(at("/file/1000/early"), 1000);
    request.validator = &validator;
    rb::curl_http("")->fetch(request, [&](const char*, size_t) {
        seen = validator;
        return true;
    });
    CHECK(seen == "\"1000-early\"");
}

TEST(no_validator_in_reply) {
    std::string validator = "old";
    Fetch request = file(at("/notags/file/1000/untagged"), 1000);
    request.validator = &validator;
    CHECK(fetch(request).end == FetchEnd::Complete);
    CHECK(validator.empty());
    request.offset = 400;
    CHECK(fetch(request).end == FetchEnd::Complete);
    CHECK(!has(requests("/notags/file/1000/untagged"), "if-range:"));
}

TEST(line_breaks_never_reach_a_header) {
    std::string validator = "\"a\"\r\nX-Injected: 1";
    Fetch request = file(at("/file/1000/injected"), 1000, 100);
    request.validator = &validator;
    CHECK(refused(request, FetchEnd::Changed));
    request.validator = nullptr;
    request.bearer = "token\r\nX-Injected: 1";
    fetch(request);
    const std::string log = requests("/file/1000/injected");
    CHECK(!log.empty());
    CHECK(!has(log, "x-injected"));
}

// A fetch of [offset, end).
Fetch part(const std::string& url, uint64_t size, uint64_t offset, uint64_t end) {
    Fetch request = file(url, size, offset);
    request.end = end;
    return request;
}

TEST(first_range) {
    std::string validator;
    Fetch request = part(at("/file/300000/first"), 300000, 0, 65536);
    request.validator = &validator;
    const Result result = fetch(request);
    CHECK(result.end == FetchEnd::Complete);
    CHECK(result.body.size() == 65536 && matches(result.body, 0));
    CHECK(validator == "\"300000-first\"");
    const std::string log = requests("/file/300000/first");
    CHECK(has(log, "range: bytes=0-65535\n"));
    CHECK(!has(log, "if-range:"));
}

TEST(range_from_the_middle) {
    constexpr uint64_t size = 100u << 20, offset = 40u << 20, length = 16u << 20;
    std::string validator = "\"104857600-middle\"";
    Fetch request = part(at("/file/104857600/middle"), size, offset, offset + length);
    request.validator = &validator;
    const Result result = fetch(request);
    CHECK(result.end == FetchEnd::Complete);
    CHECK(result.body.size() == length && matches(result.body, offset));
    CHECK(validator == "\"104857600-middle\"");
    const std::string log = requests("/file/104857600/middle");
    CHECK(has(log, "range: bytes=41943040-58720255\n"));
    CHECK(has(log, "if-range: \"104857600-middle\""));
}

TEST(range_of_the_last_bytes) {
    std::string validator;
    Fetch request = part(at("/file/100000/last"), 100000, 99000, 100000);
    request.validator = &validator;
    const Result result = fetch(request);
    CHECK(result.end == FetchEnd::Complete);
    CHECK(result.body.size() == 1000 && matches(result.body, 99000));
    CHECK(validator == "\"100000-last\"");  // the installer's first range needn't be the file's
}

TEST(range_at_the_start_checks_the_version) {
    std::string validator = "\"an older version\"";
    Fetch request = part(at("/file/1000/later"), 1000, 0, 100);
    request.validator = &validator;
    CHECK(refused(request, FetchEnd::Changed));  // the server answers If-Range with the whole file
    CHECK(has(requests("/file/1000/later"), "if-range: \"an older version\""));
    request.url = at("/noifrange/file/1000/later");
    CHECK(refused(request, FetchEnd::Changed));
    request.offset = 400;
    request.end = 500;
    CHECK(refused(request, FetchEnd::Changed));
    CHECK(validator == "\"an older version\"");
    validator = "\"a\"\r\nX-Injected: 1";
    request.url = at("/file/1000/unsent");
    CHECK(refused(request, FetchEnd::Changed));
    CHECK(requests("/file/1000/unsent").empty());
}

TEST(range_needs_the_tag_it_was_asked_with) {
    for (const std::string fault : {"/weaktag", "/notags"}) {
        std::string validator = "\"an older version\"";
        Fetch request = part(at("/noifrange" + fault + "/file/1000/untold"), 1000, 100, 200);
        request.validator = &validator;
        CHECK(refused(request, FetchEnd::Changed));
        CHECK(validator == "\"an older version\"");
    }
}

TEST(range_checks_a_date) {
    std::string validator = "Mon, 01 Jan 2001 00:00:00 GMT";
    Fetch request = part(at("/noifrange/weaktag/file/1000/dated"), 1000, 0, 100);
    request.validator = &validator;
    CHECK(refused(request, FetchEnd::Changed));
    validator = "Tue, 14 Nov 2023 22:13:20 GMT";
    const Result result = fetch(request);
    CHECK(result.end == FetchEnd::Complete);
    CHECK(result.body.size() == 100 && matches(result.body, 0));
    // A reply with a tag doesn't take the saved date's place.
    request.url = at("/file/1000/dated");
    CHECK(fetch(request).end == FetchEnd::Complete);
    CHECK(validator == "Tue, 14 Nov 2023 22:13:20 GMT");
}

TEST(range_outside_the_file_needs_no_request) {
    const std::string url = at("/file/1000/outside");
    CHECK(refused(part(url, 1000, 0, 1001), FetchEnd::Changed));
    CHECK(refused(part(url, 1000, 100, 100), FetchEnd::Changed));
    CHECK(refused(part(url, 1000, 100, 99), FetchEnd::Changed));
    CHECK(refused(part(url, 1000, 1000, 1000), FetchEnd::Changed));
    CHECK(refused(part(url, 0, 0, 1), FetchEnd::Changed));
    CHECK(requests("/file/1000/outside").empty());
}

TEST(range_answered_otherwise) {
    for (const std::string fault : {"/norange", "/shift", "/shortrange/99", "/longrange/1", "/total/1001", "/total/unknown",
                                    "/contentrange/none", "/length/101", "/extra/1", "/status/200", "/status/416"}) {
        std::string validator;
        Fetch request = part(at(fault + "/file/1000/other"), 1000, 100, 200);
        request.validator = &validator;
        CHECK(refused(request, FetchEnd::Changed));
        CHECK(validator.empty());
    }
    // The whole file, at offset 0 too, also when the range is all of it.
    CHECK(refused(part(at("/norange/file/1000/other"), 1000, 0, 100), FetchEnd::Changed));
    CHECK(refused(part(at("/norange/file/1000/other"), 1000, 0, 1000), FetchEnd::Changed));
}

TEST(range_with_too_many_bytes) {
    constexpr uint64_t offset = 100, length = 1u << 20;
    // No Content-Length: only the bytes themselves show it.
    for (const std::string fault : {"/chunked", "/nolength"}) {
        const Result result = fetch(part(at(fault + "/extra/300000/file/2000000/more"), 2000000, offset, offset + length));
        CHECK(result.end == FetchEnd::Changed);
        CHECK(result.body.size() <= length && matches(result.body, offset));
    }
}

TEST(range_cut_in_the_middle) {
    const Result result = fetch(part(at("/drop/300/file/1000/cut"), 1000, 100, 600));
    CHECK(result.end == FetchEnd::Offline);
    CHECK(result.body.size() == 300 && matches(result.body, 100));
}

TEST(busy_502) { CHECK(refused(file(at("/busy/file/1000/a"), 1000), FetchEnd::ServerBusy)); }

TEST(error_statuses) {
    const std::pair<int, FetchEnd> cases[] = {
        {401, FetchEnd::Unauthorized}, {403, FetchEnd::Missing},    {404, FetchEnd::Missing},
        {410, FetchEnd::Missing},      {400, FetchEnd::Missing},    {418, FetchEnd::Missing},
        {416, FetchEnd::Changed},      {408, FetchEnd::ServerBusy}, {429, FetchEnd::ServerBusy},
        {500, FetchEnd::ServerBusy},   {503, FetchEnd::ServerBusy}, {504, FetchEnd::ServerBusy},
        {301, FetchEnd::Redirected},   {304, FetchEnd::Redirected}, {308, FetchEnd::Redirected},
        {206, FetchEnd::Changed},      {203, FetchEnd::Changed}};
    for (const auto& [status, end] : cases) {
        std::string validator = "kept";
        Fetch request = file(at("/status/" + std::to_string(status) + "/file/10/a"), 10);
        request.validator = &validator;
        CHECK(refused(request, end));
        CHECK(validator == "kept");
    }
}

TEST(html_page_is_busy) {
    CHECK(refused(file(at("/html/file/1000/a"), 1000), FetchEnd::ServerBusy));
    CHECK(refused(file(at("/html/file/1000/a"), 1000, 100), FetchEnd::ServerBusy));
    CHECK(refused(file(at("/html/file/1000/a"), 500), FetchEnd::ServerBusy));
}

TEST(redirect_keeps_token) {
    Fetch request = file(at("/away/file/10/redirected"), 10);
    request.bearer = "made-up-token";
    CHECK(refused(request, FetchEnd::Redirected));
    rb::Reply reply;
    CHECK(rb::curl_http("")->send({"GET", request.url, "", request.bearer}, reply) == Net::Redirected);
    CHECK(reply.status == 302);
    CHECK(reply.body.empty());
    CHECK(requests("/file/10/redirected", "away").empty());

    get("http://127.0.0.1:" + port("AWAY") + "/echo/direct");
    CHECK(has(requests("/echo/direct", "away"), "GET /echo/direct"));
}

TEST(bearer_goes_in_its_header) {
    Fetch request = file(at("/file/10/private"), 10);
    request.bearer = "made-up-token";
    CHECK(fetch(request).end == FetchEnd::Complete);
    CHECK(has(requests("/file/10/private"), "\nauthorization: Bearer made-up-token\n"));
    get(at("/echo/public"));
    CHECK(!has(requests("/echo/public"), "authorization"));
}

TEST(proxy_settings_are_ignored) {
    const std::string proxy = "http://127.0.0.1:" + port("AWAY");
    setenv("http_proxy", proxy.c_str(), 1);
    setenv("all_proxy", proxy.c_str(), 1);
    CHECK(fetch(file(at("/file/10/direct"), 10)).end == FetchEnd::Complete);
    unsetenv("http_proxy");
    unsetenv("all_proxy");
    CHECK(has(requests("/file/10/direct"), "GET /file/10/direct\n"));
}

// A name that can't be looked up, without asking the network.
TEST(a_missing_name_is_told_apart) {
    const std::string name = std::string(64, 'a') + ".example";
    std::vector<std::string> asked;
    bool missing = true;
    const auto http = rb::curl_http("", nullptr, nullptr, [&](const std::string& one) { return asked.push_back(one), missing; });
    rb::Reply reply;
    CHECK(http->send({"GET", "http://" + name + ":8080/x", "", ""}, reply) == Net::Offline && reply.nameMissing);
    missing = false;
    CHECK(http->send({"GET", "http://" + name + "/", "", ""}, reply) == Net::Offline && !reply.nameMissing);
    CHECK((asked == std::vector<std::string>{name, name}));
    // Another reason, and an answer.
    missing = true;
    CHECK(http->send({"GET", "http://127.0.0.1:1/", "", ""}, reply) == Net::Offline && !reply.nameMissing);
    CHECK(http->send({"GET", at("/file/10/named"), "", ""}, reply) == Net::Ok && !reply.nameMissing && asked.size() == 2);
    CHECK(rb::curl_http("")->send({"GET", "http://" + name + "/", "", ""}, reply) == Net::Offline && !reply.nameMissing);
}

TEST(stop_flag) { CHECK(stops_quickly(file(at("/silent/file/10/a"), 10))); }
TEST(stop_flag_mid_body) { CHECK(stops_quickly(file(at("/stall/400/file/1000/a"), 1000), 400)); }

TEST(stop_flag_while_connecting) {
    DeafServer server(0);
    Socket first(SOCK_NONBLOCK), second(SOCK_NONBLOCK);
    CHECK(server.answers(first));
    CHECK(!server.answers(second));
    CHECK(stops_quickly(file("http://" + server.host() + "/", 10)));
}

TEST(stop_flag_during_tls_handshake) {
    DeafServer server(8);
    CHECK(stops_quickly(file("https://" + server.host() + "/", 10), 0, rb::Step::Handshake));
}

// Every way in which a server can go silent, with the step in which the request then is. PS3 once hung in some of them.
struct Silence {
    std::string url;
    rb::Step step;
    // For what has to stay open.
    std::vector<std::shared_ptr<void>> keep = {};
};
std::vector<Silence> silences() {
    const auto full = std::make_shared<DeafServer>(0), open = std::make_shared<DeafServer>(8);
    const auto first = std::make_shared<Socket>(SOCK_NONBLOCK), second = std::make_shared<Socket>(SOCK_NONBLOCK);
    if (!full->answers(*first) || full->answers(*second)) throw std::runtime_error("the connections are not as wanted");
    return {{"https://" + full->host() + "/", rb::Step::Connect, {full, first, second}},
            {"https://" + open->host() + "/", rb::Step::Handshake, {open}},
            {tls_at("HALF_HANDSHAKE", "/"), rb::Step::Handshake},
            {"http://" + open->host() + "/", rb::Step::FirstByte, {open}},
            {tls_at("TLS_GOOD", "/silent/file/1000/a"), rb::Step::FirstByte},
            {tls_at("TLS_GOOD", "/halfrecord/0/file/1000/a"), rb::Step::Body},
            {tls_at("TLS_GOOD", "/halfrecord/400/file/1000/a"), rb::Step::Body}};
}

TEST(stop_ends_a_silent_request_at_once) {
    for (const Silence& silence : silences())
        for (const bool download : {false, true}) {
            std::atomic<bool> stop = false;
            rb::Activity activity;
            const auto http = rb::curl_http(certificate("tls_good"), &stop, &activity);
            Clock::time_point asked;
            rb::Step before = rb::Step::None;
            std::thread other([&] {
                std::this_thread::sleep_for(500ms);
                before = activity.now().step;
                asked = Clock::now();
                stop = true;
            });
            bool stopped = false;
            if (download) {
                Fetch request = file(silence.url, 1000);
                request.stop = &stop;
                stopped = http->fetch(request, [](const char*, size_t) { return true; }) == FetchEnd::Stopped;
            } else {
                rb::Reply reply;
                stopped = http->send({"GET", silence.url, "", ""}, reply) == Net::Stopped;
            }
            const auto ended = Clock::now();
            other.join();
            if (before != silence.step) std::printf("  %s: step %d\n", silence.url.c_str(), static_cast<int>(before));
            CHECK(stopped);
            CHECK(ended >= asked && ended - asked < 200ms);
            CHECK(before == silence.step);
            const rb::Activity::Request now = activity.now(), last = activity.ended();
            CHECK(now.step == rb::Step::None);
            CHECK(last.number == now.number && last.step == silence.step && last.code == 42);  // CURLE_ABORTED_BY_CALLBACK
        }
}

// 20 seconds to connect, with the handshake, and 30 without a byte after that, or 35 because curl looks at the last 5 seconds.
// All at the same time.
TEST(a_silent_request_ends_by_itself) {
    const std::vector<Silence> all = silences();
    struct Outcome {
        FetchEnd end{};
        Clock::duration took{};
        rb::Activity activity;
    };
    std::vector<Outcome> outcomes(all.size());
    std::vector<std::thread> threads;
    for (size_t i = 0; i < all.size(); ++i)
        threads.emplace_back([&, i] {
            const auto start = Clock::now();
            const auto http = rb::curl_http(certificate("tls_good"), nullptr, &outcomes[i].activity);
            outcomes[i].end = http->fetch(file(all[i].url, 1000), [](const char*, size_t) { return true; });
            outcomes[i].took = Clock::now() - start;
        });
    for (std::thread& thread : threads) thread.join();
    for (size_t i = 0; i < all.size(); ++i) {
        CHECK(outcomes[i].end == FetchEnd::Offline);
        CHECK(outcomes[i].took > 15s && outcomes[i].took < 38s);
        CHECK(outcomes[i].activity.ended().step == all[i].step);
        CHECK(outcomes[i].activity.ended().code == 28);  // CURLE_OPERATION_TIMEDOUT
    }
}

TEST(activity_of_requests_that_work) {
    rb::Activity activity;
    CHECK(activity.now().step == rb::Step::None && activity.now().number == 0);
    const auto http = rb::curl_http(certificate("tls_good"), nullptr, &activity);
    rb::Reply reply;
    for (int number = 1; number <= 3; ++number) {  // from the second on over the same connection
        CHECK(http->send({"GET", tls_at("TLS_GOOD", "/echo"), "", ""}, reply) == Net::Ok);
        CHECK(activity.now().number == number && activity.now().step == rb::Step::None);
        CHECK(activity.ended().number == number && activity.ended().step == rb::Step::Body && activity.ended().code == 0);
    }
    rb::Step seen = rb::Step::None;
    CHECK(http->fetch(file(at("/file/1000/seen"), 1000), [&](const char*, size_t) {
        seen = activity.now().step;
        return true;
    }) == FetchEnd::Complete);
    CHECK(seen == rb::Step::Body);
    std::string url;
    {
        DeafServer closed(0);
        url = "http://" + closed.host() + "/";
    }
    CHECK(http->send({"GET", url, "", ""}, reply) == Net::Offline);
    CHECK(activity.ended().number == 5 && activity.ended().step == rb::Step::Connect && activity.ended().code == 7);
    CHECK(activity.socketError == rb::Activity::unknown);  // only the PS3 has a setting to tell about
}

TEST(stop_flag_before_start) {
    const std::atomic<bool> stop = true;
    Fetch request = file(at("/file/10/never"), 10);
    request.stop = &stop;
    CHECK(refused(request, FetchEnd::Stopped));
    CHECK(requests("/file/10/never").empty());
}

TEST(keep_going_while_silent) { CHECK(keeps_asking(file(at("/silent/file/10/asked"), 10))); }
TEST(keep_going_mid_body) { CHECK(keeps_asking(file(at("/stall/400/file/1000/asked"), 1000))); }

TEST(keep_going_while_connecting) {
    DeafServer server(0);
    Socket first(SOCK_NONBLOCK), second(SOCK_NONBLOCK);
    CHECK(server.answers(first));
    CHECK(!server.answers(second));
    CHECK(keeps_asking(file("http://" + server.host() + "/", 10)));
}

TEST(keep_going_false_before_start) {
    Fetch request = file(at("/file/10/not-asked-for"), 10);
    request.keepGoing = [] { return false; };
    CHECK(refused(request, FetchEnd::Stopped));
    CHECK(requests("/file/10/not-asked-for").empty());
}

TEST(keep_going_during_a_fast_transfer) {
    Fetch request = file(at("/file/300000/busy"), 300000);
    int asked = 0;
    request.keepGoing = [&] { return ++asked > 0; };
    CHECK(fetch(request).end == FetchEnd::Complete);
    CHECK(asked > 1);
    request.keepGoing = [&] { return --asked > 0; };
    asked = 3;
    CHECK(fetch(request).end == FetchEnd::Stopped);
}

TEST(sink_false) {
    int calls = 0;
    const auto end = rb::curl_http("")->fetch(file(at("/file/300000/full"), 300000), [&](const char*, size_t) {
        ++calls;
        return false;
    });
    CHECK(end == FetchEnd::SinkFailed);
    CHECK(calls == 1);
}

TEST(sink_throws) {
    const auto end = rb::curl_http("")->fetch(file(at("/file/300000/full"), 300000),
                                              [](const char*, size_t) -> bool { throw std::runtime_error("disk"); });
    CHECK(end == FetchEnd::SinkFailed);
}

TEST(keep_going_throws) {
    const auto http = rb::curl_http("");
    Fetch request = file(at("/file/300000/full"), 300000);
    for (const int good : {0, 1, 3}) {
        int asked = 0;
        request.keepGoing = [&]() -> bool {
            if (asked++ >= good) throw std::bad_alloc();
            return true;
        };
        CHECK(http->fetch(request, [](const char*, size_t) { return true; }) == FetchEnd::SinkFailed);
    }
    request.keepGoing = {};
    CHECK(http->fetch(request, [](const char*, size_t) { return true; }) == FetchEnd::Complete);
}

TEST(server_not_running) {
    std::string url;
    {
        DeafServer closed(0);
        url = "http://" + closed.host() + "/";
    }
    CHECK(refused(file(url, 10), FetchEnd::Offline));
    rb::Reply reply;
    CHECK(rb::curl_http("")->send({"GET", url, "", ""}, reply) == Net::Offline);
}

TEST(reply_over_limit) {
    const auto http = rb::curl_http("");
    for (const std::string fault : {"", "/chunked"}) {
        rb::Reply reply;
        rb::Request request{"GET", at(fault + "/file/1000/reply"), "", "", 1000};
        CHECK(http->send(request, reply) == Net::Ok);
        CHECK(reply.body.size() == 1000);
        request.maxBytes = 999;
        CHECK(http->send(request, reply) == Net::TooLarge);
        CHECK(reply.body.empty());
    }
}

TEST(send_can_be_stopped) {
    std::atomic<bool> stop = false;
    const auto http = rb::curl_http("", &stop);
    rb::Reply reply;
    CHECK(http->send({"GET", at("/echo"), "", ""}, reply) == Net::Ok);
    std::thread later([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        stop = true;
    });
    const auto start = std::chrono::steady_clock::now();
    CHECK(http->send({"GET", at("/stall/5/file/1000/quiet"), "", ""}, reply) == Net::Stopped);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
    CHECK(reply.body.empty());
    later.join();
    CHECK(http->send({"GET", at("/echo"), "", ""}, reply) == Net::Stopped);
}

TEST(send_methods) {
    const auto http = rb::curl_http("");
    rb::Reply reply;
    CHECK(http->send({"POST", at("/echo"), R"({"a":1})", ""}, reply) == Net::Ok);
    CHECK(reply.status == 200);
    CHECK(reply.body == R"(POST application/json {"a":1})");
    CHECK(http->send({"POST", at("/echo"), "", ""}, reply) == Net::Ok);
    CHECK(reply.body == "POST application/json ");
    CHECK(http->send({"DELETE", at("/echo"), "", ""}, reply) == Net::Ok);
    CHECK(reply.body == "DELETE none ");
    CHECK(http->send({"GET", at("/echo"), "", ""}, reply) == Net::Ok);
    CHECK(reply.body == "GET none ");
    const std::string large(2 << 20, 'x');
    CHECK(http->send({"POST", at("/echo/large"), large, ""}, reply) == Net::Ok);
    CHECK(reply.body == "POST application/json " + large);
    CHECK(!has(requests("/echo/large"), "expect:"));
}

TEST(send_returns_error_replies) {
    const auto http = rb::curl_http("");
    rb::Reply reply;
    CHECK(http->send({"GET", at("/status/401/a"), "", ""}, reply) == Net::Ok);
    CHECK(reply.status == 401);
    CHECK(reply.body == "status 401");
    CHECK(http->send({"GET", at("/busy/a"), "", ""}, reply) == Net::Ok);
    CHECK(reply.status == 502);
    CHECK(has(reply.body, "Bad Gateway"));
    CHECK(http->send({"GET", at("/drop/5/file/10/a"), "", ""}, reply) == Net::Offline);
    CHECK(reply.body.empty());
}

TEST(trusted_certificate) {
    const Result result = fetch(file(tls_at("TLS_GOOD", "/file/1000/a"), 1000), certificate("tls_good"));
    CHECK(result.end == FetchEnd::Complete);
    CHECK(matches(result.body, 0));
}

void check_untrusted(const std::string& server, const std::string& caFile) {
    const std::string url = tls_at(server, "/file/10/secret");
    const Result result = fetch(file(url, 10), caFile);
    CHECK(result.end == FetchEnd::BadCertificate);
    CHECK(result.sinkCalls == 0);
    rb::Reply reply;
    CHECK(rb::curl_http(caFile)->send({"GET", url, "", ""}, reply) == Net::BadCertificate);
}

TEST(expired_certificate) { check_untrusted("TLS_EXPIRED", certificate("tls_expired")); }
TEST(certificate_not_yet_valid) { check_untrusted("TLS_FUTURE", certificate("tls_future")); }
TEST(certificate_for_other_host) { check_untrusted("TLS_OTHER_HOST", certificate("tls_other_host")); }
TEST(certificate_from_unknown_issuer) { check_untrusted("TLS_GOOD", certificate("tls_other_host")); }

TEST(unusable_ca_file) {
    const std::string garbage = certificate("garbage");
    std::ofstream(garbage) << "not a certificate";
    for (const std::string& caFile : {std::string(), certificate("missing"), std::string("/tmp"), garbage})
        check_untrusted("TLS_GOOD", caFile);
    DeafServer silent(8);
    CHECK(fetch(file("https://" + silent.host() + "/", 10), certificate("missing")).end == FetchEnd::BadCertificate);
}

TEST(only_http_urls) {
    rb::Reply reply;
    CHECK(rb::curl_http("")->send({"GET", "file:///etc/hostname", "", ""}, reply) == Net::Offline);
    CHECK(refused(file("file:///etc/hostname", 10), FetchEnd::Missing));
    CHECK(refused(file("127.0.0.1:" + port("MAIN") + "/file/10/bare", 10), FetchEnd::Missing));
}

TEST(origin) {
    const std::pair<std::string_view, std::string_view> cases[] = {
        {"https://romm.example.com", "https://romm.example.com:443"},
        {"http://romm.example.com/", "http://romm.example.com:80"},
        {"HTTPS://RomM.Example.COM/Path?q#f", "https://romm.example.com:443"},
        {"http://192.0.2.7:8080/api", "http://192.0.2.7:8080"},
        {"https://romm.example.com:/", "https://romm.example.com:443"},
        {"https://romm.example.com:0443/", "https://romm.example.com:443"},
        {"https://romm.example.com?a=/b@c", "https://romm.example.com:443"},
        {"https://romm.example.com#@evil.example", "https://romm.example.com:443"},
        {"https://romm.example.com/a@b", "https://romm.example.com:443"},
        {"https://[2001:DB8::1]/", "https://[2001:db8::1]:443"},
        {"http://[::1]:8080/", "http://[::1]:8080"},
        {"https://good.example@evil.example/", "https://evil.example:443"},
        {"https://good.example:443@evil.example:444/", "https://evil.example:444"},
        {"https://good.example%2f@evil.example/", "https://evil.example:443"}};
    for (const auto& [url, expected] : cases) {
        const std::string origin = rb::origin_of(url);
        if (origin != expected) std::printf("  %.*s gave '%s'\n", int(url.size()), url.data(), origin.c_str());
        CHECK(origin == expected);
    }
}

TEST(origin_of_invalid_url) {
    using namespace std::string_view_literals;
    for (const std::string_view url :
         {""sv, "romm.example.com"sv, "ftp://romm.example.com/"sv, "file:///etc/passwd"sv, "https:/romm.example.com"sv,
          "https:romm.example.com"sv, "https://"sv, "https:///path"sv, "https://:443/"sv, "https://user@/"sv,
          "https://a.example:0/"sv, "https://a.example:65536/"sv, "https://a.example:18446744073709551617/"sv,
          "https://a.example:44x/"sv, "https://a.example:-1/"sv, "https://a.example:+1/"sv, "https://a.example:1:2/"sv,
          "https://a b.example/"sv, " https://a.example/"sv, "https://a.example/a b"sv, "https://a.example/\r\nX: 1"sv,
          "https://a.example\0.evil.example/"sv, "https://evil.example\\@good.example/"sv,
          "https://good.example\\.evil.example/"sv, "https://a@b@good.example/"sv, "https://good%2eexample/"sv,
          "https://::1/"sv, "https://[::1/"sv, "https://[::1]x/"sv, "https://[]/"sv, "https://[good.example]/"sv,
          "https://[1234]/"sv, "https://[fe80::1%25eth0]/"sv, "https://g\xc3\xb6od.example/"sv}) {
        const std::string origin = rb::origin_of(url);
        if (!origin.empty()) std::printf("  %.*s gave '%s'\n", int(url.size()), url.data(), origin.c_str());
        CHECK(origin.empty());
    }
}

TEST_MAIN
