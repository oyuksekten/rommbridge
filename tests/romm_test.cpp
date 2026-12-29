#include "check.hpp"
#include "memory_files.hpp"
#include "rb/romm.hpp"
#include "rb/url.hpp"

#include <json-c/json.h>

#include <cstdlib>
#include <optional>
#include <stdexcept>

using rb::Account;
using rb::Api;
using rb::Net;
using rb::PairState;

namespace {

std::string port(const std::string& server) {
    const char* value = std::getenv(("RB_PORT_" + server).c_str());
    if (!value) throw std::runtime_error("run the tests with tests/run.sh");
    return value;
}
std::string main_origin() { return "http://127.0.0.1:" + port("MAIN"); }
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// Sends to the fake server, with faults in front of the path, and keeps what was asked.
struct FakeServer final : rb::Http {
    std::string faults;
    std::vector<rb::Request> asked;
    std::unique_ptr<rb::Http> http = rb::curl_http("");

    explicit FakeServer(std::string f = "") : faults(std::move(f)) {}
    Net send(const rb::Request& request, rb::Reply& reply) override {
        asked.push_back(request);
        rb::Request changed = request;
        const std::string origin = main_origin();
        if (request.url.starts_with(origin)) changed.url.insert(origin.size(), faults);
        return http->send(changed, reply);
    }
    rb::FetchEnd fetch(const rb::Fetch& request, const rb::Sink& sink) override { return http->fetch(request, sink); }
    const rb::Request& last() const { return asked.at(asked.size() - 1); }
};

// Always gives the same answer, without a network.
struct Canned final : rb::Http {
    Net net = Net::Ok;
    rb::Reply reply;
    std::vector<rb::Request> asked;
    bool throws = false;

    explicit Canned(std::string body, long status = 200) : reply{status, std::move(body)} {}
    explicit Canned(Net n) : net(n) {}
    Net send(const rb::Request& request, rb::Reply& out) override {
        asked.push_back(request);
        if (throws) throw std::bad_alloc();
        out = reply;
        return net;
    }
    rb::FetchEnd fetch(const rb::Fetch&, const rb::Sink&) override { return rb::FetchEnd::Offline; }
};

const std::string installId = "0123456789abcdef0123456789abcdef";
Account unpaired(const std::string& origin = main_origin()) { return {origin, "", "", installId, 0}; }
Account paired(const std::string& origin = main_origin()) { return {origin, "rmm_made-up", "device-7", installId, 41}; }
const std::string publicOrigin = "https://romm.example.com:443";

Api version_of(const std::string& version, std::string& found) {
    Canned http(R"({"SYSTEM":{"VERSION":")" + version + R"("}})");
    return rb::Romm(http, unpaired(publicOrigin)).version(found);
}

std::string with(std::string text, const std::string& from, const std::string& to) {
    const size_t at = text.find(from);
    if (at == text.npos) throw std::runtime_error("not in the text: " + from);
    return text.replace(at, from.size(), to);
}

const std::string initReply = R"({"device_code":"secret-code","user_code":"ABCD2345","verification_path":"/pair/device",
    "verification_path_complete":"/pair/device?user_code=ABCD2345","expires_in":600,"interval":5})";
const std::string tokenReply = R"({"id":41,"access_token":"rmm_made-up","device_id":"device-7",
    "scopes":["platforms.read","roms.read"],"expires_at":null})";
const std::string pageReply = R"({"items":[{"id":7,"name":"Game","fs_name":"game.pkg","platform_slug":"ps3",
    "full_path":"roms/ps3/Game","path_cover_small":"","missing_from_fs":false,"files":[{"id":70,"file_name":"file.pkg",
    "file_path":"roms/ps3/Game","category":"game","file_size_bytes":123,
    "updated_at":"2026-01-02T03:04:05+00:00","sha1_hash":null,"md5_hash":null,"missing_from_fs":false}]}],"total":1})";

Api read_page(const std::string& body, rb::RomPage& page) {
    Canned http(body);
    return rb::Romm(http, paired(publicOrigin)).roms({.platformIds = {1}}, 0, 50, page);
}
bool bad_page(const std::string& from, const std::string& to) {
    rb::RomPage page{{rb::Rom{}}, 5};
    const bool ok = read_page(with(pageReply, from, to), page) == Api::BadReply && page.items.empty() && page.total == 0;
    if (!ok) std::printf("  accepted: %s\n", to.c_str());
    return ok;
}

// The letters for this part of a reply, for a list of 20 games.
std::vector<rb::Letter> letters_for(const std::string& charIndex, rb::Sort sort = rb::Sort::NameUp) {
    rb::RomPage page{{}, 0, {{'X', 1}}};
    Canned http(with(pageReply, "\"total\":1", "\"total\":20" + charIndex));
    CHECK(rb::Romm(http, paired(publicOrigin)).roms({.platformIds = {1}, .sort = sort, .letters = true}, 0, 50, page) == Api::Ok);
    CHECK(page.total == 20 && page.items.size() == 1);
    return page.letters;
}

const rb::Platform ps3{1, "ps3", "PlayStation 3", 3, "ps3"};
const std::string pngMark = "\x89PNG\r\n\x1a\n";

PairState poll(rb::Http& http, Account& account) {
    return rb::Romm(http, unpaired(publicOrigin)).pair_poll({"secret-code", "ABCD2345", "", "", 5, 600}, account);
}
PairState poll(rb::Http&& http) {
    Account account = paired();
    const PairState state = poll(http, account);
    CHECK(account == Account{});
    return state;
}

}  // namespace

TEST(version_from_server) {
    std::string found;
    FakeServer http;
    CHECK(rb::Romm(http, paired()).version(found) == Api::Ok);
    CHECK(found == "5.5.2");
    CHECK(http.asked.at(0).url == main_origin() + "/api/heartbeat");
    CHECK(http.asked.at(0).bearer.empty());
    http.faults = "/version/5.5.1";
    CHECK(rb::Romm(http, unpaired()).version(found) == Api::TooOld);
    CHECK(found == "5.5.1");
}

TEST(versions) {
    std::string found;
    for (const char* text : {"5.5.2", "5.5.3", "5.6.0", "5.10.0", "10.0.0", "v5.5.2", "5.6", "6.0.0-beta.1", "5.5.2+build.7"}) {
        CHECK(version_of(text, found) == Api::Ok);
        CHECK(found == text);
    }
    for (const char* text : {"5.5.1", "5.5", "5.4.9", "4.99.99", "0.0.0", "5.5.2-beta.1", "v5.5.1"}) {
        CHECK(version_of(text, found) == Api::TooOld);
        CHECK(found == text);
    }
    for (const char* text : {"", "development", "5", "5.", "5.5.", "5.5.x", "5.5.2.1", "5.5.2beta", "5.5.2-", "5.-5.2", " 5.5.2",
                             "99999999999.0.0", "-5.5.2"})
        CHECK(version_of(text, found) == Api::BadReply);
    for (const char* body : {"{}", R"({"SYSTEM":null})", R"({"SYSTEM":{"VERSION":5.6}})", R"({"SYSTEM":"5.5.2"})", "[]", "null"}) {
        Canned http(body);
        CHECK(rb::Romm(http, unpaired(publicOrigin)).version(found) == Api::BadReply);
        CHECK(found.empty());
    }
}

TEST(pairing) {
    FakeServer http;
    rb::Romm romm(http, unpaired());
    rb::PairCode code{};
    CHECK(romm.pair_start(code) == Api::Ok);
    CHECK(code.userCode == "ABCD2345" && code.interval == 5 && code.expiresIn == 600 && code.deviceCode.size() == 64);
    CHECK(code.page == main_origin() + "/pair/device");
    CHECK(code.pageWithCode == main_origin() + "/pair/device?user_code=ABCD2345");

    Account account;
    CHECK(romm.pair_poll(code, account) == PairState::Waiting);
    CHECK(account == Account{});
    CHECK(romm.pair_poll(code, account) == PairState::Approved);
    CHECK(account == paired());
    Account again;
    CHECK(romm.pair_poll(code, again) == PairState::Expired);
    CHECK(again == Account{});
    for (const rb::Request& request : http.asked) CHECK(request.bearer.empty() && !has(request.url, code.deviceCode));

    std::vector<rb::Platform> platforms;
    CHECK(rb::Romm(http, account).platforms(platforms) == Api::Ok);
}

