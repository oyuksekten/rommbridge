// PC-only substitutes for the PS5 API. No request can leave the loopback fixture.
#pragma once
#include "check.hpp"
#include "ps_server_keys.hpp"
#include "ps5/standalone/session.hpp"
#include "ps5/standalone/heartbeat.hpp"
#include "rb/http.hpp"
#include <algorithm>
#include <cstdlib>
#include <string>

namespace {
using Button = rb::preview::Key;
using rb::tv::Action;
using rb::tv::Result;
using rb::Kind;
std::string host() { return "localhost:" + std::string(std::getenv("RB_PORT_TV")); }
std::string base() { return "https://" + host(); }

struct Fixture {
    std::string url, method, bearer, body, replacement, platform;
    bool json = false, randomFails = false, noRedirects = false, timeout = false;
    int status = 0, next = 0, sends = 0, revoked = 0;
    size_t offset = 0, contentLength = 0;
    void substitute(int code, std::string text = {}) {
        next = code;
        replacement = std::move(text);
    }
} fixture;
}  // namespace

extern "C" {
int sceRandomGetRandomNumber(void* data, size_t size) {
    if (fixture.randomFails) return -1;
    std::memset(data, 17, size);
    return 0;
}
int sceNetInit() { return 0; }
int sceNetPoolCreate(const char*, int, int) { return 1; }
int sceNetPoolDestroy(int) { return 0; }
int sceSslInit(size_t) { return 2; }
int sceSslTerm(int) { return 0; }
int sceHttp2Init(int, int, size_t, int) { return 3; }
int sceHttp2Term(int) { return 0; }
int sceHttp2CreateTemplate(int, const char*, int, int) { return 4; }
int sceHttp2DeleteTemplate(int) { return 0; }
int sceHttp2CreateRequestWithURL(int, const char* method, const char* url, uint64_t bytes) {
    fixture.url = url;
    fixture.method = method;
    fixture.contentLength = bytes;
    fixture.bearer.clear();
    fixture.json = fixture.noRedirects = fixture.timeout = false;
    fixture.offset = 0;
    return 5;
}
int sceHttp2DeleteRequest(int) { return 0; }
int sceHttp2SetAutoRedirect(int, int enabled) { fixture.noRedirects = !enabled; return 0; }
int sceHttp2SetTimeOut(int, unsigned timeout) { fixture.timeout = timeout > 0; return 0; }
int sceHttp2AddRequestHeader(int, const char* name, const char* value, unsigned) {
    if (std::string_view(name) == "Content-Type") fixture.json = std::string_view(value) == "application/json";
    else if (std::string_view(name) == "Authorization") {
        CHECK(std::string_view(value) == "Bearer rmm_made-up");
        fixture.bearer = "rmm_made-up";
    } else CHECK(false);
    return 0;
}
int sceHttp2SendRequest(int, const void* data, size_t size) {
    auto& f = fixture;
    ++f.sends;
    const bool cover = f.url.starts_with(base() + "/assets/romm/resources/roms/44/") && f.url.ends_with("/cover/small.png");
    CHECK((cover || f.url.starts_with(base() + "/api/")) && f.noRedirects && f.timeout);
    if (!cover && !f.url.starts_with(base() + "/api/")) return -1;
    CHECK(f.url.find("rmm_") == f.url.npos && f.url.find("device_code") == f.url.npos);
    CHECK(size == f.contentLength && (size != 0) == f.json);
    const std::string body = data ? std::string(static_cast<const char*>(data), size) : "";
    if (f.url.ends_with("/init")) {
        CHECK(f.method == "POST" && f.bearer.empty() && f.json);
        CHECK(body.find("\"platform\":\"" + f.platform + "\"") != body.npos);
        CHECK(body.find("\"requested_scopes\":[\"platforms.read\",\"roms.read\"]") != body.npos);
#ifdef RB_PS_LIBRARY
        constexpr std::string_view field = "client_device_identifier";
        const auto id = body.find(field);
        CHECK(id != body.npos);
        if (id != body.npos) {
            const auto first = id + field.size() + 3;
            CHECK(body.find_first_not_of("0123456789abcdef", first) == first + 32);
            CHECK(body.at(first + 32) == char(34));
        }
#else
        CHECK(body.find(std::string(32, '1')) != body.npos);
#endif
    } else if (f.url.ends_with("/token")) {
        CHECK(f.method == "POST" && f.bearer.empty() && f.json && body.find("device_code") != body.npos);
    } else if (f.url.ends_with("/heartbeat")) {
        CHECK(f.method == "GET" && f.bearer.empty() && !size);
    } else {
        CHECK(!f.bearer.empty() && !size);
        if (f.method == "DELETE") {
            CHECK(f.url == base() + "/api/client-tokens/41");
            ++f.revoked;
        } else {
            CHECK(f.method == "GET" && f.url.find("/content/") == f.url.npos);
            CHECK(cover || f.url.ends_with("/platforms") || f.url.starts_with(base() + "/api/roms"));
        }
    }
    if (f.next) {
        f.status = f.next;
        f.next = 0;
        f.body = std::move(f.replacement);
        return f.status < 0 ? -1 : 0;
    }
    auto http = rb::curl_http(std::string(std::getenv("RB_CERTIFICATES")) + "/tv.pem");
    rb::Reply reply;
    if (http->send({f.method, f.url, body, f.bearer}, reply) != rb::Net::Ok) return -1;
    f.status = reply.status;
    f.body = std::move(reply.body);
    return 0;
}
int sceHttp2GetStatusCode(int, int* status) { *status = fixture.status; return 0; }
int sceHttp2ReadData(int, void* target, size_t size) {
    const size_t n = std::min({size, fixture.body.size() - fixture.offset, size_t(251)});
    std::memcpy(target, fixture.body.data() + fixture.offset, n);
    fixture.offset += n;
    return static_cast<int>(n);
}
}  // extern "C"

