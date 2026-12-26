// Run the standalone request code on a PC. Only the SDK boundary is substituted.
// The end-to-end case uses curl and the same local certificate as the TV library.
#include "check.hpp"
#include "ps_server_keys.hpp"
#include "ps5/standalone/heartbeat.hpp"
#include "rb/http.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace {
using namespace rb::preview;
struct Mock {
    std::string url, body;
    int status = 200, depth = 0, calls = 0, fail = -1;
    size_t offset = 0;
    bool local = false, redirectsOff = false, timeout = false;
    int result() { return ++calls == fail ? -1 : 0; }
    int open(int handle) {
        CHECK(handle == depth + 1);
        if (result()) return -1;
        return ++depth;
    }
    int close(int handle) {
        CHECK(depth == handle);
        --depth;
        return 0;
    }
} mock;

CheckResult response(std::string body, int status = 200, int fail = -1) {
    mock = {};
    mock.body = std::move(body);
    mock.status = status;
    mock.fail = fail;
    const auto reply = heartbeat({"romm.example.org"});
    CHECK(!mock.depth);
    return reply;
}
}  // namespace

extern "C" {
int sceNetInit() { return 0; }
int sceNetPoolCreate(const char*, int, int) { return mock.open(1); }
int sceNetPoolDestroy(int id) { return mock.close(id); }
int sceSslInit(size_t) { return mock.open(2); }
int sceSslTerm(int id) { return mock.close(id); }
int sceHttp2Init(int pool, int ssl, size_t, int) {
    CHECK(pool == 1 && ssl == 2);
    return mock.open(3);
}
int sceHttp2Term(int id) { return mock.close(id); }
int sceHttp2CreateTemplate(int id, const char*, int, int) {
    CHECK(id == 3);
    return mock.open(4);
}
int sceHttp2DeleteTemplate(int id) { return mock.close(id); }
int sceHttp2CreateRequestWithURL(int agent, const char* method, const char* url, uint64_t length) {
    CHECK(agent == 4 && std::string_view(method) == "GET" && length == 0);
    mock.url = url;
    return mock.open(5);
}
int sceHttp2DeleteRequest(int id) { return mock.close(id); }
int sceHttp2SetAutoRedirect(int id, int enabled) {
    CHECK(id == 5 && !enabled);
    mock.redirectsOff = true;
    return mock.result();
}
int sceHttp2SetTimeOut(int id, unsigned timeout) {
    CHECK(id == 5 && timeout > 0);
    mock.timeout = true;
    return mock.result();
}
int sceHttp2AddRequestHeader(int, const char*, const char*, unsigned) {
    CHECK(false);  // A version check never sends credentials or a JSON body.
    return -1;
}
int sceHttp2SendRequest(int id, const void* payload, size_t bytes) {
    CHECK(id == 5 && !payload && !bytes && mock.redirectsOff && mock.timeout);
    if (mock.local) {
        const std::string url = "https://localhost:" + std::string(std::getenv("RB_PORT_TV")) + "/api/heartbeat";
        CHECK(mock.url == url);
        if (mock.url != url) return -1;
        auto http = rb::curl_http(std::string(std::getenv("RB_CERTIFICATES")) + "/tv.pem");
        rb::Reply reply;
        if (http->send({"GET", url, "", ""}, reply) != rb::Net::Ok) return -1;
        mock.status = reply.status;
        mock.body = std::move(reply.body);
    }
    return mock.result();
}
int sceHttp2GetStatusCode(int id, int* result) {
    CHECK(id == 5);
    *result = mock.status;
    return mock.result();
}
int sceHttp2ReadData(int id, void* out, size_t size) {
    CHECK(id == 5);
    if (mock.result()) return -1;
    const size_t n = std::min({size, mock.body.size() - mock.offset, size_t(7)});
    std::memcpy(out, mock.body.data() + mock.offset, n);
    mock.offset += n;
    return static_cast<int>(n);
}
}  // extern "C"

TEST(standalone_keyboard_to_https_heartbeat) {
    mock = {};
    mock.local = true;
    Screens screen(true);
    for (auto key : {Key::Circle, Key::Down, Key::Down, Key::Down, Key::Cross, Key::Cross}) screen.press(key);
    enter_address(screen, "localhost:" + std::string(std::getenv("RB_PORT_TV")));
    screen.press(Key::Options);
    ServerAddress target;
    CHECK(screen.take_check(target));
    screen.checked(heartbeat(target));
    CHECK(screen.check().state == CheckState::Ready && std::string_view(screen.check().version) == "5.5.2");
    CHECK(!mock.depth && mock.offset == mock.body.size());
}

TEST(standalone_read_only_status_and_version) {
    CHECK(response(R"({"SYSTEM":{"VERSION":"v5.5.2+build"}})").state == CheckState::Ready);
    CHECK(mock.url == "https://romm.example.org/api/heartbeat");
    CHECK(response(R"({"SYSTEM":{"VERSION":"5.5.2-beta.1"}})").state == CheckState::TooOld);
    CHECK(response(R"({"SYSTEM":{"VERSION":"5.4"}})").state == CheckState::TooOld);
    CHECK(response("", 301).state == CheckState::Redirect);
    CHECK(response("", 401).status == 401);
    CHECK(response("", 503).state == CheckState::HttpError);
    CHECK(response(std::string(16385, ' ')).state == CheckState::TooLarge);
    for (const char* body : {"", "<html>", "{}", "null", "[]", R"({"SYSTEM":1})", R"({"SYSTEM":{"VERSION":6}})",
                             R"({"SYSTEM":{"VERSION":"5.5.2"}} garbage)", R"({"SYSTEM":{"VERSION":"5.5.2+\u0000"}})",
                             R"({"SYSTEM":{"VERSION":"5.5.2+\n"}})", R"({"SYSTEM":{"VERSION":"oops"}})"})
        CHECK(response(body).state == CheckState::BadReply);
    mock = {};
    CHECK(heartbeat({"user@romm.example.org"}).state == CheckState::BadReply);
    CHECK(!mock.calls);
}

TEST(standalone_releases_handles_after_every_failure) {
    const std::string body = R"({"SYSTEM":{"VERSION":"6.0.0"}})";
    CHECK(response(body).state == CheckState::Ready);
    const int calls = mock.calls;
    for (int at = 1; at <= calls; ++at) {
        const auto result = response(body, 200, at);
        CHECK(result.state == CheckState::Unavailable || result.state == CheckState::Failed);
        CHECK(mock.calls == at);
    }
    CHECK(response(body).state == CheckState::Ready);
}

TEST_MAIN