TEST(pair_start_request) {
    FakeServer http;
    rb::PairCode code{};
    CHECK(rb::Romm(http, paired()).pair_start(code) == Api::Ok);
    const rb::Request& request = http.asked.at(0);
    CHECK(request.method == "POST" && request.url == main_origin() + "/api/auth/device/init" && request.bearer.empty());
    json_object* body = json_tokener_parse(request.body.c_str());
    const auto text = [&](const char* key) { return std::string(json_object_get_string(json_object_object_get(body, key))); };
    CHECK(text("client") == "rommbridge");
    CHECK(text("platform") == "ps3");
    CHECK(text("client_device_identifier") == installId);
    CHECK(text("client_version") == rb::appVersion);
    CHECK(!text("name").empty());
    json_object* scopes = json_object_object_get(body, "requested_scopes");
    std::vector<std::string> asked;
    for (size_t i = 0; i < json_object_array_length(scopes); ++i)
        asked.push_back(json_object_get_string(json_object_array_get_idx(scopes, i)));
    // Only to read: RomMBridge changes nothing on the server.
    CHECK((asked == std::vector<std::string>{"platforms.read", "roms.read", "collections.read", "firmware.read"}));
    json_object_put(body);
}

TEST(pair_start_bad_replies) {
    const auto start = [](const std::string& from, const std::string& to) {
        Canned http(with(initReply, from, to), 201);
        rb::PairCode code{"old", "old", "old", "old", 1, 1};
        const Api api = rb::Romm(http, unpaired(publicOrigin)).pair_start(code);
        CHECK(api == Api::Ok || (code.deviceCode.empty() && code.page.empty() && code.interval == 0));
        return api;
    };
    CHECK(start("600", "601") == Api::Ok);
    CHECK(start("\"/pair/device\"", "\"//evil.example.com/pair\"") == Api::BadReply);
    CHECK(start("\"/pair/device\"", "\"https://evil.example.com/pair\"") == Api::BadReply);
    CHECK(start("\"/pair/device?user_code=ABCD2345\"", "\"http://romm.example.com/pair\"") == Api::BadReply);
    CHECK(start("secret-code", "") == Api::BadReply);
    CHECK(start("secret-code", "a b") == Api::BadReply);
    CHECK(start("\"ABCD2345\"", "null") == Api::BadReply);
    CHECK(start("600", "0") == Api::BadReply);
    CHECK(start("600", "\"600\"") == Api::BadReply);
    CHECK(start(":5}", ":-5}") == Api::BadReply);
    CHECK(start(":5}", ":5000000000}") == Api::BadReply);
    CHECK(start(",\"interval\":5", "") == Api::BadReply);
}

TEST(poll_answers) {
    const auto detail = [](const std::string& code, const std::string& text) {
        Account account = paired();
        FakeServer http("/detail/" + code + "/" + text);
        const PairState state = rb::Romm(http, unpaired()).pair_poll({"made-up", "", "", "", 5, 600}, account);
        CHECK(account == Account{});
        return state;
    };
    CHECK(detail("400", "authorization_pending") == PairState::Waiting);
    CHECK(detail("400", "slow_down") == PairState::SlowDown);
    CHECK(detail("400", "access_denied") == PairState::Denied);
    CHECK(detail("400", "expired_token") == PairState::Expired);
    CHECK(detail("429", "Too-many-attempts") == PairState::SlowDown);
}

TEST(poll_survives_trouble) {
    CHECK(poll(Canned("<html>Bad Gateway</html>", 502)) == PairState::Offline);
    CHECK(poll(Canned(R"({"detail":"access_denied"})", 503)) == PairState::Offline);
    CHECK(poll(Canned("<html>Sign in</html>")) == PairState::Offline);
    CHECK(poll(Canned("<html>Bad Request</html>", 400)) == PairState::Offline);
    CHECK(poll(Canned(R"({"detail":["expired_token"]})", 400)) == PairState::Offline);
    CHECK(poll(Canned(R"({"detail":"other"})", 400)) == PairState::Offline);
    for (const Net net : {Net::Offline, Net::BadCertificate, Net::Stopped, Net::TooLarge, Net::Redirected})
        CHECK(poll(Canned(net)) == PairState::Offline);
}