namespace {
struct Trip {
    rb::preview::Screens screens;
    rb::tv::Browser browser;
    rb::tv::Session session;
    const rb::tv::Panel& v = browser.view();
    uint64_t now = 100;

    explicit Trip(bool ps5 = true) : screens(ps5) {
        fixture = {};
        fixture.platform = ps5 ? "ps5" : "ps4";
        CHECK(!browser.start(screens));
        for (auto k : {Button::Circle, Button::Down, Button::Down, Button::Down, Button::Cross, Button::Cross}) screens.press(k);
        enter_address(screens, host());
        screens.press(Button::Options);
        rb::preview::ServerAddress server;
        CHECK(screens.take_check(server));
        CHECK(!browser.start(screens));
        screens.checked(rb::preview::heartbeat(server));
        CHECK(browser.start(screens));
    }
    void step(Action expected) {
        rb::tv::Request job;
        CHECK(browser.take(job, now));
        CHECK(job.action == expected && !browser.take(job, now));
        auto reply = session.perform(job);
        browser.accept(reply, now);
    }
    void press(Button key) { browser.press(key); }
    void pair() {
        step(Action::Start);
        CHECK(v.kind == Kind::Pairing && v.rows.size() == 2);
        CHECK(std::string(v.qr.c_str()) == base() + "/pair/device?user_code=ABCD2345");
        CHECK(!browser.tick(104));
        now = 105;
        CHECK(browser.tick(now));
        step(Action::Poll);
        CHECK(v.kind == Kind::Pairing && !browser.tick(109));
        now = 110;
        CHECK(browser.tick(now));
        step(Action::Poll);
        CHECK(v.qr.empty() && v.rows.empty());
        step(Action::Shelves);
        CHECK(v.kind == Kind::Home);
    }
    void disconnect() {
        press(Button::Circle);
        press(Button::Square);
        step(Action::Disconnect);
        CHECK(!browser.active() && fixture.revoked == 1 && v.qr.empty() && v.cells.empty() && v.who.empty());
    }
};
}  // namespace
