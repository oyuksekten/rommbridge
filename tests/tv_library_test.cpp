#include "check.hpp"
#include "shared/ui/ps/library_controls.hpp"

#include <cstdlib>

namespace {
using namespace rb;
using tv::Library;
const std::string installation = "0123456789abcdef0123456789abcdef";
std::string origin() { return "https://localhost:" + std::string(std::getenv("RB_PORT_TV")); }

// Connect to the local TLS fixture. Optionally substitute one reply, without recording credentials.
struct Server final : Http {
    std::unique_ptr<Http> http = curl_http(std::string(std::getenv("RB_CERTIFICATES")) + "/tv.pem");
    int requests = 0, polls = 0;
    std::string platform, name, nextBody;
    int nextStatus = 0;
    std::string overridePath;
    Net send(const Request& request, Reply& reply) override {
        ++requests;
        CHECK(origin_of(request.url) == origin());
        CHECK(request.url.find("rmm_") == std::string::npos);
        const bool auth = request.url.find("/auth/") != request.url.npos;
        if (auth || request.url.ends_with("/heartbeat")) CHECK(request.bearer.empty());
        else CHECK(request.bearer == "rmm_made-up");
        if (request.url.ends_with("/token")) ++polls;
        if (request.url.ends_with("/init")) {
            CHECK(request.body.find("\"platforms.read\"") != request.body.npos);
            CHECK(request.body.find("\"roms.read\"") != request.body.npos);
            if (!platform.empty()) {
                CHECK(request.body.find("\"" + platform + "\"") != request.body.npos);
                CHECK(request.body.find("RomMBridge on " + name) != request.body.npos);
            }
        }
        if (nextStatus && (overridePath.empty() || request.url.ends_with(overridePath))) {
            reply = {nextStatus, nextBody};
            nextStatus = 0;
            return Net::Ok;
        }
        return http->send(request, reply);
    }
    FetchEnd fetch(const Fetch&, const Sink&) override {
        CHECK(false);
        return FetchEnd::Offline;
    }
};

void paired(Server& server, Library& app) {
    CHECK(app.connect(origin(), installation, 100) == Api::Ok);
    const auto& v = app.view();
    CHECK(v.kind == Kind::Pairing && v.waiting && v.rows.size() == 2);
    CHECK(v.rows.at(1).detail == "ABCD2345");
    CHECK(v.qr == origin() + "/pair/device?user_code=ABCD2345");
    app.tick(104);
    CHECK(!server.polls);
    app.tick(105);
    app.tick(109);
    CHECK(server.polls == 1 && v.kind == Kind::Pairing);
    app.tick(110);
    CHECK(server.polls == 2 && v.kind == Kind::Home && v.qr.empty() && v.rows.empty());
}

TEST(tv_ps5_pair_browse_files_and_disconnect) {
    Server server;
    server.platform = "ps5";
    server.name = "PS5";
    Library app(server, PairDevice::Ps5);
    paired(server, app);
    const auto& v = app.view();
    CHECK(v.tiles.size() == 2 && v.tiles.at(0).name == "PS4 shelf" && v.tiles.at(1).detail == "1 game");
    CHECK(app.connect(origin(), installation, 500) == Api::Busy);
    app.key(Key::Right);
    app.key(Key::Ok);
    CHECK(v.kind == Kind::Library && v.cells.size() == 1 && v.cells.at(0).size == "13 GB");
    app.key(Key::Ok);
    CHECK(v.kind == Kind::Game && v.title == "Amber Coast" && v.rows.size() == 4);
    CHECK(v.rows.at(2).detail == "Missing" && v.rows.at(3).detail == "Other file");
    app.key(Key::Back);
    app.key(Key::Back);
    CHECK(v.kind == Kind::Home && v.cursor == 1);
    app.key(Key::Search);
    CHECK(v.keyboard.has_value());
    app.search("Amber");
    CHECK(v.cells.size() == 2 && v.cells.at(0).console == "PS5" && v.cells.at(1).console == "PS4");
    app.key(Key::Sort);
    CHECK(v.cells.at(0).console == "PS4");
    CHECK(app.disconnect() == Api::Ok);
    CHECK(v.cells.empty() && v.who.empty() && v.qr.empty());
}

TEST(tv_ps4_paging_and_search_are_scoped) {
    Server server;
    server.platform = "ps4";
    server.name = "PS4";
    Library app(server, PairDevice::Ps4);
    paired(server, app);
    const auto& v = app.view();
    CHECK(v.tiles.size() == 1 && v.tiles.at(0).detail == "10 games");
    app.key(Key::Ok);
    CHECK(v.total == 10 && v.first == 0 && v.cells.size() == Library::pageSize);
    app.key(Key::Next);
    CHECK(v.first == 8 && v.cells.size() == 2);
    app.key(Key::Down);
    app.key(Key::Ok);
    CHECK(v.title == "Winter Hill");
    app.key(Key::Back);
    CHECK(v.first == 8 && v.cursor == 1);
    app.key(Key::Previous);
    CHECK(v.first == 0);
    app.search("Amber");
    CHECK(v.cells.size() == 1 && v.cells.at(0).name == "Amber Sky");
    app.search("Quest");
    CHECK(v.cells.empty() && v.cursor == -1 && !v.message.empty());
    app.search("");
    CHECK(v.kind == Kind::Library && v.total == 10);
    CHECK(app.disconnect() == Api::Ok);
}

TEST(tv_controller_search_respects_the_open_console) {
    using Button = preview::Key;
    Server server;
    Library app(server, PairDevice::Ps5);
    paired(server, app);
    tv::Controller pad;
    const auto press = [&](Button button) { pad.press(app, button); };
    const auto& v = app.view();
    press(Button::Cross);
    press(Button::Triangle);
    press(Button::Cross);
    press(Button::Cross);
    press(Button::Square);
    press(Button::Down);
    press(Button::Right);
    press(Button::Right);
    press(Button::Right);
    press(Button::Cross);
    CHECK(std::string(pad.draft()) == "AM");
    press(Button::Options);
    CHECK(!v.keyboard && v.cells.size() == 1 && v.cells.at(0).name == "Amber Sky");
    press(Button::Triangle);
    press(Button::Square);
    press(Button::Circle);
    CHECK(!v.keyboard && v.cells.size() == 1);
    press(Button::Triangle);
    CHECK(std::string(pad.draft()) == "AM");
    press(Button::Circle);
    press(Button::Circle);
    press(Button::Triangle);
    CHECK(!*pad.draft());
    press(Button::Cross);
    press(Button::Options);
    CHECK(v.total > 1 && v.cells.at(1).name == "Amber Coast");
    CHECK(app.disconnect() == Api::Ok);
}

TEST(tv_rejects_insecure_origins_and_untrusted_certificates) {
    Server server;
    Library app(server, PairDevice::Ps5);
    for (const char* address : {"http://localhost", "https://user@example.com", "https://host/path", "https://host?token=x"})
        CHECK(app.connect(address, installation, 0) == Api::BadReply);
    CHECK(!server.requests);
    auto other = curl_http(std::string(std::getenv("RB_CERTIFICATES")) + "/tls_good.pem");
    Library untrusted(*other, PairDevice::Ps5);
    CHECK(untrusted.connect(origin(), installation, 0) == Api::BadCertificate);
    CHECK(untrusted.view().qr.empty());
}

TEST(tv_pairing_slow_down_cancel_and_expiry) {
    Server server;
    Library app(server, PairDevice::Ps5);
    CHECK(app.connect(origin(), installation, 30) == Api::Ok);
    server.nextStatus = 429;
    app.tick(35);
    app.tick(44);
    CHECK(server.polls == 1);
    app.tick(45);
    CHECK(server.polls == 2);
    app.key(Key::Back);
    app.tick(70);
    CHECK(server.polls == 2 && app.view().qr.empty() && app.view().rows.empty());
    CHECK(app.connect(origin(), installation, 90) == Api::Ok);
    app.tick(690);
    CHECK(server.polls == 2 && !app.view().waiting && app.view().qr.empty());
}

TEST(tv_rejection_clears_code) {
    Server server;
    Library app(server, PairDevice::Ps4);
    CHECK(app.connect(origin(), installation, 0) == Api::Ok);
    server.nextStatus = 400;
    server.nextBody = R"({"detail":"access_denied"})";
    app.tick(5);
    CHECK(!app.view().waiting && app.view().qr.empty() && app.view().rows.empty());
}

TEST(tv_home_retries_without_pairing_or_searching_other_consoles) {
    Server server;
    Library app(server, PairDevice::Ps4);
    CHECK(app.connect(origin(), installation, 0) == Api::Ok);
    app.tick(5);
    server.overridePath = "/api/platforms";
    server.nextStatus = 503;
    app.tick(10);
    const auto& v = app.view();
    CHECK(v.kind == Kind::Rows && !v.message.empty() && v.qr.empty());
    server.nextStatus = 200;
    server.nextBody = "[]";
    app.key(Key::Ok);
    CHECK(v.kind == Kind::Home && v.tiles.empty() && !v.message.empty());
    const int calls = server.requests;
    app.key(Key::Search);
    app.search("Quest");
    CHECK(!v.keyboard && server.requests == calls);
    app.key(Key::Ok);
    CHECK(v.tiles.size() == 1 && server.polls == 2 && v.message.empty());
    CHECK(app.disconnect() == Api::Ok);
}

TEST(tv_private_pairing_code_stays_off_the_screen) {
    Server server;
    Library app(server, PairDevice::Ps4);
    server.overridePath = "/api/auth/device/init";
    server.nextStatus = 201;
    server.nextBody = R"({"device_code":"private_device_value","user_code":"ABCD2345",
        "verification_path":"/pair/device","verification_path_complete":"/pair/device?user_code=private_device_value",
        "expires_in":600,"interval":5})";
    CHECK(app.connect(origin(), installation, 0) == Api::BadReply);
    CHECK(app.view().qr.empty() && app.view().rows.empty() && !app.view().waiting);
}

TEST(tv_bad_page_keeps_focus_and_signout_forgets_everything) {
    Server server;
    Library app(server, PairDevice::Ps4);
    paired(server, app);
    app.key(Key::Ok);
    app.key(Key::Down);
    server.nextStatus = 503;
    app.key(Key::Next);
    const auto& v = app.view();
    CHECK(v.first == 0 && v.cursor == 1 && !v.message.empty());
    server.nextStatus = 200;
    server.nextBody = R"({"items":[{"id":55,"name":"Unexpected","platform_slug":"ps5","files":[],
        "fs_name":"x","missing_from_fs":false}],"total":1})";
    app.search("Unexpected");
    CHECK(v.total == 10 && v.cursor == 1 && !v.message.empty());
    server.nextStatus = 401;
    app.key(Key::Ok);
    CHECK(v.cells.empty() && v.rows.empty() && v.tiles.empty() && v.who.empty() && v.qr.empty());
    const int calls = server.requests;
    app.search("Anything");
    app.key(Key::Ok);
    CHECK(server.requests == calls);
}
}  // namespace

TEST_MAIN