TEST(approval_replies) {
    Account account;
    Canned good(with(tokenReply, "{", R"({"origin":"https://evil.example.com:443",)"));
    CHECK(poll(good, account) == PairState::Approved);
    CHECK(account == paired(publicOrigin));
    CHECK(has(good.asked.at(0).body, "\"secret-code\""));

    CHECK(poll(Canned(with(tokenReply, "41", "0"))) == PairState::Offline);
    CHECK(poll(Canned(with(tokenReply, "41", "2147483648"))) == PairState::Offline);
    CHECK(poll(Canned(with(tokenReply, "rmm_made-up", R"(rmm_\r\nX: 1)"))) == PairState::Offline);
    CHECK(poll(Canned(with(tokenReply, "rmm_made-up", ""))) == PairState::Offline);
    CHECK(poll(Canned(with(tokenReply, "\"device-7\"", "null"))) == PairState::Offline);

    Canned lines(with(tokenReply, "device-7", R"(device\n7)"));
    MemoryFiles files;
    CHECK(poll(lines, account) == PairState::Approved);
    CHECK(rb::save_account(files, account) && rb::load_account(files) == account);
}

TEST(platforms) {
    FakeServer http;
    std::vector<rb::Platform> platforms;
    CHECK(rb::Romm(http, paired()).platforms(platforms) == Api::Ok);
    CHECK(platforms.size() == 2);
    CHECK(platforms.at(0).id == 1 && platforms[0].slug == "ps3");
    CHECK(platforms.at(0).name == "PlayStation 3" && platforms[0].romCount == 3);
    CHECK(platforms.at(0).folder == "ps3");
    CHECK(platforms.at(1).name == "Süper" && platforms[1].slug == "snes" && platforms[1].folder == "super nes");
    CHECK(http.asked.at(0).url == main_origin() + "/api/platforms" && http.asked[0].bearer == "rmm_made-up");
}

TEST(platforms_bad_replies) {
    const auto read = [](const std::string& body) {
        Canned http(body);
        std::vector<rb::Platform> platforms(3);
        const Api api = rb::Romm(http, paired(publicOrigin)).platforms(platforms);
        CHECK(api == Api::Ok || platforms.empty());
        return api;
    };
    CHECK(read("[]") == Api::Ok);
    CHECK(read(R"([{"id":1,"slug":"ps3","name":"PS3","rom_count":0}])") == Api::Ok);
    CHECK(read(R"([{"id":1,"slug":"ps3","name":"PS3","rom_count":0},{}])") == Api::BadReply);
    CHECK(read(R"([{"id":1,"slug":"ps3","name":"PS3","rom_count":-1}])") == Api::BadReply);
    CHECK(read(R"([{"id":0,"slug":"ps3","name":"PS3","rom_count":1}])") == Api::BadReply);
    CHECK(read(R"([{"id":1,"slug":null,"name":"PS3","rom_count":1}])") == Api::BadReply);
    CHECK(read("[null]") == Api::BadReply);
    CHECK(read("{}") == Api::BadReply);
}

TEST(rom_page) {
    FakeServer http;
    rb::RomPage page{};
    CHECK(rb::Romm(http, paired()).roms({.platformIds = {1}}, 0, 50, page) == Api::Ok);
    CHECK(page.total == 3 && page.items.size() == 3);
    const rb::Request& request = http.asked.at(0);
    CHECK(request.method == "GET" && request.url.starts_with(main_origin() + "/api/roms?"));
    for (const char* part : {"platform_ids=1", "with_files=true", "with_char_index=false", "with_rom_id_index=false",
                             "with_provider_metadata=false", "order_by=name", "order_dir=asc", "offset=0", "limit=50"})
        CHECK(has(request.url + "&", part + std::string("&")));
    CHECK(!has(request.url, "search_term"));

    const rb::Rom& unnamed = page.items.at(0);
    CHECK(unnamed.id == 13 && unnamed.name == "unmatched" && unnamed.cover.empty());
    CHECK(unnamed.files.at(0).missing);  // RomM marks only the game when all of it is gone

    const rb::Rom& big = page.items.at(1);
    CHECK(big.id == 11 && big.name == "Example Quest" && big.platformSlug == "ps3" && !big.cover.empty());
    const rb::RomFile& file = big.files.at(0);
    CHECK(file.id == 101 && file.name == "Örnek oyun #1 ş.pkg" && file.size == 5'000'000'000);
    CHECK(file.updatedAt == "2026-01-02T03:04:05+00:00" && file.sha1.empty() && file.md5.empty() && !file.missing);

    const std::vector<rb::RomFile>& files = page.items.at(2).files;
    CHECK(files.size() == 6);
    CHECK(files.at(0).sha1 == "abababababababababababababababababababab");
    CHECK(files.at(0).md5 == "cdcdcdcdcdcdcdcdcdcdcdcdcdcdcdcd");
    CHECK(files.at(1).name == "extra.pkg" && files[1].sha1.empty() && files[1].md5.empty() && !files[1].missing);
    CHECK(files.at(2).missing);
}

TEST(letters) {
    using Letters = std::vector<rb::Letter>;
    FakeServer http;
    rb::Romm romm(http, paired());
    rb::RomPage page{};
    CHECK(romm.roms({.platformIds = {1}, .letters = true}, 0, 1, page) == Api::Ok);
    CHECK(has(http.last().url, "&with_char_index=true&") && !has(http.last().url, "with_char_index=false"));
    CHECK(page.items.size() == 1 && page.letters == Letters{{'E', 1}, {'F', 2}});
    CHECK(romm.roms({.platformIds = {1}}, 0, 1, page) == Api::Ok);
    CHECK(has(http.last().url, "&with_char_index=false&") && page.letters.empty());

    CHECK(letters_for(R"(,"char_index":{"0":0,"a":2,"b":9})") == Letters{{'#', 0}, {'A', 2}, {'B', 9}});
    CHECK(letters_for(R"(,"char_index":{"a":0,"é":5,"z":9,"日":12})") == Letters{{'A', 0}, {'Z', 9}});
    CHECK(letters_for(R"(,"char_index":{"日":0})") == Letters{{'#', 0}});
    CHECK(letters_for(R"(,"char_index":{"!":0,"0":3,"b":7})") == Letters{{'#', 0}, {'B', 7}});
    CHECK(letters_for(R"(,"char_index":{"b":7,"0":3,"!":0})") == Letters{{'#', 0}, {'B', 7}});
    CHECK(letters_for(R"(,"char_index":{"a":19})") == Letters{{'A', 19}});
    for (const char* none : {"", R"(,"char_index":null)", R"(,"char_index":[])", R"(,"char_index":{})", R"(,"char_index":{"a":-1})",
                             R"(,"char_index":{"a":20})", R"(,"char_index":{"a":"x"})", R"(,"char_index":{"a":0,"b":20})"})
        CHECK(letters_for(none).empty());
}

TEST(letters_from_z) {
    using Letters = std::vector<rb::Letter>;
    FakeServer http;
    rb::RomPage page{};
    CHECK(rb::Romm(http, paired()).roms({.platformIds = {1}, .sort = rb::Sort::NameDown, .letters = true}, 0, 50, page) == Api::Ok);
    CHECK(page.letters == Letters{{'F', 0}, {'E', 1}});

    const auto from_z = [](const std::string& charIndex) { return letters_for(charIndex, rb::Sort::NameDown); };
    CHECK(from_z(R"(,"char_index":{"z":0,"b":3,"a":5,"1":9})") == Letters{{'Z', 0}, {'B', 3}, {'A', 5}, {'#', 9}});
    CHECK(from_z(R"(,"char_index":{"a":5,"1":9,"!":12})") == Letters{{'A', 5}, {'#', 9}});
    CHECK(from_z(R"(,"char_index":{"1":0})") == Letters{{'#', 0}});
    // What comes after Z from A belongs to Z here too, and "é" to the letter before it.
    CHECK(from_z(R"(,"char_index":{"日":0,"z":3,"a":5})") == Letters{{'Z', 0}, {'A', 5}});
    CHECK(from_z(R"(,"char_index":{"f":0,"é":4,"b":6})") == Letters{{'F', 0}, {'B', 6}});
    CHECK(letters_for(R"(,"char_index":{"1":0,"a":4})") == Letters{{'#', 0}, {'A', 4}});
}

TEST(sorts) {
    FakeServer http;
    rb::Romm romm(http, paired());
    const struct {
        rb::Sort sort;
        std::string by, direction;
        std::vector<int> ids;
    } sorts[] = {{rb::Sort::NameUp, "name", "asc", {13, 11, 12, 21}},
                 {rb::Sort::NameDown, "name", "desc", {21, 12, 11, 13}},
                 {rb::Sort::Added, "created_at", "desc", {13, 21, 11, 12}},
                 {rb::Sort::Largest, "fs_size_bytes", "desc", {11, 12, 21, 13}},
                 {rb::Sort::Released, "first_release_date", "desc", {12, 21, 11, 13}},
                 {rb::Sort::Rated, "average_rating", "desc", {21, 11, 12, 13}}};
    for (const auto& [sort, by, direction, ids] : sorts) {
        rb::RomPage page{};
        CHECK(romm.roms({.sort = sort, .letters = true}, 0, 50, page) == Api::Ok);
        CHECK(has(http.last().url, "&order_by=" + by + "&order_dir=" + direction + "&"));
        std::vector<int> found;
        for (const rb::Rom& rom : page.items) found.push_back(rom.id);
        CHECK(found == ids);
        CHECK(page.letters.empty() == (by != "name"));
    }
}

// ---- For a copy of the lists

TEST(whole_orders) {
    FakeServer http;
    rb::Romm romm(http, paired());
    std::optional<rb::RomOrder> order;
    CHECK(romm.order(1, rb::Sort::NameUp, order) == Api::Ok && order);
    CHECK(order->ids == std::vector{13, 11, 12} && order->letters == std::vector<rb::Letter>{{'E', 1}, {'F', 2}});
    CHECK(has(http.last().url, "with_files=false&") && has(http.last().url, "&limit=1&") && http.last().url.ends_with("&platform_ids=1"));
    CHECK(romm.order(1, rb::Sort::NameDown, order) == Api::Ok && order->ids == std::vector{12, 11, 13} && order->letters.at(0).name == 'F');
    CHECK(romm.order(1, rb::Sort::Largest, order) == Api::Ok && order->ids == std::vector{11, 12, 13} && order->letters.empty());
    CHECK(romm.order(7, rb::Sort::Rated, order) == Api::Ok && order && order->ids.empty());  // no games
}

namespace {
Api read_order(const std::string& body, std::optional<rb::RomOrder>& order) {
    order = rb::RomOrder{{1}};
    Canned http(body);
    return rb::Romm(http, paired(publicOrigin)).order(1, rb::Sort::NameUp, order);
}
}  // namespace

TEST(an_order_is_found_by_its_name) {
    std::optional<rb::RomOrder> order;
    for (const char* body : {R"({"rom_id_index":[3,1,2],"total":3,"items":[]})", R"({"total":3,"items":[],"rom_id_index":[3,1,2]})",
                             " {\n\"total\" : 3 , \"rom_id_index\" :\t[ 3 ,\r\n1,2 ] }\n",
                             // The same name further down, in a text, as a value and behind an escaped quote.
                             R"({"items":[{"rom_id_index":[9]}],"a":"rom_id_index","b":"\"rom_id_index\":[8]","rom_id_index":[3,1,2],"total":3})",
                             R"({"x":{"rom_id_index":[9]},"é\\":"\\\"","rom_id_index":[3,1,2],"total":3})"}) {
        CHECK(read_order(body, order) == Api::Ok && order && order->ids == std::vector{3, 1, 2});
    }
    CHECK(read_order(R"({"rom_id_index":[2147483647],"total":1})", order) == Api::Ok && order->ids.at(0) == 2147483647);
    CHECK(read_order(R"({"rom_id_index":[],"total":0,"items":[]})", order) == Api::Ok && order && order->ids.empty());
}

// A RomM that doesn't have it says nothing wrong.
TEST(no_order) {
    std::optional<rb::RomOrder> order;
    for (const char* body : {R"({"total":3,"items":[]})", R"({"total":3,"rom_id_index":[]})", R"({"total":3,"rom_id_index":null,"a":[1,2,3]})",
                             R"({"total":3,"x":{"rom_id_index":[1,2,3]}})", R"({"total":3,"rom_id_index":{"a":[1,2,3]}})"})
        CHECK(read_order(body, order) == Api::Ok && !order);
}

TEST(an_order_that_is_not_whole) {
    std::optional<rb::RomOrder> order;
    const std::string good = R"({"items":[{"id":1}],"total":4,"rom_id_index":[14,2,30,401],"char_index":{"a":0},"limit":1})";
    CHECK(read_order(good, order) == Api::Ok && order && order->ids.size() == 4);
    for (size_t size = 0; size < good.size(); ++size) CHECK(read_order(good.substr(0, size), order) == Api::BadReply && !order);
    for (const char* list : {"[14,2,30]", "[14,2,30,401,5]", "[14,2,30,14]", "[14,2,30,-1]", "[14,2,30,0]", "[14,2,30,04]", "[14,2,30,4.0]", "[14,2,30,4e1]",
                             "[14,2,30,2147483648]", "[14,2,30,99999999999999999999]", "[14,2,30,\"4\"]", "[14,2,30,]", "[,14,2,30]", "[14,2,,30]", "[14 2,30,4]",
                             "[14,2,30,null]", "[14,2,30,[4]]", "[14,2,30,+4]", "[14,2;30,4]"}) {
        const bool refused = read_order(with(good, "[14,2,30,401]", list), order) == Api::BadReply && !order;
        if (!refused) std::printf("  accepted: %s\n", list);
        CHECK(refused);
    }
    // One changed byte: never another order than the server's, and never the same with another number of games.
    for (size_t at = good.find("[14"); at < good.find("],\"char"); ++at)
        for (const char c : {'x', ']', '[', '"', '}', ' ', ',', '\0'}) {
            std::string bad = good;
            bad[at] = c;
            if (bad != good) CHECK(read_order(bad, order) != Api::Ok || !order || order->ids.size() == 4);
        }
    for (const char* page : {"<html>Sign in</html>", "", "[]", "null", "{}"}) CHECK(read_order(page, order) == Api::BadReply && !order);
}

TEST(answers_without_an_order) {
    std::optional<rb::RomOrder> order = rb::RomOrder{{1}};
    for (const auto& [status, api] : {std::pair(401L, Api::SignedOut), std::pair(503L, Api::Busy), std::pair(404L, Api::BadReply)}) {
        Canned http(R"({"rom_id_index":[],"total":0})", status);
        CHECK(rb::Romm(http, paired(publicOrigin)).order(1, rb::Sort::NameUp, order) == api && !order);
    }
    Canned none(Net::Offline);
    CHECK(rb::Romm(none, paired(publicOrigin)).order(1, rb::Sort::NameUp, order) == Api::Offline && !order);
}

TEST(what_has_changed) {
    FakeServer http;
    rb::Romm romm(http, paired());
    std::string newest;
    CHECK(romm.newest_change(1, newest) == Api::Ok && newest == "2026-02-01T00:00:00.250000+00:00");
    CHECK(has(http.last().url, "with_files=false&"));
    CHECK(romm.newest_change(7, newest) == Api::Ok && newest.empty());
    rb::RomPage page{};
    // From the same second on.
    CHECK(romm.changed(1, "2026-02-01T00:00:00.250000+00:00", 0, 25, page) == Api::Ok && page.total == 1);
    CHECK(page.items.at(0).id == 12 && page.items.at(0).files.size() == 6 && page.items.at(0).updatedAt == "2026-02-01T00:00:00.250000+00:00");
    CHECK(has(http.last().url, "&updated_after=2026-01-31T23%3A59%3A59%2B00%3A00"));
    CHECK(romm.changed(1, "2026-01-02T03:04:05+00:00", 0, 25, page) == Api::Ok && page.total == 3 && page.items.at(2).id == 12);
    CHECK(romm.changed(1, "2026-01-02T03:04:05+00:00", 2, 25, page) == Api::Ok && page.total == 3 && page.items.size() == 1);
    CHECK(romm.changed(1, "2026-02-01T00:00:02+00:00", 0, 25, page) == Api::Ok && page.total == 0);
    // All of them, and only their ids.
    CHECK(romm.changed(1, "", 0, 25, page) == Api::Ok && page.total == 3 && page.items.at(2).id == 12 && !has(http.last().url, "updated_after"));
    std::vector<int> ids;
    CHECK(romm.changed_ids(1, "", ids) == Api::Ok && ids.size() == 3 && ids.at(2) == 12);
    CHECK(has(http.last().url, "with_rom_id_index=true") && has(http.last().url, "&order_by=updated_at&order_dir=asc&"));
    CHECK(romm.changed_ids(1, "2026-02-01T00:00:00.250000+00:00", ids) == Api::Ok && ids == std::vector{12});
    CHECK(romm.changed_ids(7, "", ids) == Api::Ok && ids.empty() && romm.changed_ids(1, "yesterday", ids) == Api::BadReply);
    Canned without(R"({"items":[],"total":3})");
    CHECK(rb::Romm(without, paired(publicOrigin)).changed_ids(1, "", ids) == Api::BadReply);
}

TEST(a_second_earlier) {
    const auto asked = [](const std::string& since) {
        Canned http(R"({"items":[],"total":0})");
        rb::RomPage page{};
        if (rb::Romm(http, paired(publicOrigin)).changed(1, since, 0, 25, page) != Api::Ok) return std::string(http.asked.empty() ? "refused" : "asked");
        const std::string& url = http.asked.at(0).url;
        return url.substr(url.find("after=") + 6);
    };
    CHECK(asked("2026-01-02T03:04:05Z") == "2026-01-02T03%3A04%3A04Z" && asked("2026-01-02 03:04:05") == "2026-01-02T03%3A04%3A04");
    CHECK(asked("2026-01-02T03:04:00.999-05:30") == "2026-01-02T03%3A03%3A59-05%3A30");
    CHECK(asked("2026-01-02T03:00:00Z") == "2026-01-02T02%3A59%3A59Z" && asked("2026-01-02T00:00:00Z") == "2026-01-01T23%3A59%3A59Z");
    CHECK(asked("2026-01-01T00:00:00Z") == "2025-12-31T23%3A59%3A59Z" && asked("2026-05-01T00:00:00Z") == "2026-04-30T23%3A59%3A59Z");
    CHECK(asked("2026-03-01T00:00:00Z") == "2026-02-28T23%3A59%3A59Z" && asked("2028-03-01T00:00:00Z") == "2028-02-29T23%3A59%3A59Z");
    for (const char* bad : {"yesterday", "2026-01-02", "2026-01-02T03:04", "2026-01-02T03:04:05&limit=9", "2026-01-02T0a:04:05Z"}) CHECK(asked(bad) == "refused");
}

TEST(games_by_their_ids) {
    FakeServer http;
    rb::Romm romm(http, paired());
    std::vector<rb::Rom> roms;
    CHECK(romm.games({12, 99, 11}, roms) == Api::Ok && roms.size() == 2 && roms.at(0).id == 12 && roms.at(0).files.size() == 6 && roms.at(1).id == 11);
    CHECK(has(http.last().url, "&limit=3&rom_ids=12&rom_ids=99&rom_ids=11"));
    CHECK(romm.games({99}, roms) == Api::Ok && roms.empty());
    const size_t asked = http.asked.size();
    CHECK(romm.games({}, roms) == Api::Ok && http.asked.size() == asked);
    Canned others(pageReply);
    CHECK(rb::Romm(others, paired(publicOrigin)).games({8}, roms) == Api::BadReply && roms.empty());
    CHECK(rb::Romm(others, paired(publicOrigin)).games({8, 7}, roms) == Api::Ok && roms.size() == 1);
}

TEST(letters_that_nobody_asked_for) {
    rb::RomPage page{};
    CHECK(read_page(with(pageReply, "\"total\":1", R"("total":1,"char_index":{"a":0})"), page) == Api::Ok);
    CHECK(page.letters.empty());
}

TEST(all_consoles) {
    FakeServer http;
    rb::RomPage page{};
    CHECK(rb::Romm(http, paired()).roms({.search = "game"}, 0, 50, page) == Api::Ok);
    CHECK(http.last().url.starts_with(main_origin() + "/api/roms?with_files=true&") && !has(http.last().url, "platform_ids"));
    CHECK(page.total == 2 && page.items.size() == 2);
    CHECK(page.items.at(0).console == "PlayStation 3" && page.items.at(1).console == "Süper");
    CHECK(read_page(pageReply, page) == Api::Ok && page.items.at(0).console.empty());
}

TEST(several_consoles) {
    FakeServer http;
    rb::RomPage page{};
    rb::Romm romm(http, paired());
    CHECK(romm.roms({.platformIds = {2, 1}, .search = "game"}, 0, 50, page) == Api::Ok);
    CHECK(has(http.last().url + "&", "&platform_ids=2&platform_ids=1&") && page.total == 2);
    CHECK(romm.roms({.platformIds = {2, 7}, .search = "game"}, 0, 50, page) == Api::Ok && page.total == 1 && page.items.at(0).console == "Süper");
    // More than any server has, through curl and a real server.
    std::vector<int> many;
    for (int id = 1000; id < 1200; ++id) many.push_back(id);
    many.push_back(1);
    CHECK(romm.roms({.platformIds = many, .search = "game"}, 0, 50, page) == Api::Ok && page.total == 1 && page.items.at(0).platformSlug == "ps3");
    CHECK(http.last().url.size() < 4096);
}

TEST(folder_and_category_of_each_file) {
    FakeServer http;
    rb::RomPage page{};
    CHECK(rb::Romm(http, paired()).roms({.platformIds = {1}}, 0, 50, page) == Api::Ok);
    const auto is = [](const rb::RomFile& file, const std::string& name, const std::string& folder, const std::string& category) {
        return file.name == name && file.folder == folder && file.category == category;
    };
    CHECK(is(page.items.at(1).files.at(0), "Örnek oyun #1 ş.pkg", "", "game"));
    const std::vector<rb::RomFile>& files = page.items.at(2).files;
    CHECK(is(files.at(0), "base.pkg", "", "game"));
    CHECK(is(files.at(1), "extra.pkg", "dlc", "dlc"));
    CHECK(is(files.at(3), "guide.pdf", "manual", "manual"));
    CHECK(is(files.at(4), "track.bin", "discs/1", "game"));
    CHECK(is(files.at(5), "track.bin", "discs/2", "game"));
}

TEST(only_certain_files_are_top_level) {
    const auto folder = [](const std::string& game, const std::string& filePath) {
        rb::RomPage page{};
        const std::string body = with(with(pageReply, R"("full_path":"roms/ps3/Game")", game),
                                      R"("file_path":"roms/ps3/Game")", filePath);
        CHECK(read_page(body, page) == Api::Ok);
        return page.items.empty() ? "no page" : page.items[0].files.at(0).folder;
    };
    const std::string game = R"("full_path":"roms/ps3/Game")";
    CHECK(folder(game, R"("file_path":"roms/ps3/Game")") == "");
    CHECK(folder(R"("full_path":"roms/ps3/file.pkg")", R"("file_path":"roms/ps3")") == "");
    CHECK(folder(game, R"("file_path":"roms/ps3/Game/a\nb")") == "a b");
    CHECK(folder(game, R"("file_path":"roms/ps3/Game/../x")") == "../x");

    CHECK(folder(game, R"("file_path":"roms/ps3/Game 2/dlc")") == "roms/ps3/Game 2/dlc");
    CHECK(folder(game, R"("file_path":"roms/ps3")") == "roms/ps3");
    CHECK(folder(game, R"("file_path":"roms/ps3/Game/")") == "roms/ps3/Game/");
    CHECK(folder(R"("full_path":"roms/ps3/a b")", R"("file_path":"roms/ps3/a\nb")") == "roms/ps3/a b");
    CHECK(folder(R"("full_path":"")", R"("file_path":"/dlc")") == "/dlc");
    CHECK(folder(R"("full_path":"")", R"("file_path":"")") == "?");
    CHECK(folder(R"("full_path":null)", R"("file_path":null)") == "?");
    CHECK(folder(R"("other":1)", R"("other":1)") == "?");
}

TEST(category_can_be_missing) {
    rb::RomPage page{};
    for (const char* category : {R"("category":null)", R"("category":7)", R"("other":1)"}) {
        CHECK(read_page(with(pageReply, R"("category":"game")", category), page) == Api::Ok);
        CHECK(page.items.at(0).files.at(0).category.empty());
    }
}

TEST(one_rom) {
    FakeServer http;
    rb::Romm romm(http, paired());
    rb::Rom rom;
    CHECK(romm.rom(12, rom) == Api::Ok);
    CHECK(http.last().url == main_origin() + "/api/roms/12" && http.last().bearer == "rmm_made-up");
    CHECK(rom.id == 12 && rom.name == "Folder Game" && rom.files.size() == 6);
    CHECK(romm.rom(99, rom) == Api::BadReply);
    CHECK(rom.id == 0 && rom.files.empty());
    bool gone = false;
    CHECK(romm.rom(99, rom, &gone) == Api::BadReply && gone);
    CHECK(romm.rom(12, rom, &gone) == Api::Ok && !gone);
    Canned other(pageReply);
    gone = true;
    CHECK(rb::Romm(other, paired(publicOrigin)).rom(7, rom, &gone) == Api::BadReply && !gone);  // not a game
}

TEST(rom_paging_and_search) {
    FakeServer http;
    rb::RomPage page{};
    rb::Romm romm(http, paired());
    CHECK(romm.roms({.platformIds = {1}}, 1, 1, page) == Api::Ok);
    CHECK(page.total == 3 && page.items.size() == 1 && page.items.at(0).id == 11);
    CHECK(romm.roms({.platformIds = {1}}, 3, 50, page) == Api::Ok);
    CHECK(page.total == 3 && page.items.empty());
    CHECK(romm.roms({.platformIds = {2}}, 0, 50, page) == Api::Ok);
    CHECK(page.total == 1 && page.items.at(0).platformSlug == "snes");
    CHECK(romm.roms({.platformIds = {1}, .search = "folder game"}, 0, 50, page) == Api::Ok);
    CHECK(page.total == 1 && page.items.at(0).id == 12);
    CHECK(romm.roms({.platformIds = {1}, .search = "a&limit=1#ş"}, 0, 50, page) == Api::Ok);
    CHECK(page.total == 0);
    CHECK(has(http.last().url, "search_term=a%26limit%3D1%23%C5%9F"));
}

TEST(filtered_games) {
    FakeServer http;
    rb::Romm romm(http, paired());
    const auto ids = [&](const rb::RomFilter& filter, const std::string& search = "") {
        const rb::RomQuery query{.platformIds = {1}, .search = search, .filter = filter};
        rb::RomPage page{};
        CHECK(romm.roms(query, 0, 50, page) == Api::Ok && page.total == static_cast<int>(page.items.size()));
        std::vector<int> found;
        for (const rb::Rom& rom : page.items) found.push_back(rom.id);
        std::optional<rb::RomOrder> order;
        CHECK(romm.order(query, order) == Api::Ok && order && order->ids == found);
        return found;
    };
    CHECK((ids({}) == std::vector{13, 11, 12}) && !has(http.last().url, "genres") && !has(http.last().url, "favorite"));
    CHECK((ids({.genre = "Puzzle"}) == std::vector{11, 12}));
    CHECK(ids({.genre = "Role-playing (RPG)"}) == std::vector{11} && has(http.last().url, "&genres=Role-playing%20%28RPG%29"));
    CHECK(ids({.players = "1-2"}) == std::vector{11} && has(http.last().url, "&player_counts=1-2"));
    CHECK(ids({.region = "Türkiye"}) == std::vector{11} && has(http.last().url, "&regions=T%C3%BCrkiye"));
    CHECK(ids({.favourites = true}) == std::vector{12} && has(http.last().url, "&favorite=true"));
    CHECK(ids({.genre = "Puzzle", .players = "1", .region = "Japan", .favourites = true}) == std::vector{12});
    CHECK(ids({.genre = "Puzzle"}, "folder") == std::vector{12} && ids({.genre = "Racing"}).empty());
    CHECK(ids({.genre = "a&b=c"}).empty() && has(http.last().url, "&genres=a%26b%3Dc"));
    // The letters are those of these games.
    std::optional<rb::RomOrder> order;
    CHECK(romm.order({.platformIds = {1}, .sort = rb::Sort::NameUp, .filter = {.genre = "Puzzle"}}, order) == Api::Ok);
    CHECK((order->letters == std::vector<rb::Letter>{{'E', 0}, {'F', 1}}));
    CHECK(!rb::RomFilter().any() && rb::RomFilter{.players = "1"}.any() && rb::RomFilter{.favourites = true}.any());
}

TEST(collections) {
    const auto read = [](const std::string& body, std::vector<rb::Collection>& found, long status = 200) {
        Canned http(body, status);
        return rb::Romm(http, paired(publicOrigin)).collections(found);
    };
    std::vector<rb::Collection> found;
    // The same answer for both kinds.
    CHECK(read(R"([{"id":4,"name":"Racing","rom_count":2,"is_favorite":true,"rom_ids":[1,2]}])", found) == Api::Ok);
    CHECK(found.size() == 2 && found.at(0).name == "Racing" && found[0].games == 2 && found[0].favourites);
    CHECK((found.at(0).id == rb::CollectionId{4, false}) && (found.at(1).id == rb::CollectionId{4, true}));
    // RomM can have made the favourites without a name. The others are there all the same.
    CHECK(read(R"([{"id":3,"name":"","rom_count":0,"is_favorite":true},{"id":1,"name":"","rom_count":1},{"id":5,"name":"Racing","rom_count":4}])", found) == Api::Ok);
    CHECK(found.size() == 6 && found.at(0).name == "RomM favourites" && found[0].favourites && found.at(1).name == "Unnamed" && found.at(2).name == "Racing");
    for (const char* bad : {"{}", "[{}]", R"([{"id":0,"name":"A","rom_count":1}])", R"([{"id":1,"rom_count":1}])", R"([{"id":1,"name":null,"rom_count":1}])"})
        CHECK(read(bad, found) == Api::BadReply && found.empty());
    CHECK(read("{}", found, 403) == Api::SignedOut);
}

TEST(bios_files_of_the_server) {
    const auto read = [](const std::string& body, std::vector<rb::Firmware>& found, long status = 200) {
        Canned http(body, status);
        return rb::Romm(http, paired(publicOrigin)).firmware(found);
    };
    std::vector<rb::Firmware> found;
    CHECK(read(R"([{"id":7,"platform_id":2,"file_name":"a.bin","file_size_bytes":3,"sha1_hash":"","md5_hash":"","missing_from_fs":true}])", found) == Api::Ok);
    CHECK(found.size() == 1 && found.at(0).id == 7 && found[0].platform == 2 && found[0].name == "a.bin" && found[0].size == 3 && found[0].missing);
    CHECK(read("[{}]", found) == Api::BadReply && found.empty() && read("{}", found, 403) == Api::SignedOut);
}

TEST(values_to_filter_by) {
    FakeServer http;
    rb::RomValues values;
    CHECK(rb::Romm(http, paired()).values(1, values) == Api::Ok);
    CHECK((values.genres == std::vector<std::string>{"Puzzle", "Role-playing (RPG)"} && values.players == std::vector<std::string>{"1", "1-2"}));
    CHECK((values.regions == std::vector<std::string>{"Europe", "Japan", "Türkiye"}) && http.last().url.ends_with("/api/roms/filter-values?platform_ids=1"));
    const auto read = [&](const std::string& body, long status = 200) {
        values = {{"old"}, {}, {}};
        Canned canned(body, status);
        return rb::Romm(canned, paired(publicOrigin)).values(1, values);
    };
    // One that would be asked for with another text finds nothing, so it isn't offered. Nor is one twice.
    CHECK(read(R"({"genres":["A","a\nb","",null,7,"A","B"],"regions":null})") == Api::Ok);
    CHECK((values.genres == std::vector<std::string>{"A", "B"}) && values.players.empty() && values.regions.empty());
    CHECK(read("{}") == Api::Ok && values == rb::RomValues());
    for (const char* bad : {"", "[]", "<html>", "null"}) CHECK(read(bad) == Api::BadReply && values == rb::RomValues());
    CHECK(read("{}", 404) == Api::BadReply && read("{}", 503) == Api::Busy && read("{}", 422) == Api::BadReply);
}

TEST(rom_values) {
    rb::RomPage page{};
    CHECK(read_page(pageReply, page) == Api::Ok);
    CHECK(read_page(with(pageReply, "123", "9223372036854775807"), page) == Api::Ok);
    CHECK(page.items.at(0).files.at(0).size == 9223372036854775807ull);
    CHECK(read_page(with(pageReply, "123", "0"), page) == Api::Ok);
    CHECK(read_page(with(pageReply, "\"path_cover_small\":\"\"", "\"path_cover_small\":null"), page) == Api::Ok);
    CHECK(read_page(with(pageReply, "\"path_cover_small\":\"\",", ""), page) == Api::Ok);
    CHECK(read_page(pageReply + "\n", page) == Api::Ok);

    for (const char* size : {"-1", "9223372036854775808", "99999999999999999999999", "-99999999999999999999999", "1.5", "1e3",
                             "\"123\"", "null", "true", "[]"})
        CHECK(bad_page("123", size));
    for (const char* id : {"0", "-7", "2147483648", "4294967303", "7.0", "\"7\"", "null"})
        CHECK(bad_page("7,", id + std::string(",")));
    CHECK(bad_page("70,", "0,"));
    CHECK(bad_page("\"total\":1", "\"total\":-1"));
    CHECK(bad_page("\"total\":1", "\"total\":null"));
    CHECK(bad_page("\"game.pkg\"", "null"));
    CHECK(bad_page("\"file.pkg\"", "\"\""));
    CHECK(bad_page("\"file.pkg\"", "[\"file.pkg\"]"));
    CHECK(bad_page("\"file_name\"", "\"other\""));
    CHECK(bad_page("\"updated_at\"", "\"other\""));
    CHECK(bad_page("\"missing_from_fs\":false}]", "\"missing_from_fs\":0}]"));
    CHECK(bad_page("\"files\"", "\"other\""));
    CHECK(bad_page("\"items\"", "\"other\""));
}

TEST(broken_json) {
    rb::RomPage page{};
    for (const std::string& body :
         {std::string(), std::string("{"), std::string("nonsense"), pageReply.substr(0, pageReply.size() - 1), pageReply + "x",
          pageReply + "{}", std::string("null"), std::string("[]"), std::string("7"), std::string("<html></html>"),
          std::string(100000, '['), "{\"a\":" + std::string(100000, '[')})
        CHECK(read_page(body, page) == Api::BadReply);
    std::string zero = pageReply;
    zero += '\0';
    CHECK(read_page(zero + "x", page) == Api::BadReply);
}

TEST(text_is_cleaned) {
    const auto name = [](const std::string& sent) {
        rb::RomPage page{};
        CHECK(read_page(with(pageReply, "file.pkg", sent), page) == Api::Ok);
        return page.items.empty() ? "" : page.items[0].files.at(0).name;
    };
    const std::string bad = "\xEF\xBF\xBD";
    CHECK(name("ş 日本 😀") == "ş 日本 😀");
    CHECK(name(R"(a\nb\tc\u0000d\u001be\u007ff\u0085g)") == "a b c d e f g");
    CHECK(name("a\xff\x62") == "a" + bad + "b");
    CHECK(name("a\xc5") == "a" + bad);
    CHECK(name("\xe6\x97") == bad + bad);
    CHECK(name("\xc0\xaf") == bad + bad);
    CHECK(name("\xed\xa0\x80") == bad + bad + bad);
    CHECK(name("\xf4\x90\x80\x80") == bad + bad + bad + bad);
    CHECK(name(R"(a\ud800z)") == "a" + bad + "z");
}

TEST(file_urls) {
    FakeServer http;
    rb::Romm romm(http, paired("HTTP://127.0.0.1:" + port("MAIN") + "/"));
    rb::RomPage page{};
    CHECK(romm.roms({.platformIds = {1}, .search = "quest"}, 0, 50, page) == Api::Ok);
    const rb::Rom& rom = page.items.at(0);
    const std::string url = romm.file_url(rom, rom.files.at(0));
    CHECK(url == main_origin() + "/api/roms/11/content/%C3%96rnek%20oyun%20%231%20%C5%9F.pkg?file_ids=101");
    std::string start;
    rb::Fetch fetch;
    fetch.url = url;
    fetch.bearer = "rmm_made-up";
    fetch.expectedSize = rom.files[0].size;
    CHECK(http.fetch(fetch, [&](const char* data, size_t size) {
        start.append(data, size);
        return start.size() < 100;
    }) == rb::FetchEnd::SinkFailed);
    CHECK(start.size() >= 100);
}

TEST(start_of_a_file) {
    struct Fetching final : rb::Http {
        std::vector<rb::Fetch> asked;
        std::optional<rb::FetchEnd> end;  // instead of asking the server
        std::unique_ptr<rb::Http> http = rb::curl_http("");
        Net send(const rb::Request&, rb::Reply&) override { return Net::Offline; }
        rb::FetchEnd fetch(const rb::Fetch& request, const rb::Sink& sink) override {
            asked.push_back(request);
            if (!end) return http->fetch(request, sink);
            sink("some", 4);
            return *end;
        }
    } http;
    const auto pattern = [](size_t size) {
        std::string text;
        for (size_t i = 0; i < size; ++i) text += static_cast<char>(i * 7 % 251);
        return text;
    };
    const rb::Rom rom{12, "Folder Game", "psx", "", {}};
    const auto file = [](int id, uint64_t size) { return rb::RomFile{id, "base.pbp", "", "game", size, "", "", "", false}; };
    rb::Romm romm(http, paired());
    std::string data = "old";
    CHECK(romm.start_of({11, "Example", "psx", "", {}}, file(101, 5'000'000'000), 65536, data) == Api::Ok && data == pattern(65536));
    CHECK(http.asked.size() == 1 && http.asked[0].bearer == "rmm_made-up" && http.asked[0].url.starts_with(main_origin() + "/api/roms/11/"));
    CHECK(romm.start_of(rom, file(102, 3000), 65536, data) == Api::Ok && data == pattern(3000));
    CHECK(romm.start_of(rom, file(102, 3000), 3000, data) == Api::Ok && data == pattern(3000));
    CHECK(http.asked.size() == 3);
    CHECK(romm.start_of(rom, file(102, 0), 65536, data) == Api::Ok && data.empty());
    // Only the whole start counts.
    CHECK(romm.start_of(rom, file(102, 2999), 65536, data) == Api::BadReply && data.empty());
    using rb::FetchEnd;
    for (const auto& [end, api] : std::map<FetchEnd, Api>{{FetchEnd::Offline, Api::Offline}, {FetchEnd::Stopped, Api::Offline},
             {FetchEnd::BadCertificate, Api::BadCertificate}, {FetchEnd::Unauthorized, Api::SignedOut}, {FetchEnd::Missing, Api::BadReply},
             {FetchEnd::ServerBusy, Api::Busy}, {FetchEnd::Changed, Api::BadReply}, {FetchEnd::Redirected, Api::BadReply}}) {
        http.end = end;
        data = "old";
        CHECK(romm.start_of(rom, file(102, 3000), 65536, data) == api && data.empty());
    }
    http.asked.clear();
    CHECK(rb::Romm(http, paired("")).start_of(rom, file(102, 3000), 65536, data) == Api::BadReply && http.asked.empty());
}

TEST(covers) {
    FakeServer http;
    rb::Romm romm(http, paired());
    rb::RomPage page{};
    CHECK(romm.roms({.platformIds = {1}, .search = "quest"}, 0, 50, page) == Api::Ok);
    std::string png;
    CHECK(romm.cover(page.items.at(0), png) == Api::Ok);
    CHECK(png.starts_with("\x89PNG\r\n") && has(png, std::string("\0made-up", 8)));
    CHECK(http.last().bearer == "rmm_made-up" && http.last().maxBytes == 1u << 20);
}

// A RomM that converts its covers names the WebP. The PNG stays beside it, and only that can be opened.
TEST(a_webp_cover_is_asked_for_as_png) {
    FakeServer http;
    rb::Romm romm(http, paired());
    rb::RomPage page{};
    CHECK(romm.roms({.platformIds = {2}, .search = "small"}, 0, 50, page) == Api::Ok);
    CHECK(has(page.items.at(0).cover, "/cover/small.webp?ts="));
    std::string png;
    CHECK(romm.cover(page.items.at(0), png) == Api::Ok && png.starts_with("\x89PNG\r\n"));
    CHECK(has(http.last().url, "/cover/small.png?ts=2026-01-02%2003:04:05+00:00"));
    // The PNG isn't there: no picture, as for every other game without one.
    CHECK(romm.cover({1, "", "", "/assets/romm/resources/roms/2/77/cover/small.webp?ts=1", {}}, png) == Api::BadReply && png.empty());
}

TEST(only_paths_of_romms_own_covers_are_changed) {
    const auto asked = [](const std::string& cover) {
        Canned http("picture");
        std::string png;
        CHECK(rb::Romm(http, paired()).cover({1, "", "", cover, {}}, png) == Api::Ok);
        return http.asked.at(0).url.substr(main_origin().size());
    };
    const std::string own = "/assets/romm/resources/roms/2/77/cover/";
    CHECK(asked(own + "small.webp") == own + "small.png" && asked(own + "small.webp?ts=1.webp") == own + "small.png?ts=1.webp");
    for (const std::string& same : {own + "small.png?ts=1", own + "small.png?a=small.webp", own + "small.webp.png", own + "small.webp/x",
                                    std::string("/assets/romm/resources/roms/2/77/screenshots/1.webp"), std::string("/other/cover/small.webp"),
                                    std::string("/covers/11.webp?ts=1"), std::string("/other?a=") + own + "small.webp"})
        CHECK(asked(same) == same);
}

TEST(cover_elsewhere_is_not_asked_for) {
    for (const std::string& cover :
         {std::string(), "http://127.0.0.1:" + port("AWAY") + "/file/10/a", std::string("https://covers.example.com/1.jpg"),
          "//127.0.0.1:" + port("MAIN") + "/a", "https://127.0.0.1:" + port("MAIN") + "/a",
          "http://user@127.0.0.1:" + port("MAIN") + "/a", main_origin() + "@evil.example.com/a", std::string("/\\evil.example.com/a")}) {
        FakeServer http;
        std::string png = "old";
        CHECK(rb::Romm(http, paired()).cover({1, "", "", cover, {}}, png) == Api::BadReply);
        CHECK(http.asked.empty() && png.empty());
    }
}

TEST(cover_replies) {
    const auto cover = [](rb::Http& http) {
        std::string png = "old";
        const Api api = rb::Romm(http, paired()).cover({1, "", "", "/a.png", {}}, png);
        CHECK(api == Api::Ok || png.empty());
        return api;
    };
    Canned page("\n <!DOCTYPE html>"), empty("");
    CHECK(cover(page) == Api::BadReply);
    CHECK(cover(empty) == Api::BadReply);
    FakeServer missing;
    CHECK(cover(missing) == Api::BadReply);
    FakeServer full("/file/1048576"), over("/file/1048577");
    CHECK(cover(full) == Api::Ok);
    CHECK(cover(over) == Api::BadReply);
}

TEST(icons) {
    const auto asks = [](const rb::Platform& platform, Api expected, const std::vector<std::string>& names) {
        FakeServer http;
        std::string png = "old";
        CHECK(rb::Romm(http, paired()).icon(platform, png) == expected);
        CHECK(expected == Api::Ok ? png == pngMark + std::string("\0made-up picture", 16) : png.empty());
        CHECK(http.asked.size() == names.size());
        for (size_t i = 0; i < std::min(http.asked.size(), names.size()); ++i) {
            const rb::Request& request = http.asked[i];
            CHECK(request.method == "GET" && request.url == main_origin() + "/assets/platforms/" + names[i]);
            CHECK(request.bearer.empty() && request.maxBytes == 256u << 10);
        }
    };
    asks(ps3, Api::Ok, {"ps3.ico"});
    asks({2, "snes", "", 1, "super nes"}, Api::Ok, {"snes.ico", "super%20nes.ico"});
    asks({3, "other", "", 1, "other"}, Api::BadReply, {"other.ico"});
    asks({3, "other", "", 1, ""}, Api::BadReply, {"other.ico"});
    asks({3, "../x", "", 1, "../x"}, Api::BadReply, {"..%2Fx.ico"});
    asks({3, "..", "", 1, "ps3"}, Api::Ok, {"ps3.ico"});
    for (const char* name : {"", ".", ".."}) asks({3, name, "", 1, name}, Api::BadReply, {});
}

TEST(icon_replies) {
    const auto icon = [](Canned&& http, size_t requests) {
        std::string png = "old";
        const Api api = rb::Romm(http, paired(publicOrigin)).icon({2, "snes", "", 1, "super nes"}, png);
        CHECK(png.empty() && http.asked.size() == requests);
        return api;
    };
    const std::string onlyBitmap =
        std::string("\0\0\1\0\1\0\x10\x10\0\0\1\0\x20\0\x28\0\0\0\x16\0\0\0", 22) + "\x28" + std::string(39, '\0');
    CHECK(icon(Canned("<!DOCTYPE html><html></html>"), 2) == Api::BadReply);
    CHECK(icon(Canned("gone", 404), 2) == Api::BadReply);
    CHECK(icon(Canned(onlyBitmap), 2) == Api::BadReply);
    CHECK(icon(Canned(""), 2) == Api::BadReply);
    for (const long status : {401, 403}) CHECK(icon(Canned("no", status), 2) == Api::BadReply);
    CHECK(icon(Canned(Net::Offline), 1) == Api::Offline);
    CHECK(icon(Canned(Net::BadCertificate), 1) == Api::BadCertificate);
    CHECK(icon(Canned(Net::NoMemory), 1) == Api::NoMemory);
    CHECK(icon(Canned("busy", 503), 1) == Api::Busy);
}

TEST(answers_to_api) {
    const auto ask = [](rb::Http&& http) {
        std::vector<rb::Platform> platforms;
        return rb::Romm(http, paired()).platforms(platforms);
    };
    CHECK(ask(Canned(Net::Offline)) == Api::Offline);
    CHECK(ask(Canned(Net::Stopped)) == Api::Offline);
    CHECK(ask(Canned(Net::BadCertificate)) == Api::BadCertificate);
    CHECK(ask(Canned(Net::TooLarge)) == Api::BadReply);
    CHECK(ask(Canned(Net::NoMemory)) == Api::NoMemory);
    CHECK(ask(Canned(Net::Redirected)) == Api::BadReply);
    CHECK(ask(FakeServer("/away")) == Api::BadReply);
    CHECK(ask(FakeServer("/login_page")) == Api::BadReply);
    CHECK(ask(FakeServer("/busy")) == Api::Busy);
    CHECK(ask(FakeServer("/drop/5")) == Api::Offline);
    for (const long status : {401, 403}) CHECK(ask(Canned("[]", status)) == Api::SignedOut);
    for (const long status : {408, 429, 500, 502, 503, 504}) CHECK(ask(Canned("[]", status)) == Api::Busy);
    for (const long status : {0, 304, 400, 404, 410, 422}) CHECK(ask(Canned("[]", status)) == Api::BadReply);
}

TEST(token_is_refused) {
    FakeServer http;
    Account account = paired();
    account.token = "wrong";
    std::vector<rb::Platform> platforms;
    CHECK(rb::Romm(http, account).platforms(platforms) == Api::SignedOut);
}

TEST(nothing_is_thrown) {
    Canned http("");
    http.throws = true;
    rb::Romm romm(http, paired(publicOrigin));
    std::string text;
    rb::PairCode code{};
    rb::RomPage page{};
    std::vector<rb::Platform> platforms;
    Account account;
    CHECK(romm.version(text) == Api::NoMemory);
    CHECK(romm.pair_start(code) == Api::NoMemory);
    CHECK(romm.pair_poll(code, account) == PairState::Offline);
    CHECK(romm.platforms(platforms) == Api::NoMemory);
    CHECK(romm.roms({.platformIds = {1}}, 0, 50, page) == Api::NoMemory);
    std::optional<rb::RomOrder> order;
    std::vector<rb::Rom> roms;
    CHECK(romm.order(1, rb::Sort::NameUp, order) == Api::NoMemory && romm.newest_change(1, text) == Api::NoMemory);
    CHECK(romm.changed(1, "2026-01-02T03:04:05Z", 0, 25, page) == Api::NoMemory && romm.games({1}, roms) == Api::NoMemory);
    CHECK(romm.cover({1, "", "", "/a", {}}, text) == Api::NoMemory);
    CHECK(romm.icon(ps3, text) == Api::NoMemory);
    CHECK(romm.disconnect() == Api::NoMemory);
}

TEST(account_without_a_valid_origin) {
    Canned http("[]");
    std::vector<rb::Platform> platforms;
    CHECK(rb::Romm(http, paired("romm.example.com")).platforms(platforms) == Api::BadReply);
    CHECK(rb::Romm(http, paired("")).file_url({}, {}).empty());
    std::string png;
    CHECK(rb::Romm(http, paired("")).icon(ps3, png) == Api::BadReply);
    CHECK(http.asked.empty());
}

TEST(disconnect) {
    MemoryFiles files;
    CHECK(rb::save_account(files, paired()));
    FakeServer http;
    rb::Romm romm(http, paired());
    CHECK(romm.disconnect() == Api::Ok);
    CHECK(http.asked.size() == 1 && http.asked.at(0).method == "DELETE");
    CHECK(http.asked.at(0).url == main_origin() + "/api/client-tokens/41" && http.asked[0].bearer == "rmm_made-up");
    CHECK(rb::delete_account(files) && !rb::load_account(files));

    CHECK(romm.disconnect() == Api::Ok);
    CHECK(http.asked.size() == 1);
    std::vector<rb::Platform> platforms;
    CHECK(romm.platforms(platforms) == Api::SignedOut);
    CHECK(http.last().bearer.empty());
}

TEST(disconnect_when_the_server_cannot_be_told) {
    const auto disconnect = [](rb::Http&& http) {
        MemoryFiles files;
        CHECK(rb::save_account(files, paired()));
        rb::Romm romm(http, paired());
        const Api api = romm.disconnect();
        CHECK(rb::delete_account(files) && !rb::load_account(files));
        CHECK(romm.disconnect() == api);
        return api;
    };
    CHECK(disconnect(Canned(Net::Offline)) == Api::Offline);
    CHECK(disconnect(Canned(Net::BadCertificate)) == Api::BadCertificate);
    CHECK(disconnect(FakeServer("/busy")) == Api::Busy);
    CHECK(disconnect(FakeServer("/login_page")) == Api::BadReply);
    CHECK(disconnect(FakeServer("/detail/403/Forbidden")) == Api::SignedOut);
    CHECK(disconnect(FakeServer("/detail/401/Gone")) == Api::Ok);
}

TEST(second_disconnect_does_not_ask) {
    Canned http(Net::Offline);
    rb::Romm romm(http, paired());
    CHECK(romm.disconnect() == Api::Offline && romm.disconnect() == Api::Offline);
    CHECK(http.asked.size() == 1);
    CHECK(rb::Romm(http, unpaired()).disconnect() == Api::Ok);
    CHECK(http.asked.size() == 1);
}

TEST_MAIN
