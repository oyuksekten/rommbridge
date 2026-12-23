#include "rb/app.hpp"

#include "../core/source/app_text.hpp"
#include "../core/source/lock.hpp"
#include "check.hpp"
#include "memory_files.hpp"
#include "queue_tools.hpp"

#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <set>
#include <thread>

using rb::App;
using rb::Cell;
using rb::Key;
using rb::Row;
using rb::View;
using rb::Worker;

namespace {

constexpr uint64_t GB = 1ull << 30;
const std::string origin = "https://romm.example.com:443";
const std::string deviceCode = "secret-device-code", newToken = "rmm_new-token", oldToken = "rmm_old-token";
const std::string certificateText = "Check the PS3's date and time, then the server's certificate";

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

struct GameFile {
    int id;
    std::string name;
    uint64_t size;
    std::string updated = "2026-01-02", category = "game", folder = "roms/x";
};
struct Game {
    int id;
    std::string name, slug;
    std::vector<GameFile> files;
};

// A RomM server in memory, for all threads.
struct Site {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<rb::Request> asked;
    std::map<std::string, rb::Net> nets;       // by the start of the address, for what doesn't answer
    std::map<std::string, rb::Reply> replies;  // by part of the address: answers that replace the normal ones
    std::string version = "5.5.2";
    std::deque<std::string> polls;  // RomM's words, "approved", or "offline"; pending when empty
    std::string platforms = R"([{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2},
        {"id":9,"slug":"ps2","name":"PlayStation 2","rom_count":4},{"id":1,"slug":"ps3","name":"PlayStation 3","rom_count":3},
        {"id":8,"slug":"n64","name":"Nintendo 64","rom_count":1}])";
    std::vector<Game> games;
    size_t mostGames = 1000;  // a longer page is too large
    int monster = 0;          // a game that is too large by itself
    bool hold = false;        // requests wait until it is false again
    int held = 0;

    rb::Net send(const rb::Request& request, rb::Reply& reply) {
        std::unique_lock lock(mutex);
        asked.push_back(request);
        ++held;
        changed.notify_all();
        changed.wait(lock, [&] { return !hold; });
        --held;
        for (const auto& [start, net] : nets)
            if (request.url.starts_with(start)) return net;
        for (const auto& [part, other] : replies)
            if (has(request.url, part)) {
                reply = other;
                return rb::Net::Ok;
            }
        reply = {200, ""};
        if (has(request.url, "/api/heartbeat")) {
            reply.body = R"({"SYSTEM":{"VERSION":")" + version + R"("}})";
        } else if (has(request.url, "/api/auth/device/init")) {
            reply.body = R"({"device_code":")" + deviceCode + R"(","user_code":"ABCD2345","verification_path":"/pair/device",
                "verification_path_complete":"/pair/device?user_code=ABCD2345","expires_in":600,"interval":5})";
        } else if (has(request.url, "/api/auth/device/token")) {
            const std::string poll = polls.empty() ? "authorization_pending" : polls.front();
            if (!polls.empty()) polls.pop_front();
            if (poll == "offline") return rb::Net::Offline;
            if (poll == "approved") {
                reply.body = R"({"id":41,"access_token":")" + newToken + R"(","device_id":"device-7"})";
            } else {
                reply = {400, R"({"detail":")" + poll + R"("})"};
            }
        } else if (request.method == "DELETE") {
            reply.body = "null";
        } else if (has(request.url, "/api/platforms")) {
            reply.body = platforms;
        } else if (has(request.url, "/api/roms?")) {
            reply = page(request.url);
        } else if (has(request.url, "/api/roms/")) {
            reply = {404, R"({"detail":"Not found"})"};
            const int id = std::atoi(request.url.c_str() + request.url.rfind('/') + 1);
            for (const Game& game : games)
                if (game.id == id) reply = {200, json(game)};
        } else {
            reply.body = "picture " + request.url;
        }
        return rb::Net::Ok;
    }

    int count(const std::string& part) {
        const std::lock_guard lock(mutex);
        return static_cast<int>(std::ranges::count_if(asked, [&](const rb::Request& r) { return has(r.url, part); }));
    }

private:
    static std::string query(const std::string& url, const std::string& name) {
        const size_t at = url.find(name + "=");
        if (at == url.npos) return "";
        const size_t start = at + name.size() + 1;
        return url.substr(start, url.find('&', start) - start);
    }
    static std::string json(const Game& game) {
        std::string files;
        for (const GameFile& f : game.files)
            files += std::string(files.empty() ? "" : ",") + R"({"id":)" + std::to_string(f.id) + R"(,"file_name":")" + f.name +
                     R"(","file_path":")" + f.folder + R"(","category":")" + f.category + R"(","file_size_bytes":)" +
                     std::to_string(f.size) + R"(,"updated_at":")" + f.updated + R"(","missing_from_fs":false})";
        const std::string id = std::to_string(game.id);
        return R"({"id":)" + id + R"(,"name":")" + game.name + R"(","fs_name":"x","platform_slug":")" + game.slug +
               R"(","full_path":"roms/x/)" + id + R"(","path_cover_small":"/covers/)" + id +
               R"(.png","missing_from_fs":false,"files":[)" + files + "]}";
    }
    rb::Reply page(const std::string& url) const {
        const std::string platform = query(url, "platform_ids"), search = query(url, "search_term");
        const std::string slug = platform == "1" ? "ps3" : platform == "5" ? "psx" : "snes";
        const size_t offset = std::stoul(query(url, "offset")), limit = std::stoul(query(url, "limit"));
        std::vector<const Game*> found;
        for (const Game& game : games)
            if (game.slug == slug && has(game.name, search)) found.push_back(&game);
        std::string items;
        for (size_t i = offset; i < std::min(found.size(), offset + limit); ++i) {
            if (limit > mostGames || found[i]->id == monster) return {200, "[]"};
            items += (items.empty() ? "" : ",") + json(*found[i]);
        }
        return {200, R"({"items":[)" + items + R"(],"total":)" + std::to_string(found.size()) + "}"};
    }
};

// One thread's connection to it. Files come from queue_tools.hpp's FakeHttp.
struct SiteHttp final : rb::Http {
    Site& site;
    FakeHttp& downloads;
    SiteHttp(Site& s, FakeHttp& d) : site(s), downloads(d) {}
    rb::Net send(const rb::Request& request, rb::Reply& reply) override { return site.send(request, reply); }
    FetchEnd fetch(const rb::Fetch& request, const rb::Sink& sink) override { return downloads.fetch(request, sink); }
};

// MemoryFiles for several threads.
struct SharedFiles final : rb::Files {
    MemoryFiles& files;
    std::recursive_mutex mutex;
    explicit SharedFiles(MemoryFiles& f) : files(f) {}
    template <typename Call>
    auto alone(Call call) {
        const std::lock_guard lock(mutex);
        return call();
    }
    using R = rb::FileResult;
    using S = const std::string&;
    bool exists(S p) override { return alone([&] { return files.exists(p); }); }
    R size(S p, uint64_t& b) override { return alone([&] { return files.size(p, b); }); }
    R read(S p, uint64_t o, char* d, size_t n, size_t& g) override { return alone([&] { return files.read(p, o, d, n, g); }); }
    bool write_atomic(S p, std::string_view c) override { return alone([&] { return files.write_atomic(p, c); }); }
    bool append(S p, std::string_view d) override { return alone([&] { return files.append(p, d); }); }
    bool flush(S p) override { return alone([&] { return files.flush(p); }); }
    bool truncate(S p, uint64_t b) override { return alone([&] { return files.truncate(p, b); }); }
    bool rename(S f, S t) override { return alone([&] { return files.rename(f, t); }); }
    bool remove(S p) override { return alone([&] { return files.remove(p); }); }
    R free_bytes(S p, uint64_t& b) override { return alone([&] { return files.free_bytes(p, b); }); }
    R list(S p, std::vector<std::string>& n) override { return alone([&] { return files.list(p, n); }); }
};

const std::string accountFile = data + "/account.txt";

// A PS3 with the app. Without threads: settle and download do the workers' work.
struct Ps3 {
    MemoryFiles files;
    SharedFiles shared{files};
    Site site;
    FakeHttp downloads;
    std::atomic<uint64_t> clock = 1000;
    std::function<void()> onWait;
    std::unique_ptr<App> app;

    explicit Ps3(bool paired = true) {
        if (paired) rb::save_account(files, {origin, oldToken, "device-7", std::string(32, 'a'), 40});
        site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000}}}, {12, "Beta", "snes", {{121, "beta.sfc", 1000}}}};
        serve();
    }
    void serve() {
        for (const Game& game : site.games)
            for (const GameFile& f : game.files)
                if (f.size < 1 << 20) downloads.served[rb::file_address(origin, game.id, f.id, f.name)] = {bytes(f.size, f.id)};
    }
    Ps3& start() {
        app.reset();
        app = std::make_unique<App>(rb::Outside{shared, [this] { return std::make_unique<SiteHttp>(site, downloads); },
                                                [this] { return clock.load(); },
                                                [this](int seconds) {
                                                    clock += static_cast<uint64_t>(seconds);
                                                    app->tick();
                                                    if (onWait) onWait();
                                                },
                                                {1, 2, 3}});
        return settle();
    }
    Ps3& settle() {
        app->tick();
        while (app->work(Worker::Jobs) || app->work(Worker::Covers)) {}
        app->tick();
        return *this;
    }
    Ps3& pass(int seconds) {
        for (int i = 0; i < seconds; ++i) {
            ++clock;
            settle();
        }
        return *this;
    }
    Ps3& press(Key key) {
        app->key(key);
        return settle();
    }
    Ps3& press(std::initializer_list<Key> keys) {
        for (const Key key : keys) press(key);
        return *this;
    }
    Ps3& type(const std::string& text) {
        CHECK(view().keyboard.has_value());
        app->text(text);
        return settle();
    }
    Ps3& download() {
        app->work(Worker::Downloads);
        return pass(1);
    }
    View view() const { return app->view(); }

    // Puts the cursor on the first row that holds the text.
    Ps3& go_to(const std::string& text) {
        press({Key::Left, Key::Left, Key::Left});
        for (int i = 0; i < 100; ++i) {
            const View now = view();
            if (now.cursor >= 0 && has(now.rows.at(static_cast<size_t>(now.cursor)).text, text)) return *this;
            press(Key::Down);
        }
        std::printf("  no row: %s\n", text.c_str());
        CHECK(false);
        return *this;
    }
    Ps3& open_platform(const std::string& name) { return go_to(name).press(Key::Ok); }
    Ps3& pair_with(const std::string& address) { return press(Key::Ok).type(address); }
};

// The Jobs thread, waiting for the server's answer to its next request.
class Held {
public:
    explicit Held(Ps3& ps3) : ps3_(ps3) {
        std::unique_lock lock(ps3_.site.mutex);
        ps3_.site.hold = true;
        jobs_ = std::thread([this] { ps3_.app->work(Worker::Jobs); });
        ps3_.site.changed.wait(lock, [&] { return ps3_.site.held == 1; });
    }
    // Lets the answer come, and that one job end.
    void release() {
        {
            const std::lock_guard lock(ps3_.site.mutex);
            ps3_.site.hold = false;
            ps3_.site.changed.notify_all();
        }
        jobs_.join();
    }

private:
    Ps3& ps3_;
    std::thread jobs_;
};

std::string all_text(const View& view) {
    std::string text = view.title + "\n" + view.message + "\n" + view.bar + "\n" + view.qr + "\n";
    for (const Row& row : view.rows) text += row.text + "|" + row.detail + "|" + row.note + "\n";
    for (const Cell& cell : view.cells) text += cell.name + "|" + cell.size + "|" + cell.cover + "\n";
    for (const auto& [key, label] : view.keys) text += label + "\n";
    if (view.keyboard) text += view.keyboard->title + "|" + view.keyboard->text + "\n";
    return text;
}
Row row(const View& view, const std::string& text) {
    for (const Row& row : view.rows)
        if (has(row.text, text)) return row;
    std::printf("  no row: %s\n%s", text.c_str(), all_text(view).c_str());
    CHECK(false);
    return {};
}
std::string label(const View& view, Key wanted) {
    for (const auto& [key, label] : view.keys)
        if (key == wanted) return label;
    return "";
}
std::vector<Game> many_games(int count, uint64_t size = 1000) {
    std::vector<Game> games;
    for (int i = 0; i < count; ++i) {
        const std::string name = "Game " + std::to_string(100 + i);
        games.push_back({100 + i, name, "snes", {{1000 + i, name + ".sfc", size}}});
    }
    return games;
}

}  // namespace

// ---- Pairing

TEST(no_account_opens_the_address_page) {
    Ps3 ps3(false);
    CHECK(has(ps3.start().view().title, "RomM server"));
    CHECK(ps3.site.asked.empty());
    CHECK(!ps3.view().keyboard);
    ps3.press(Key::Ok);
    CHECK(ps3.view().keyboard.has_value());
    ps3.press(Key::Back);
    CHECK(!ps3.view().keyboard);
    ps3.app->text("romm.example.com");  // nobody asked
    CHECK(ps3.settle().site.asked.empty());
}

TEST(address_page_says_what_to_type) {
    Ps3 ps3(false);
    const std::string hint = "Type the address of your RomM server, for example romm.example.com";
    CHECK(ps3.start().view().message == hint && !ps3.view().waiting);
    ps3.pair_with("not an address");
    CHECK(has(ps3.view().message, "isn't an address"));  // what went wrong comes first
}

// The PS3's keyboard can still be open when App has gone on, for example because the sign-in was refused.
TEST(cancelling_the_keyboard_does_nothing_on_another_screen) {
    Ps3 ps3(false);
    ps3.start().press(Key::Ok);
    ps3.app->cancel_text();
    CHECK(!ps3.view().keyboard);
    ps3.pair_with("romm.example.com");
    const View before = ps3.view();
    CHECK(!before.qr.empty());
    ps3.app->cancel_text();
    CHECK(ps3.view() == before);
}

TEST(https_first_and_a_question_before_http) {
    Ps3 ps3(false);
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.start().pair_with("romm.example.com");
    CHECK(ps3.site.asked.size() == 1);
    CHECK(ps3.site.asked.at(0).url.starts_with("https://romm.example.com:443/"));
    CHECK(has(ps3.view().title, "HTTP"));
    CHECK(has(ps3.view().message, "anyone on your network can read"));
    CHECK(has(ps3.view().message, "sign-in"));

    ps3.press(Key::Ok);  // the first answer is the safe one
    CHECK(has(ps3.view().title, "RomM server"));
    CHECK(ps3.site.count("http://") == 0);

    ps3.press(Key::Ok);
    CHECK(ps3.view().keyboard && ps3.view().keyboard->text == "romm.example.com");
    ps3.type("romm.example.com").go_to("Use HTTP").press(Key::Ok);
    CHECK(ps3.site.count("http://romm.example.com:80/") == 2);
    CHECK(ps3.view().qr == "http://romm.example.com/pair/device?user_code=ABCD2345");
}

TEST(a_given_scheme_is_used) {
    Ps3 ps3(false);
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.start().pair_with("https://romm.example.com");
    CHECK(has(ps3.view().title, "RomM server"));
    CHECK(has(ps3.view().message, "can't be reached"));
    ps3.pair_with("http://romm.example.com:8080/library");
    CHECK(ps3.view().qr == "http://romm.example.com:8080/pair/device?user_code=ABCD2345");
}

TEST(a_new_address_replaces_the_one_being_tried) {
    for (const bool answers : {false, true}) {
        Ps3 ps3(false);
        if (!answers) ps3.site.nets["https://a.example.com"] = rb::Net::Offline;
        ps3.start().press(Key::Ok);
        ps3.app->text("a.example.com");
        Held held(ps3);
        ps3.app->key(Key::Ok);
        CHECK(ps3.view().keyboard.has_value());
        held.release();
        CHECK(has(ps3.view().title, "RomM server"));  // no question and no code of the first server
        ps3.type("b.example.com");
        CHECK(ps3.view().qr == "https://b.example.com/pair/device?user_code=ABCD2345");
        CHECK(ps3.site.count("https://b.example.com:443/") == 2);
        CHECK(ps3.site.count("http://") == 0);
    }
}

TEST(bad_addresses_and_servers) {
    Ps3 ps3(false);
    ps3.start();
    for (const char* bad : {"not an address", "ftp://romm.example.com", "romm.example.com:99999"}) {
        ps3.pair_with(bad);
        CHECK(has(ps3.view().message, "isn't an address"));
    }
    CHECK(ps3.site.asked.empty());

    ps3.site.version = "5.4.9";
    ps3.pair_with("romm.example.com");
    CHECK(has(ps3.view().message, "5.4.9"));
    CHECK(has(ps3.view().message, "5.5.2 or newer"));

    ps3.site.replies["heartbeat"] = {404, "<html>"};
    ps3.pair_with("romm.example.com");
    CHECK(has(ps3.view().message, "no RomM server"));
    CHECK(ps3.site.count("/init") == 0);
}

TEST(a_bad_certificate_is_explained) {
    Ps3 ps3(false);
    ps3.site.nets["https://"] = rb::Net::BadCertificate;
    ps3.start().pair_with("romm.example.com");
    CHECK(ps3.view().message == certificateText);
    CHECK(has(ps3.view().title, "RomM server"));  // no question about HTTP

    for (const char* address : {"192.0.2.7", "https://192.0.2.7:8443", "[2001:db8::7]"}) {
        ps3.pair_with(address);
        CHECK(has(ps3.view().message, certificateText));
        CHECK(has(ps3.view().message, "use the server's name"));
    }
    rb::Item waiting;  // the same advice for a download
    waiting.reason = rb::badCertificate;
    waiting.origin = "https://192.0.2.7:443";
    CHECK(has(rb::item_row(waiting, 0).detail, "use the server's name"));
    waiting.origin = origin;
    CHECK(rb::item_row(waiting, 0).detail == certificateText);
    ps3.pair_with("1.example.com");
    CHECK(ps3.view().message == certificateText);
}

TEST(code_page) {
    Ps3 ps3(false);
    ps3.site.polls = {"authorization_pending", "offline", "approved"};
    ps3.start().pair_with("romm.example.com");
    const View view = ps3.view();
    CHECK(has(all_text(view), "ABCD2345"));
    CHECK(has(all_text(view), "https://romm.example.com/pair/device"));
    CHECK(view.qr == "https://romm.example.com/pair/device?user_code=ABCD2345");
    CHECK(!has(all_text(view), ":443"));

    std::string seen = all_text(view);
    ps3.pass(4);
    CHECK(ps3.site.count("/token") == 0);
    ps3.pass(1);
    CHECK(ps3.site.count("/token") == 1);
    ps3.pass(5);
    CHECK(ps3.site.count("/token") == 2);
    CHECK(has(ps3.view().message, "can't be reached"));
    CHECK(has(all_text(ps3.view()), "ABCD2345"));  // it goes on
    seen += all_text(ps3.view());
    ps3.pass(5);
    CHECK(ps3.view().title == "Platforms");
    seen += all_text(ps3.view());
    CHECK(!has(seen, deviceCode));
    CHECK(!has(seen, newToken));
    CHECK(rb::load_account(ps3.files)->token == newToken);
    CHECK(rb::load_account(ps3.files)->tokenId == 41);
    for (const rb::Request& request : ps3.site.asked) CHECK(!has(request.url, deviceCode) && !has(request.url, newToken));
}

TEST(slow_down_adds_five_seconds) {
    Ps3 ps3(false);
    ps3.site.polls = {"slow_down", "slow_down"};
    ps3.start().pair_with("romm.example.com").pass(5);
    CHECK(ps3.site.count("/token") == 1);
    ps3.pass(9);
    CHECK(ps3.site.count("/token") == 1);
    ps3.pass(1);
    CHECK(ps3.site.count("/token") == 2);
    ps3.pass(14);
    CHECK(ps3.site.count("/token") == 2);
    ps3.pass(1);
    CHECK(ps3.site.count("/token") == 3);
}

TEST(denied_and_expired_codes_offer_a_new_one) {
    for (const std::string end : {"access_denied", "expired_token", "time"}) {
        Ps3 ps3(false);
        if (end != "time") ps3.site.polls = {end};
        ps3.start().pair_with("romm.example.com").pass(end == "time" ? 600 : 5);
        CHECK(has(ps3.view().message, end == "access_denied" ? "refused" : "expired"));
        CHECK(!has(all_text(ps3.view()), "ABCD2345"));
        CHECK(ps3.view().qr.empty());
        const int polls = ps3.site.count("/token");
        ps3.pass(30);
        CHECK(ps3.site.count("/token") == polls);
        CHECK(label(ps3.view(), Key::Ok) == "New code");
        ps3.press(Key::Ok);
        CHECK(ps3.site.count("/init") == 2);
        CHECK(has(all_text(ps3.view()), "ABCD2345"));
        ps3.site.polls = {"approved"};
        CHECK(ps3.pass(5).view().title == "Platforms");
    }
}

TEST(back_leaves_pairing_and_an_unused_sign_in_is_revoked) {
    Ps3 ps3(false);
    ps3.site.polls = {"approved"};
    ps3.start().pair_with("romm.example.com");
    ps3.clock += 5;
    ps3.app->tick();  // the question is on its way
    std::thread jobs;
    {
        std::unique_lock lock(ps3.site.mutex);
        ps3.site.hold = true;
        jobs = std::thread([&] { ps3.app->work(Worker::Jobs); });
        ps3.site.changed.wait(lock, [&] { return ps3.site.held == 1; });
    }
    ps3.app->key(Key::Back);
    {
        const std::lock_guard lock(ps3.site.mutex);
        ps3.site.hold = false;
        ps3.site.changed.notify_all();
    }
    jobs.join();
    ps3.pass(30);
    CHECK(has(ps3.view().title, "RomM server"));
    CHECK(ps3.site.count("/token") == 1);
    CHECK(ps3.site.asked.back().method == "DELETE");
    CHECK(ps3.site.asked.back().bearer == newToken);
    CHECK(!rb::load_account(ps3.files));
}

TEST(back_while_the_sign_in_is_saved) {
    Ps3 ps3(false);
    ps3.site.polls = {"approved"};
    ps3.start().pair_with("romm.example.com");
    ps3.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "write_atomic" && path == accountFile) ps3.app->key(Key::Back);
    };
    ps3.pass(5);
    CHECK(has(ps3.view().title, "RomM server"));
    CHECK(!ps3.files.files.contains(accountFile));
    CHECK(ps3.site.asked.back().method == "DELETE" && ps3.site.asked.back().bearer == newToken);
}

TEST(a_sign_in_that_cannot_be_saved_still_works_now) {
    Ps3 ps3(false);
    ps3.site.polls = {"approved"};
    ps3.start().pair_with("romm.example.com");
    ps3.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "write_atomic" && path == accountFile) ps3.files.failAt = ps3.files.calls + 1;
    };
    ps3.pass(5);
    CHECK(ps3.view().title == "Platforms");
    CHECK(has(ps3.view().message, "couldn't save"));
}

TEST(disconnect) {
    const auto disconnect = [](Ps3& ps3) {
        ps3.start().press(Key::Select);
        CHECK(has(ps3.view().title, "Disconnect"));
        ps3.press(Key::Ok);  // the first answer is the safe one
        CHECK(ps3.view().title == "Platforms");
        ps3.press(Key::Select).go_to("Disconnect").press(Key::Ok);
        CHECK(has(ps3.view().title, "RomM server"));
    };
    {
        Ps3 ps3;
        disconnect(ps3);
        CHECK(ps3.site.count("/api/client-tokens/40") == 1);
        CHECK(!ps3.files.files.contains(accountFile));
        CHECK(ps3.view().message == "Disconnected");
    }
    {
        Ps3 ps3;
        ps3.site.replies["client-tokens"] = {502, ""};
        disconnect(ps3);
        CHECK(!ps3.files.files.contains(accountFile));  // also when the server couldn't be told
        CHECK(has(ps3.view().message, "server couldn't be told"));
    }
    {
        Ps3 ps3;
        ps3.files.before = [&](std::string_view name, const std::string& path) {
            if (name == "remove" && path == accountFile) ps3.files.failAt = ps3.files.calls + 1;
        };
        disconnect(ps3);
        CHECK(has(ps3.view().message, "couldn't be deleted from this PS3"));
        CHECK(!has(ps3.view().message, oldToken));
    }
}

TEST(disconnect_just_before_the_app_closes) {
    Ps3 ps3;
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.start();
    ps3.site.nets.clear();
    ps3.app->key(Key::Ok);  // asks for the platforms again
    Held held(ps3);
    for (const Key key : {Key::Select, Key::Down, Key::Ok}) ps3.app->key(key);
    CHECK(has(ps3.view().message, "Disconnecting"));
    ps3.app->stop();
    held.release();
    CHECK(!ps3.app->work(Worker::Jobs));
    CHECK(!ps3.files.files.contains(accountFile));
    CHECK(ps3.site.count("client-tokens") == 0);  // no time for the server
    CHECK(has(ps3.start().view().title, "RomM server"));
}

// ---- Browsing

TEST(platforms_page) {
    Ps3 ps3;
    const View view = ps3.start().view();
    CHECK(view.title == "Platforms");
    CHECK(view.bar == "romm.example.com");
    CHECK(view.rows.size() == 5);
    CHECK(view.rows.at(0).text == "Super Nintendo" && view.rows.at(0).detail == "2 games");
    CHECK(view.rows.at(1).text == "PlayStation 3");
    CHECK(view.rows.at(2).heading && view.rows.at(2).text == "Not supported on this PS3 yet");
    CHECK(has(view.rows.at(3).note, "HEN"));  // PS2
    CHECK(view.rows.at(4).text == "Nintendo 64" && view.rows.at(4).detail == "1 game" && view.rows.at(4).note.empty());
    CHECK(view.cursor == 0);
    ps3.press({Key::Down, Key::Down});
    CHECK(ps3.view().cursor == 3);  // over the heading
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Platforms");
}

TEST(a_failed_page_can_be_tried_again) {
    Ps3 ps3;
    ps3.site.nets["https://"] = rb::Net::Offline;
    CHECK(has(ps3.start().view().message, "can't be reached"));
    CHECK(label(ps3.view(), Key::Ok) == "Try again");
    ps3.site.nets.clear();
    CHECK(ps3.press(Key::Ok).view().rows.size() == 5);
    ps3.site.replies["/api/roms?"] = {503, ""};
    ps3.open_platform("Super Nintendo");
    CHECK(has(ps3.view().message, "busy"));
    ps3.site.replies.clear();
    CHECK(ps3.press(Key::Ok).view().cells.size() == 2);
    CHECK(ps3.view().message.empty());
}

TEST(games_page) {
    Ps3 ps3;
    ps3.files.files["/dev_hdd0/ROMS/snes/beta.sfc"] = {};
    ps3.site.games.at(0).files.at(0).size = 5 * GB / 2;
    ps3.site.games.push_back({13, "Gamma", "snes", {{131, "gamma.txt", 5}}});
    ps3.files.space = 120 * GB;
    ps3.start().open_platform("Super Nintendo");
    const View view = ps3.view();
    CHECK(has(view.title, "Super Nintendo"));
    CHECK(view.rows.empty());
    CHECK(view.cells.size() == 3 && view.cursor == 0);
    CHECK(view.cells.at(0).id == 11 && view.cells.at(0).name == "Alpha" && view.cells.at(0).size == "2.5 GB");
    CHECK(!view.cells.at(0).onThisPs3 && view.cells.at(1).onThisPs3);
    CHECK(view.cells.at(2).size == "Can't be downloaded");
    CHECK(view.bar == "120 GB free");
}

TEST(pages_and_the_cursor) {
    Ps3 ps3;
    ps3.site.games = many_games(60);
    ps3.start().open_platform("Super Nintendo");
    CHECK(ps3.view().cells.size() == 24);
    CHECK(has(ps3.view().title, "page 1 of 3"));
    ps3.press({Key::Up, Key::Left});  // nothing before it
    CHECK(ps3.view().cursor == 0);
    ps3.press({Key::Right, Key::Right, Key::Down, Key::Down});
    CHECK(ps3.view().cursor == 2 + 2 * rb::gridColumns);
    ps3.press(Key::Down);
    CHECK(has(ps3.view().title, "page 2 of 3"));
    CHECK(ps3.view().cursor == 2 && ps3.view().cells.at(0).name == "Game 124");
    ps3.press(Key::Up);
    CHECK(has(ps3.view().title, "page 1 of 3") && ps3.view().cursor == 2 + 2 * rb::gridColumns);
    ps3.press({Key::Down, Key::Down, Key::Down, Key::Down});
    CHECK(has(ps3.view().title, "page 3 of 3") && ps3.view().cells.size() == 12);
    ps3.press({Key::Right, Key::Right, Key::Right, Key::Down});  // to the shorter last row
    CHECK(ps3.view().cursor == 11);
    ps3.press({Key::Down, Key::Right});  // nothing after it
    CHECK(ps3.view().cursor == 11 && has(ps3.view().title, "page 3 of 3"));
}

TEST(a_page_too_large_is_read_in_parts) {
    Ps3 ps3;
    ps3.site.games = many_games(30);
    ps3.site.mostGames = 7;
    ps3.start().open_platform("Super Nintendo");
    CHECK(ps3.view().cells.size() == 24);
    CHECK(ps3.view().cells.at(23).name == "Game 123");
    CHECK(ps3.view().message.empty());

    ps3.site.monster = 103;  // one game is left out, the others stay in their places
    ps3.press(Key::Back).open_platform("Super Nintendo");
    CHECK(ps3.view().cells.size() == 23);
    CHECK(has(ps3.view().message, "One game"));

    ps3.site.mostGames = 0;
    ps3.press(Key::Back);
    const int before = ps3.site.count("/api/roms?");
    ps3.open_platform("Super Nintendo");
    CHECK(ps3.view().cells.empty());
    CHECK(has(ps3.view().message, "couldn't be read"));
    CHECK(ps3.site.count("/api/roms?") - before < 10);
}

TEST(covers_of_the_page_only) {
    Ps3 ps3;
    ps3.site.games = many_games(30);
    ps3.site.replies["/covers/101.png"] = {404, ""};
    ps3.start().open_platform("Super Nintendo");
    const std::string first = ps3.view().cells.at(0).cover;
    CHECK(ps3.view().cells.at(0).coverReady);
    CHECK(has(ps3.app->cover(first), "picture https://romm.example.com:443/covers/100.png"));
    CHECK(!ps3.view().cells.at(1).coverReady);
    CHECK(ps3.site.count("/covers/") == 24);  // each once, also the missing one
    ps3.press({Key::Down, Key::Down, Key::Down});
    CHECK(ps3.site.count("/covers/") == 30);
    CHECK(ps3.app->cover(first).empty());
    CHECK(!has(all_text(ps3.view()), oldToken));
}

TEST(selections_survive_pages_and_searches) {
    Ps3 ps3;
    ps3.site.games = many_games(60, GB);
    ps3.site.games.push_back({900, "Zebra", "snes", {{9000, "zebra.sfc", 2 * GB}}});
    ps3.files.space = 120 * GB;
    ps3.start().open_platform("Super Nintendo").press({Key::Select, Key::Right, Key::Select});
    CHECK(ps3.view().bar == "2 games, 2 GB, 120 GB free");
    ps3.press({Key::Down, Key::Down, Key::Down});
    CHECK(has(ps3.view().title, "page 2"));
    CHECK(!ps3.view().cells.at(0).selected);
    ps3.press(Key::Select);
    ps3.press(Key::Search).type(" Zebra ");
    CHECK(has(ps3.view().title, "Zebra"));
    CHECK(ps3.view().cells.size() == 1);
    CHECK(ps3.view().bar == "3 games, 3 GB, 120 GB free");
    ps3.press(Key::Select);
    CHECK(ps3.view().bar == "4 games, 5 GB, 120 GB free");
    ps3.press(Key::Search);
    CHECK(ps3.view().keyboard && ps3.view().keyboard->text == "Zebra");
    ps3.type("");
    CHECK(ps3.view().cells.at(0).selected && ps3.view().cells.at(1).selected && !ps3.view().cells.at(2).selected);
    ps3.press(Key::Select);
    CHECK(ps3.view().bar == "3 games, 4 GB, 120 GB free");

    ps3.press(Key::Back).open_platform("Super Nintendo");
    CHECK(ps3.view().bar == "120 GB free");
    CHECK(!ps3.view().cells.at(1).selected);
}

TEST(back_ends_a_search_first) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press(Key::Select).press(Key::Search).type("Beta");
    CHECK(ps3.view().cells.size() == 1);
    ps3.press(Key::Back);
    CHECK(ps3.view().cells.size() == 2 && ps3.view().cells.at(0).selected);
    ps3.press(Key::Search).type("nothing like it");
    CHECK(has(ps3.view().message, "No games"));
    ps3.press({Key::Back, Key::Back});
    CHECK(ps3.view().title == "Platforms");
}

TEST(selection_bar) {
    Ps3 ps3;
    ps3.site.games = many_games(12, 38 * GB / 12);
    ps3.files.space = 120 * GB;
    ps3.start().open_platform("Super Nintendo");
    for (int i = 0; i < 12; ++i) ps3.press({Key::Select, Key::Right});
    CHECK(ps3.view().bar == "12 games, 38 GB, 120 GB free");
}

TEST(game_page_and_its_packages) {
    Ps3 ps3;
    ps3.site.games = {{31, "Pack", "ps3",
                       {{311, "base.pkg", 3 * GB}, {312, "extra.pkg", 2 * GB, "2026", "dlc"}, {313, "guide.pdf", 5, "2026", "manual"}}}};
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().title == "Pack");
    CHECK(ps3.view().cells.size() == 1 && ps3.view().cells.at(0).coverReady);
    CHECK(ps3.view().rows.at(0).text == "Download" && ps3.view().rows.at(0).detail == "5 GB");
    CHECK(ps3.view().cursor == 0);
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::On);
    CHECK(row(ps3.view(), "guide.pdf").tick == rb::Tick::None);
    CHECK(has(row(ps3.view(), "guide.pdf").detail, "can't be downloaded"));

    ps3.go_to("extra.pkg").press(Key::Select);
    CHECK(row(ps3.view(), "extra.pkg").tick == rb::Tick::Off);
    CHECK(ps3.view().rows.at(0).detail == "3 GB");
    ps3.go_to("base.pkg").press(Key::Select);  // the last one stays
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::On);

    ps3.press({Key::Back, Key::Select});
    CHECK(ps3.view().bar.starts_with("1 game, 3 GB, "));
    ps3.press(Key::Downloads).go_to("Download 1 game").press(Key::Ok);
    ps3.app->work(Worker::Downloads);
    CHECK(has(ps3.files.files[queueFile].data, "base.pkg"));
    CHECK(!has(ps3.files.files[queueFile].data, "extra.pkg"));
}

// ---- The page of a game that is downloading or already here

namespace {
const std::string alphaFile = "/dev_hdd0/ROMS/snes/alpha.sfc";
const std::string onPs3 = "This game is on this PS3. Open it from your emulator.";

// Alpha's download is started from its page. The view is the Downloads page, over that one.
Ps3& start_alpha(Ps3& ps3) {
    ps3.site.games.resize(1);
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Ok, Key::Ok});  // the summary reminds, the first time
    CHECK(ps3.view().title == "Downloads");
    return ps3;
}
}  // namespace

TEST(the_page_of_a_download_follows_it) {
    Ps3 ps3;
    start_alpha(ps3).press(Key::Back);
    CHECK(ps3.view().title == "Alpha" && ps3.view().message.empty());
    CHECK(ps3.view().rows.at(0).text == "In your downloads" && ps3.view().rows.at(0).detail == "Waiting, 1000 B");
    CHECK(label(ps3.view(), Key::Ok) == "Open Downloads");
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Downloads");
    ps3.press({Key::Ok, Key::Back});  // paused there
    CHECK(ps3.view().rows.at(0).detail == "Paused, 1000 B");
    ps3.press({Key::Ok, Key::Ok, Key::Back});

    ps3.press(Key::Down);  // on the file
    std::vector<Row> seen;
    ps3.downloads.beforeSink = [&](size_t) {
        ++ps3.clock;
        ps3.app->tick();
        seen.push_back(ps3.view().rows.at(0));
        CHECK(ps3.view().cursor == 1);
    };
    ps3.download();
    CHECK(seen.size() == 25);
    CHECK(seen.at(10).detail == "400 of 1000 B, 40%, 40 B/s, less than a minute left" && seen.at(10).percent == 40);

    // Finished while the page is open.
    CHECK(ps3.view().message == onPs3);
    CHECK(ps3.view().rows.at(0).text == "Download again" && ps3.view().rows.at(0).detail == "1000 B");
    CHECK(ps3.view().rows.at(0).percent == -1);
    CHECK(ps3.view().cursor == 1);
    CHECK(ps3.view().cells.at(0).onThisPs3);
}

TEST(downloading_a_game_again_asks_before_it_replaces) {
    Ps3 ps3;
    start_alpha(ps3).download();
    ps3.press({Key::Back, Key::Back, Key::Ok});  // opened again
    CHECK(ps3.view().message == onPs3 && ps3.view().rows.at(0).text == "Download again");
    CHECK(label(ps3.view(), Key::Ok) == "Download");
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Nothing to download" && row(ps3.view(), "Replace").tick == rb::Tick::Off);
    ps3.go_to("Go back").press(Key::Ok);
    CHECK(ps3.view().title == "Alpha" && ps3.download().downloads.fetches.size() == 1);  // nothing was replaced
    ps3.press(Key::Ok).go_to("Replace").press(Key::Ok).go_to("Download 1 game").press(Key::Ok);
    CHECK(ps3.view().title == "Downloads");
    ps3.press(Key::Back);
    CHECK(ps3.view().rows.at(0).detail == "Waiting, 1000 B" && ps3.view().message.empty());
    ps3.press(Key::Ok).press(Key::Search).go_to("Remove it").press({Key::Ok, Key::Back});
    CHECK(ps3.view().message == onPs3);  // the old one is still there
}

TEST(a_removed_download_can_be_started_from_the_page_again) {
    Ps3 ps3;
    start_alpha(ps3).press(Key::Search).go_to("Remove it").press({Key::Ok, Key::Back});
    CHECK(ps3.view().message.empty());
    CHECK(ps3.view().rows.at(0).text == "Download" && ps3.view().rows.at(0).detail == "1000 B");
    CHECK(label(ps3.view(), Key::Ok) == "Download");
}

TEST(a_game_deleted_outside_the_app_can_be_downloaded_again) {
    for (const bool restart : {false, true}) {
        Ps3 ps3;
        start_alpha(ps3).download();
        ps3.files.files.erase(alphaFile);
        if (restart) ps3.start();
        else ps3.press({Key::Back, Key::Back, Key::Back});
        CHECK(ps3.view().title == "Platforms");
        ps3.open_platform("Super Nintendo");
        ps3.pass(2);
        CHECK(!ps3.view().cells.at(0).onThisPs3);
        ps3.press(Key::Ok);
        CHECK(ps3.view().rows.at(0).text == "Download" && ps3.view().message.empty());
    }
}

TEST(a_download_that_needs_attention_shows_on_the_page) {
    Ps3 ps3;
    ps3.downloads.refuses[rb::file_address(origin, 11, 111, "alpha.sfc")] = FetchEnd::Missing;
    start_alpha(ps3).download();
    ps3.press(Key::Back);
    CHECK(ps3.view().rows.at(0).detail == "No longer on the server, 1000 B");
    CHECK(ps3.view().rows.at(0).note == "Try again, or remove it from the list.");
    CHECK(label(ps3.view(), Key::Ok) == "Open Downloads");
}

TEST(packages_of_a_queued_game_cannot_be_changed_on_its_page) {
    Ps3 ps3;
    ps3.site.platforms = R"([{"id":1,"slug":"ps3","name":"PlayStation 3","rom_count":1}])";
    ps3.site.games = {{3, "Pack", "ps3", {{31, "base.pkg", 3000}, {32, "extra.pkg", 2000, "2026", "dlc"}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press(Key::Ok).go_to("extra.pkg").press(Key::Select);
    ps3.go_to("Download").press({Key::Ok, Key::Ok, Key::Back});
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::None && row(ps3.view(), "extra.pkg").tick == rb::Tick::None);
    CHECK(row(ps3.view(), "base.pkg").detail == "2.9 KB");
    CHECK(row(ps3.view(), "extra.pkg").detail == "Not in this download");
    ps3.go_to("extra.pkg").press(Key::Select);
    CHECK(label(ps3.view(), Key::Select).empty());

    ps3.download();  // and on a finished game the boxes are back
    CHECK(ps3.view().message == "This game is on this PS3. Install it from Package Manager on the home screen.");
    CHECK(row(ps3.view(), "extra.pkg").tick == rb::Tick::Off);
    ps3.press(Key::Select);
    CHECK(row(ps3.view(), "extra.pkg").tick == rb::Tick::On && ps3.view().rows.at(0).detail == "4.9 KB");
}

// ---- Licences

namespace {
const std::string packageFile = "/dev_hdd0/packages/base.pkg";
const std::string installIt = "This game is on this PS3. Install it from Package Manager on the home screen.";

// Pack, a PS3 game with a package and its licence, opened on its page.
Ps3& open_pack(Ps3& ps3) {
    ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, licencePath.substr(licencePath.rfind('/') + 1), 16}}}};
    ps3.serve();
    return ps3.start().open_platform("PlayStation 3").press(Key::Ok);
}
void put(Ps3& ps3, const std::string& path, const std::string& content) {
    ps3.files.files[path] = {content, content.size(), true};
}
}  // namespace

TEST(a_licence_is_downloaded_with_its_package) {
    Ps3 ps3;
    open_pack(ps3);
    CHECK(ps3.view().rows.size() == 3 && ps3.view().rows.at(0).text == "Download");
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::On && row(ps3.view(), ".rap").tick == rb::Tick::On);
    CHECK(row(ps3.view(), ".rap").detail == "16 B");
    ps3.press({Key::Ok, Key::Ok}).download();
    CHECK(ps3.files.files.contains(licencePath) && ps3.files.files.contains(packageFile));
    CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).text == "Pack");
    ps3.press(Key::Back);
    CHECK(ps3.view().message == installIt && ps3.view().rows.at(0).text == "Download again");
    CHECK(ps3.start().open_platform("PlayStation 3").press(Key::Ok).view().rows.at(0).text == "Download again");
}

TEST(only_the_licence_of_a_game_that_is_here) {
    Ps3 ps3;
    open_pack(ps3).go_to(".rap").press(Key::Select).go_to("Download").press({Key::Ok, Key::Ok}).download();
    CHECK(!ps3.files.files.contains(licencePath));
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);  // everything is ticked again
    CHECK(ps3.view().message == installIt && ps3.view().cells.at(0).onThisPs3);
    CHECK(ps3.view().rows.at(0).text == "Download the licence" && ps3.view().rows.at(0).detail == "16 B");
    CHECK(ps3.view().rows.at(1).text == "Download again" && label(ps3.view(), Key::Ok) == "Download");

    ps3.files.files.erase(data + "/reminded.txt");
    const std::string package = ps3.files.files.at(packageFile).data;
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Downloads" && ps3.view().rows.size() == 2);  // nothing was asked
    CHECK(ps3.view().rows.at(1).text == "Pack (licence)" && ps3.view().rows.at(1).detail == "Waiting, 16 B");
    ps3.press(Key::Back);
    CHECK(ps3.view().rows.at(0).text == "In your downloads" && row(ps3.view(), "base.pkg").detail == "Not in this download");
    ps3.download();
    CHECK(ps3.view().rows.at(0).text == "Download again" && ps3.view().message == installIt);
    CHECK(ps3.files.files.contains(licencePath) && ps3.files.files.at(packageFile).data == package);
    CHECK(ps3.downloads.fetches.size() == 2);
    ps3.press(Key::Downloads);
    CHECK(ps3.view().rows.at(0).text == "Pack" && ps3.view().bar == "2 ready");
    CHECK(ps3.view().rows.at(1).detail == "Licence ready, 16 B");
    CHECK(ps3.view().rows.at(1).note == "Once its package is installed, start the game from the home screen.");

    // Deleted outside the app.
    ps3.files.files.erase(licencePath);
    ps3.press({Key::Back, Key::Back, Key::Back}).open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().rows.at(0).text == "Download the licence");
}

TEST(only_the_licence_of_an_installed_game) {
    Ps3 ps3;
    open_pack(ps3).go_to("base.pkg").press(Key::Select);
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::Off);
    CHECK(ps3.view().rows.size() == 3 && ps3.view().rows.at(0).text == "Download the licence");
    ps3.go_to(".rap").press(Key::Select);
    CHECK(row(ps3.view(), ".rap").tick == rb::Tick::On && ps3.view().message == "At least one file has to stay.");
    ps3.go_to("Download the licence").press(Key::Ok).download();
    CHECK(ps3.view().title == "Downloads" && ps3.view().bar == "1 ready");
    CHECK(ps3.files.files.contains(licencePath) && !ps3.files.files.contains(packageFile));
    ps3.press(Key::Back);
    CHECK(ps3.view().message == "Its licence is already on this PS3." && !ps3.view().cells.at(0).onThisPs3);
    CHECK(ps3.view().rows.size() == 2);
    ps3.go_to("base.pkg").press(Key::Select);
    CHECK(ps3.view().rows.at(0).text == "Download" && ps3.view().message.empty());
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::On);
}

TEST(one_of_two_packages_with_its_licence_left_out) {
    Ps3 ps3;
    const std::string first = "UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP.rap", second = "UP0001-ABCD12345_00-0123456789ABCDEF.rap";
    ps3.site.games = {{31, "Pack", "ps3",
                       {{311, "base.pkg", 3000}, {312, "extra.pkg", 2000, "2026", "dlc"}, {313, first, 16}, {314, second, 16}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    for (const std::string& name : {std::string("base.pkg"), std::string("extra.pkg"), first, second})
        CHECK(row(ps3.view(), name).tick == rb::Tick::On);
    ps3.go_to("extra.pkg").press(Key::Select).go_to(second).press(Key::Select);
    CHECK(ps3.view().rows.at(0).detail == "2.9 KB");
    ps3.go_to("Download").press({Key::Ok, Key::Ok}).download();
    CHECK(ps3.view().bar == "1 ready" && ps3.downloads.fetches.size() == 2);
    const auto here = [&](const std::string& path) { return ps3.files.files.contains(path); };
    CHECK(here(packageFile) && here("/dev_hdd0/exdata/" + first));
    CHECK(!here("/dev_hdd0/packages/extra.pkg") && !here("/dev_hdd0/exdata/" + second));

    // The one left out isn't offered until it is ticked again, and then it comes alone.
    ps3.press(Key::Back);
    CHECK(ps3.view().rows.at(0).text == "Download again");
    ps3.go_to(second).press(Key::Select);
    CHECK(ps3.view().rows.at(0).text == "Download the licence" && ps3.view().rows.at(0).detail == "16 B");
    ps3.go_to("Download the licence").press(Key::Ok).download();
    CHECK(here("/dev_hdd0/exdata/" + second) && !here("/dev_hdd0/packages/extra.pkg") && ps3.downloads.fetches.size() == 3);
}

namespace {
// What the version before licences wrote after downloading a game of one package and one of two, without its last line.
const std::string oldQueue =
    "RomMBridge queue\t1\n"
    "paused\t0\t13275098041680500354\n"
    "\n"
    "item\t31\tPack\tps3\t/covers/31.png\tInstall it from Package Manager on the home screen.\t"
    "https://romm.example.com:443\t\t31\tready\tplaced\t0\t1\t0\t0\t1\t15205766915562972713\n"
    "file\tbase.pkg\troms/x\tgame\t2026-01-02\t\t\t/dev_hdd0/packages\tbase.pkg\t\t\t311\t3000\t3000\tpackage\t1\t0\n"
    "\n"
    "item\t32\tTwin\tps3\t/covers/32.png\tInstall it from Package Manager on the home screen.\t"
    "https://romm.example.com:443\t\t32\tready\tplaced\t0\t1\t0\t0\t2\t4004032907793862139\n"
    "file\tone.pkg\troms/x\tgame\t2026-01-02\t\t\t/dev_hdd0/packages\tone.pkg\t\t\t321\t2000\t2000\tpackage\t1\t0\n"
    "file\ttwo.pkg\troms/x\tdlc\t2026\t\t\t/dev_hdd0/packages\ttwo.pkg\t\t\t322\t1000\t1000\tpackage\t1\t0\n";
const std::string twinLicence = "UP0001-ABCD12345_00-0123456789ABCDEF.rap", thirdLicence = "UP0001-ABCD12345_00-ZZZZZZZZZZZZZZZZ.rap";
}  // namespace

TEST(licences_of_games_from_an_older_version) {
    Ps3 ps3;
    put(ps3, queueFile, oldQueue + "end\n");
    for (const char* name : {"base", "one", "two"}) put(ps3, "/dev_hdd0/packages/" + std::string(name) + ".pkg", name);
    ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, licencePath.substr(licencePath.rfind('/') + 1), 16}}},
                      {32, "Twin", "ps3", {{321, "one.pkg", 2000}, {322, "two.pkg", 1000, "2026", "dlc"},
                                           {323, twinLicence, 16}, {324, thirdLicence, 16}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().title == "Pack" && ps3.view().rows.at(0).text == "Download the licence");
    ps3.press(Key::Ok).download().press({Key::Back, Key::Back, Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Twin" && ps3.view().rows.at(0).text == "Download the licence");
    CHECK(ps3.view().rows.at(0).detail == "32 B");
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().bar == "4 ready" && ps3.downloads.fetches.size() == 3);
    for (const std::string& path : {licencePath, "/dev_hdd0/exdata/" + twinLicence, "/dev_hdd0/exdata/" + thirdLicence})
        CHECK(ps3.files.files.contains(path));
    for (const char* name : {"base", "one", "two"})
        CHECK(ps3.files.files.at("/dev_hdd0/packages/" + std::string(name) + ".pkg").data == name);
    CHECK(ps3.files.files.at(queueFile).data.starts_with(oldQueue));  // both are as they were
}

TEST(trying_again_never_adds_a_package_that_was_left_out) {
    // The licence goes from the server, or comes back with a new number.
    for (const bool back : {false, true}) {
        Ps3 ps3;
        const std::string name = licencePath.substr(licencePath.rfind('/') + 1);
        ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, "extra.pkg", 2000, "2026", "dlc"}, {313, name, 16}}}};
        ps3.serve();
        ps3.downloads.refuses[rb::file_address(origin, 31, 313, name)] = FetchEnd::Missing;
        ps3.start().open_platform("PlayStation 3").press(Key::Ok).go_to("extra.pkg").press(Key::Select);
        ps3.go_to("Download").press({Key::Ok, Key::Ok}).download();
        CHECK(ps3.view().rows.at(0).detail == "Licence: No longer on the server, 2.9 KB");
        ps3.site.games.at(0).files.pop_back();
        if (back) ps3.site.games.at(0).files.push_back({399, name, 16});
        ps3.serve();
        ps3.press(Key::Ok).download();
        CHECK(ps3.view().bar == "1 ready" && ps3.files.files.contains(packageFile));
        CHECK(!ps3.files.files.contains("/dev_hdd0/packages/extra.pkg"));
        CHECK(ps3.files.files.contains(licencePath) == back);
    }
}

TEST(trying_again_tells_packages_of_one_name_apart) {
    Ps3 ps3;
    const std::string name = licencePath.substr(licencePath.rfind('/') + 1);
    ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000, "2026", "game", "roms/x/31/a"},
                                           {312, "base.pkg", 2000, "2026", "game", "roms/x/31/b"},
                                           {313, name, 16}}}};
    ps3.serve();
    ps3.downloads.refuses[rb::file_address(origin, 31, 313, name)] = FetchEnd::Missing;
    ps3.start().open_platform("PlayStation 3").press(Key::Ok).go_to("base (2).pkg").press(Key::Select);
    ps3.go_to("Download").press({Key::Ok, Key::Ok}).download();
    CHECK(ps3.view().rows.at(0).detail == "Licence: No longer on the server, 2.9 KB");
    ps3.site.games.at(0).files.pop_back();
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().bar == "1 ready" && ps3.files.files.at(packageFile).data.size() == 3000);
    CHECK(!ps3.files.files.contains("/dev_hdd0/packages/base (2).pkg"));
}

TEST(a_licence_that_came_while_the_page_was_open) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3);
    CHECK(ps3.view().rows.at(0).text == "Download the licence");
    put(ps3, licencePath, foreignKey);
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Pack" && ps3.view().message == "Its licence is already on this PS3.");
    CHECK(ps3.view().rows.at(0).text == "Download again" && ps3.download().downloads.fetches.empty());
    CHECK(ps3.files.files.at(licencePath).data == foreignKey);
}

TEST(two_games_with_the_same_licence) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    put(ps3, "/dev_hdd0/packages/other.pkg", "old");
    const std::string name = licencePath.substr(licencePath.rfind('/') + 1);
    ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, name, 16}}},
                      {32, "Pack two", "ps3", {{321, "other.pkg", 3000}, {322, name, 16}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press({Key::Ok, Key::Ok}).download();
    ps3.press({Key::Back, Key::Back, Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Pack two" && ps3.view().rows.at(0).text == "Download again");
}

TEST(removing_a_licence_names_it) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3).press({Key::Ok, Key::Search});
    CHECK(ps3.view().title == "Remove Pack (licence)?");
}

TEST(the_cursor_stays_when_the_licence_row_goes) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3).go_to("base.pkg");
    const auto on = [&] { return ps3.view().rows.at(static_cast<size_t>(ps3.view().cursor)).text; };
    ps3.press(Key::Select);
    CHECK(on() == "base.pkg" && ps3.view().rows.size() == 3);
    ps3.press(Key::Select);
    CHECK(on() == "base.pkg" && ps3.view().rows.size() == 4);
}

TEST(the_page_never_looks_at_the_drive_itself) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3);
    const int calls = ps3.files.calls;
    ++ps3.clock;
    ps3.app->tick();
    for (const Key key : {Key::Down, Key::Down, Key::Select, Key::Select, Key::Left, Key::Ok}) ps3.app->key(key);
    (void)ps3.view();
    CHECK(ps3.files.calls == calls);
}

TEST(a_failed_licence_never_brings_its_package) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3);
    const std::string name = licencePath.substr(licencePath.rfind('/') + 1);
    ps3.downloads.refuses[rb::file_address(origin, 31, 312, name)] = FetchEnd::Missing;
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().rows.at(0).detail == "Licence: No longer on the server, 16 B");
    // Once more, then without it on the server, then with a new number there.
    const std::vector<GameFile> all = ps3.site.games.at(0).files;
    ps3.press(Key::Ok).download();
    ps3.site.games.at(0).files.pop_back();
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().bar == "1 needs attention" && ps3.view().title == "Downloads");
    ps3.site.games.at(0).files = {all[0], {399, name, 16}};
    ps3.serve();
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).detail == "Licence ready, 16 B");
    CHECK(ps3.files.files.contains(licencePath) && ps3.files.files.at(packageFile).data == "old");
}

// ---- Starting downloads

TEST(the_first_batch_reminds_of_the_automatic_power_off) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Select, Key::Downloads});
    CHECK(has(ps3.view().message, "automatic power-off"));
    CHECK(has(ps3.view().message, "open"));
    ps3.press(Key::Back);
    CHECK(ps3.view().cells.at(0).selected);  // nothing was lost
    ps3.press(Key::Downloads);
    CHECK(has(ps3.view().message, "automatic power-off"));
    ps3.go_to("Download 1 game").press(Key::Ok);
    CHECK(ps3.view().title == "Downloads");
    ps3.press(Key::Back);
    CHECK(!ps3.view().cells.at(0).selected);

    ps3.start().open_platform("Super Nintendo").press({Key::Right, Key::Select, Key::Downloads});  // also after a restart
    CHECK(!has(ps3.view().message, "power-off"));
    CHECK(has(row(ps3.view(), "Download").text, "1 game"));
}

TEST(one_game_without_questions_starts_at_once) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Ok});
    CHECK(has(ps3.view().message, "automatic power-off"));  // only the very first time
    ps3.press(Key::Ok).download();
    ps3.press({Key::Back, Key::Back, Key::Right, Key::Ok, Key::Ok});
    CHECK(ps3.view().title == "Downloads");
    CHECK(ps3.view().rows.size() == 2);
    ps3.download();
    CHECK(ps3.view().bar == "2 ready");
    ps3.press({Key::Back, Key::Back});
    CHECK(ps3.view().cells.at(1).onThisPs3);
}

TEST(the_summary_asks_once) {
    Ps3 ps3;
    ps3.files.space = 10 * GB;
    ps3.site.games = {{1, "Fits", "snes", {{10, "fits.sfc", 2 * GB}}},
                      {2, "Here", "snes", {{20, "here.sfc", GB}}},
                      {3, "Huge", "snes", {{30, "huge.sfc", 50 * GB}}},
                      {4, "Notes", "snes", {{40, "notes.txt", 5}}},
                      {5, "Twin A", "snes", {{50, "twin.sfc", 5}}},
                      {6, "Twin B", "snes", {{60, "twin.sfc", 5}}}};
    ps3.files.files["/dev_hdd0/ROMS/snes/here.sfc"] = {"old", 3, true};
    ps3.start().open_platform("Super Nintendo");
    for (int i = 0; i < 6; ++i) ps3.press({Key::Select, Key::Right});
    ps3.press(Key::Downloads);
    const std::string text = all_text(ps3.view());
    const auto under = [](const std::string& all, const std::string& heading, const std::string& name) {
        const size_t at = all.find(heading);
        return at != all.npos && all.find(name, at) != all.npos;
    };
    CHECK(row(ps3.view(), "Download 2 games").text == "Download 2 games, 2 GB");
    CHECK(row(ps3.view(), "Replace").tick == rb::Tick::Off);
    CHECK(under(text, "Already on this PS3", "Here"));
    CHECK(under(text, "Not enough space", "Huge"));
    CHECK(under(text, "Can't be downloaded", "Notes|This file type can't be downloaded"));
    CHECK(under(text, "Same file name as another game", "Twin B"));
    ps3.press({Key::Right, Key::Right});  // further down
    CHECK(under(text + all_text(ps3.view()), "These fit", "Fits|2 GB"));

    ps3.go_to("Replace").press(Key::Ok);
    CHECK(row(ps3.view(), "Replace").tick == rb::Tick::On);
    CHECK(row(ps3.view(), "Download 3 games").text == "Download 3 games, 3 GB");
    CHECK(ps3.view().rows.at(static_cast<size_t>(ps3.view().cursor)).tick == rb::Tick::On);  // the cursor stayed on it
    CHECK(row(ps3.view(), "Here").detail == "Replaces the one on this PS3");
    ps3.press(Key::Ok);
    ps3.go_to("Download 2 games").press(Key::Ok);
    CHECK(ps3.view().title == "Downloads");
    CHECK(ps3.view().rows.size() == 2);
    CHECK(ps3.view().rows.at(0).text == "Fits" && ps3.view().rows.at(1).text == "Twin A");

    ps3.press({Key::Back, Key::Left, Key::Left, Key::Left, Key::Left, Key::Left, Key::Left, Key::Select, Key::Downloads});
    CHECK(has(ps3.view().title, "Nothing to download"));
    CHECK(under(all_text(ps3.view()), "Already in your downloads", "Fits"));
    CHECK(ps3.press(Key::Ok).view().cells.size() == 6);  // Go back is the only choice
}

TEST(a_batch_starts_in_the_order_of_the_list) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Right, Key::Select, Key::Left, Key::Select, Key::Downloads, Key::Ok});
    CHECK(ps3.view().rows.at(0).text == "Alpha" && ps3.view().rows.at(1).text == "Beta");
}

// ---- Downloads

namespace {
// Starts all games of the platform. The view is the Downloads page.
Ps3& start_all(Ps3& ps3) {
    ps3.start().open_platform("Super Nintendo");
    for (size_t i = 0; i < ps3.site.games.size(); ++i) ps3.press({Key::Select, Key::Right});
    ps3.press({Key::Downloads, Key::Ok});
    CHECK(ps3.view().title == "Downloads");
    return ps3;
}
}  // namespace

TEST(the_queue_never_waits_for_a_key) {
    Ps3 ps3;
    ps3.site.games = many_games(12);
    ps3.serve();
    ps3.downloads.refuses[rb::file_address(origin, 100, 1000, "Game 100.sfc")] = FetchEnd::Missing;
    ps3.downloads.refuses[rb::file_address(origin, 105, 1005, "Game 105.sfc")] = FetchEnd::Changed;
    ps3.downloads.next = {FetchEnd::Offline, FetchEnd::BadCertificate};
    std::set<std::string> messages;
    start_all(ps3);
    ps3.onWait = [&] {
        messages.insert(ps3.view().message);
        CHECK(ps3.view().title == "Downloads");
    };
    ps3.download();  // one call and no key
    CHECK(ps3.view().bar == "10 ready, 2 need attention");
    CHECK(messages.contains("Waiting for the network"));
    CHECK(row(ps3.view(), "Game 100").detail == "No longer on the server, 1000 B");
    CHECK(!row(ps3.view(), "Game 100").note.empty());
    CHECK(row(ps3.view(), "Game 101").detail ==
          "Size checked; RomM has no checksum for this game, 1000 B");
    CHECK(has(row(ps3.view(), "Game 101").note, "Open it from your emulator"));
    CHECK(ps3.view().message.empty());
}

TEST(progress) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000}}}};
    ps3.serve();
    start_all(ps3);
    CHECK(ps3.view().bar == "1 to go");
    std::vector<Row> rows;
    ps3.downloads.beforeSink = [&](size_t) {
        ++ps3.clock;
        ps3.app->tick();
        rows.push_back(ps3.view().rows.at(0));
    };
    ps3.download();
    CHECK(rows.size() == 25);
    CHECK(rows.at(10).percent == 40);
    CHECK(rows.at(10).detail == "400 of 1000 B, 40%, 40 B/s, less than a minute left");
    CHECK(ps3.view().rows.at(0).percent == -1);
}

TEST(every_download_shows_its_size) {
    rb::Item item;
    item.total = 29 * GB / 10;
    const auto text = [&](rb::State state, uint64_t done, const std::string& reason = "", uint64_t speed = 0) {
        item.state = state;
        item.done = done;
        item.reason = reason;
        return rb::item_row(item, speed).detail;
    };
    using rb::State;
    const uint64_t part = 11 * GB / 10;
    CHECK(text(State::Downloading, part, "", 8600000) == "1.1 of 2.9 GB, 37%, 8.2 MB/s, 3 min left");
    CHECK(text(State::Downloading, part) == "1.1 of 2.9 GB, 37%");
    CHECK(text(State::Downloading, 5 << 20) == "0 of 2.9 GB, 0%");  // one unit, the total's
    CHECK(text(State::Waiting, 0) == "Waiting, 2.9 GB");
    CHECK(text(State::Waiting, part) == "Waiting, 1.1 of 2.9 GB");
    CHECK(text(State::Waiting, part, "The server is busy") == "The server is busy, 1.1 of 2.9 GB");
    item.origin = "https://192.0.2.7:443";  // that advice is two sentences
    CHECK(has(text(State::Waiting, 0, rb::badCertificate), "IP addresses. 2.9 GB"));
    CHECK(text(State::Paused, 0) == "Paused, 2.9 GB");
    CHECK(text(State::Paused, part) == "Paused, 1.1 of 2.9 GB, 37%");
    CHECK(text(State::Checking, item.total) == "Checking, 2.9 GB");
    CHECK(text(State::Ready, item.total) == "Ready, 2.9 GB");
    item.sizeOnly = true;
    CHECK(text(State::Ready, item.total) == "Size checked; RomM has no checksum for this game, 2.9 GB");
    CHECK(text(State::NeedsAttention, 0, "Not enough space") == "Not enough space, 2.9 GB");
    CHECK(text(State::NeedsAttention, part, "Not enough space") == "Not enough space, 1.1 of 2.9 GB");

    // An unknown size is left out.
    item = {};
    CHECK(text(State::Waiting, 0) == "Waiting");
    CHECK(text(State::Paused, 0) == "Paused");
    CHECK(text(State::Checking, 0) == "Checking");
    CHECK(text(State::Ready, 0) == "Ready");
    CHECK(text(State::Downloading, 0) == "0%");
    CHECK(text(State::NeedsAttention, 0, "Not enough space") == "Not enough space");
}

TEST(a_game_of_several_files_shows_their_total) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "a.sfc", GB}, {112, "b.sfc", GB / 2}}}};
    ps3.serve();
    start_all(ps3);
    CHECK(ps3.view().rows.at(0).detail == "Waiting, 1.5 GB");
}

TEST(a_ps1_chd_game_says_why_it_cannot_be_downloaded) {
    const std::string why = "The PS3 can't play CHD files. This game needs to be .bin and .cue.";
    Ps3 ps3;
    ps3.site.platforms = R"([{"id":5,"slug":"psx","name":"PlayStation","rom_count":1}])";
    ps3.site.games = {{1, "Disc", "psx", {{10, "disc.chd", 1000}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation");
    CHECK(ps3.view().cells.at(0).size == "Can't be downloaded");
    ps3.press(Key::Ok);
    CHECK(row(ps3.view(), "disc.chd").detail == why);
    ps3.press({Key::Back, Key::Select, Key::Downloads});
    CHECK(row(ps3.view(), "Disc").detail == why);
}

TEST(back_never_stops_a_download) {
    Ps3 ps3;
    start_all(ps3);
    bool pressed = false;
    ps3.downloads.beforeSink = [&](size_t sent) {
        if (pressed || sent < 400) return;
        pressed = true;
        for (int i = 0; i < 6; ++i) ps3.app->key(Key::Back);
        CHECK(ps3.view().title == "Platforms");
    };
    ps3.download();
    CHECK(pressed);
    CHECK(ps3.downloads.fetches.size() == 2);  // no download was interrupted
    ps3.press(Key::Downloads);
    CHECK(ps3.view().bar == "2 ready");
}

TEST(pause_and_resume_one) {
    Ps3 ps3;
    start_all(ps3);
    CHECK(label(ps3.view(), Key::Ok) == "Pause");
    ps3.press(Key::Ok);
    CHECK(has(row(ps3.view(), "Alpha").detail, "Paused"));
    CHECK(label(ps3.view(), Key::Ok) == "Resume");
    ps3.download();
    CHECK(ps3.view().bar == "1 ready, 1 paused");
    CHECK(has(row(ps3.view(), "Beta").detail, "checksum"));
    ps3.start().press(Key::Downloads);
    CHECK(has(row(ps3.view(), "Alpha").detail, "Paused"));  // after a restart
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().bar == "2 ready");
}

TEST(pause_and_resume_all) {
    Ps3 ps3;
    ps3.site.games = many_games(3);
    ps3.serve();
    start_all(ps3);
    CHECK(label(ps3.view(), Key::Select) == "Pause all");
    ps3.press(Key::Select);
    CHECK(ps3.view().bar == "3 paused");
    CHECK(label(ps3.view(), Key::Select) == "Resume all");
    ps3.download();
    CHECK(ps3.downloads.fetches.empty());

    ps3.press({Key::Down, Key::Ok}).download();  // only the second one
    CHECK(ps3.view().bar == "1 ready, 2 paused");
    CHECK(has(row(ps3.view(), "Game 101").detail, "checksum"));

    ps3.press(Key::Select).download();  // both were paused one by one now, and still all resume
    CHECK(ps3.view().bar == "3 ready");
    CHECK(label(ps3.view(), Key::Select).empty());
}

TEST(pause_all_ends_with_its_last_download) {
    for (const bool restart : {false, true}) {
        Ps3 ps3;
        start_all(ps3).press(Key::Select);
        for (int i = 0; i < 2; ++i) ps3.press(Key::Search).go_to("Remove it").press(Key::Ok);
        CHECK(ps3.view().rows.empty());
        ps3.download();
        if (restart) ps3.start().open_platform("Super Nintendo");
        else ps3.press(Key::Back);
        ps3.press({Key::Select, Key::Downloads, Key::Ok});
        CHECK(ps3.view().bar == "1 to go" && ps3.view().message.empty());
        CHECK(ps3.download().view().bar == "1 ready");
    }
}

TEST(try_again_after_pause_all_lost_its_downloads) {
    Ps3 ps3;
    ps3.downloads.refuses[rb::file_address(origin, 11, 111, "alpha.sfc")] = FetchEnd::Missing;
    start_all(ps3).press({Key::Down, Key::Ok}).download();
    CHECK(ps3.view().bar == "1 needs attention, 1 paused");
    ps3.press({Key::Ok, Key::Select}).press(Key::Search).go_to("Remove it").press(Key::Ok);
    CHECK(ps3.view().bar == "1 needs attention");
    ps3.downloads.refuses.clear();
    CHECK(ps3.press(Key::Ok).download().view().bar == "1 ready");
}

TEST(new_downloads_join_the_paused_ones) {
    Ps3 ps3;
    start_all(ps3).press(Key::Select);
    CHECK(ps3.view().message.empty());
    ps3.site.games.push_back({13, "Gamma", "snes", {{131, "gamma.sfc", 1000}}});
    ps3.serve();
    ps3.press({Key::Back, Key::Back}).open_platform("Super Nintendo");
    ps3.press({Key::Right, Key::Right, Key::Select, Key::Downloads, Key::Ok});
    CHECK(ps3.view().bar == "3 paused");
    CHECK(has(ps3.view().message, "new ones are paused too"));
    ps3.press(Key::Select);
    CHECK(ps3.view().message.empty());
    CHECK(ps3.download().view().bar == "3 ready");
}

TEST(remove_asks_before_it_deletes) {
    Ps3 ps3;
    start_all(ps3).press(Key::Search);
    CHECK(has(ps3.view().title, "Alpha"));
    ps3.press(Key::Ok);  // Keep
    CHECK(ps3.view().rows.size() == 2);
    ps3.press(Key::Search).go_to("Remove").press(Key::Ok);
    CHECK(ps3.view().rows.size() == 1);
    ps3.download();
    CHECK(ps3.view().bar == "1 ready");
    ps3.press(Key::Search);  // a finished game only leaves the list
    CHECK(ps3.view().title == "Downloads" && ps3.view().rows.empty());
    ps3.download();
    CHECK(ps3.files.files.contains("/dev_hdd0/ROMS/snes/beta.sfc"));
    CHECK(has(ps3.view().message, "No downloads"));
}

TEST(retry_gets_fresh_details_when_the_game_changed) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.site.games.at(0).files.at(0) = {111, "alpha.sfc", 1500, "2026-02-02"};
    ps3.serve();
    ps3.download();
    CHECK(row(ps3.view(), "Alpha").detail == "It changed on the server, 1000 B");
    CHECK(label(ps3.view(), Key::Ok) == "Try again");
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().bar == "1 ready");
    CHECK(ps3.files.files["/dev_hdd0/ROMS/snes/alpha.sfc"].data.size() == 1500);
}

TEST(retry_twice_is_the_same_as_once) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.site.games.at(0).files.at(0) = {111, "alpha.sfc", 1500, "2026-02-02"};
    ps3.serve();
    ps3.download();
    ps3.app->key(Key::Ok);
    ps3.app->key(Key::Ok);  // before the server has answered
    CHECK(has(ps3.view().message, "Asking the server"));
    ps3.settle();
    CHECK(ps3.view().title == "Downloads" && ps3.view().bar == "1 to go" && ps3.view().message.empty());
}

TEST(a_failed_retry_does_not_leave_its_message) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    ps3.downloads.refuses[rb::file_address(origin, 11, 111, "alpha.sfc")] = FetchEnd::Missing;
    start_all(ps3).download();
    ps3.files.before = [](std::string_view name, const std::string&) {
        if (name == "free_bytes") throw std::bad_alloc();
    };
    CHECK(has(ps3.press(Key::Ok).view().message, "out of memory"));
}

TEST(retry_keeps_what_arrived_when_the_game_is_the_same) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.downloads.dropAfter = 400;
    ps3.downloads.onFetch = [&] {
        if (ps3.downloads.fetches.size() == 2) ps3.downloads.next = {FetchEnd::Missing};
    };
    ps3.download();
    CHECK(row(ps3.view(), "Alpha").detail == "No longer on the server, 400 of 1000 B");
    ps3.downloads.dropAfter = 0;
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().bar == "1 ready");
    CHECK(ps3.downloads.fetches.back().offset == 400);

    // Without the server it is only put back in the queue.
    Ps3 other;
    other.site.games.resize(1);
    other.downloads.refuses[rb::file_address(origin, 11, 111, "alpha.sfc")] = FetchEnd::Missing;
    start_all(other).download();
    other.site.nets["https://"] = rb::Net::Offline;
    CHECK(other.press(Key::Ok).view().bar == "1 to go");
}

TEST(retry_offers_to_replace_a_game_that_is_there) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.files.files["/dev_hdd0/ROMS/snes/alpha.sfc"] = {"old", 3, true};
    ps3.download();
    CHECK(row(ps3.view(), "Alpha").detail == "Already on this PS3, 1000 B");
    ps3.press(Key::Ok).go_to("Replace").press(Key::Ok).go_to("Download 1 game").press(Key::Ok).download();
    CHECK(ps3.view().bar == "1 ready");
    CHECK(ps3.files.files["/dev_hdd0/ROMS/snes/alpha.sfc"].data.size() == 1000);
}

TEST(signed_out_shows_pairing_and_keeps_the_queue) {
    for (const bool browsing : {true, false}) {
        Ps3 ps3;
        start_all(ps3);
        if (browsing) {
            ps3.site.replies["/api/roms?"] = {401, ""};
            ps3.press({Key::Back, Key::Back, Key::Ok});
        } else {
            ps3.downloads.next = {FetchEnd::Unauthorized};
            ps3.download();
        }
        CHECK(has(ps3.view().title, "Sign in"));
        CHECK(has(all_text(ps3.view()), "ABCD2345"));
        CHECK(has(ps3.view().bar, "Your downloads are kept"));
        ps3.press(Key::Downloads);
        CHECK(ps3.view().rows.size() == 2 && ps3.view().bar == "2 to go");
        ps3.press({Key::Back, Key::Back});
        CHECK(has(ps3.view().title, "RomM server"));  // it doesn't come back by itself
        ps3.download();
        CHECK(has(ps3.view().title, "RomM server"));

        ps3.site.replies.clear();
        ps3.site.polls = {"approved"};
        ps3.pair_with("romm.example.com").pass(5);
        CHECK(ps3.view().title == "Platforms");
        ps3.pass(2);
        CHECK(ps3.view().title == "Platforms");
        ps3.download().press(Key::Downloads);
        CHECK(ps3.view().bar == "2 ready");
        CHECK(browsing || ps3.downloads.fetches.back().bearer == newToken);
    }
}

TEST(a_failed_connection_does_not_replace_an_open_question) {
    Ps3 ps3;
    start_all(ps3).press({Key::Back, Key::Back, Key::Select}).go_to("Disconnect").press(Key::Ok);
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.press(Key::Ok);
    ps3.app->text("new.example.com");
    Held held(ps3);
    ps3.app->key(Key::Downloads);
    ps3.app->key(Key::Search);
    CHECK(ps3.view().title == "Remove Alpha?");
    held.release();
    CHECK(ps3.view().title == "Remove Alpha?");
    ps3.press({Key::Down, Key::Ok});  // Remove it
    CHECK(ps3.site.count("http://") == 0);
    CHECK(ps3.view().title == "Use HTTP?");  // only now, with the cursor on the safe answer
    CHECK(ps3.view().cursor == 0);
    ps3.press(Key::Ok);
    CHECK(ps3.site.count("http://") == 0);
    CHECK(ps3.view().title == "Downloads");
    CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).text == "Beta");
}

TEST(a_refused_sign_in_does_not_replace_an_open_question) {
    {
        Ps3 ps3;
        start_all(ps3).press({Key::Back, Key::Back});
        ps3.site.replies["/api/roms?"] = {401, ""};
        ps3.app->key(Key::Ok);
        Held held(ps3);
        ps3.app->key(Key::Downloads);
        ps3.app->key(Key::Search);
        held.release();
        CHECK(ps3.view().title == "Remove Alpha?");
        ps3.press({Key::Down, Key::Ok});
        CHECK(has(ps3.view().title, "Sign in"));
        CHECK(ps3.press(Key::Downloads).view().rows.size() == 1);
    }
    {
        Ps3 ps3;  // the same when a download was refused
        ps3.downloads.next = {FetchEnd::Unauthorized};
        start_all(ps3).press(Key::Search).download();
        CHECK(ps3.view().title == "Remove Alpha?");
        CHECK(has(ps3.press(Key::Back).pass(1).view().title, "Sign in"));
    }
}

TEST(long_lists_come_in_parts) {
    Ps3 ps3;
    ps3.site.games = many_games(20);
    start_all(ps3);
    CHECK(ps3.view().rows.size() == rb::rowsShown && ps3.view().first == 0 && ps3.view().total == 20);
    ps3.press(Key::Right);
    CHECK(ps3.view().first == rb::rowsShown && ps3.view().rows.size() == 20 - rb::rowsShown);
    CHECK(ps3.view().rows.at(static_cast<size_t>(ps3.view().cursor)).text == "Game 112");
    ps3.press({Key::Right, Key::Down});
    CHECK(ps3.view().rows.at(static_cast<size_t>(ps3.view().cursor)).text == "Game 119");
}

// ---- Threads

TEST(keys_and_views_never_wait_for_the_server) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Select, Key::Back});
    ps3.app->key(Key::Ok);
    std::thread jobs;
    {
        std::unique_lock lock(ps3.site.mutex);
        ps3.site.hold = true;
        jobs = std::thread([&] { ps3.app->work(Worker::Jobs); });
        ps3.site.changed.wait(lock, [&] { return ps3.site.held == 1; });
    }
    // This would never end if one of them waited.
    CHECK(has(ps3.view().message, "Loading"));
    ps3.app->tick();
    ps3.app->key(Key::Downloads);
    CHECK(ps3.view().title == "Downloads");
    ps3.app->key(Key::Back);
    ps3.app->key(Key::Back);
    CHECK(ps3.view().title == "Platforms");
    {
        const std::lock_guard lock(ps3.site.mutex);
        ps3.site.hold = false;
        ps3.site.changed.notify_all();
    }
    jobs.join();
    ps3.settle();
    CHECK(ps3.view().title == "Platforms" && ps3.view().rows.size() == 5);  // the late answer changed nothing
}

TEST(all_threads_together) {
    Ps3 ps3;
    ps3.site.games = many_games(40);
    ps3.serve();
    ps3.start();
    std::atomic<bool> over = false;
    std::vector<std::thread> threads;
    for (const Worker worker : {Worker::Jobs, Worker::Covers, Worker::Downloads})
        threads.emplace_back([&, worker] {
            while (!over)
                if (!ps3.app->work(worker)) std::this_thread::yield();
        });
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    const auto until = [&](auto ready) {
        for (;;) {
            ++ps3.clock;
            ps3.app->tick();
            const View view = ps3.app->view();
            for (const Cell& cell : view.cells)
                if (cell.coverReady) (void)ps3.app->cover(cell.cover);
            if (ready(view)) return;
            if (std::chrono::steady_clock::now() > give_up) {
                CHECK(!"it took too long");
                return;
            }
            std::this_thread::yield();
        }
    };
    ps3.app->key(Key::Ok);
    until([](const View& view) { return view.cells.size() == 24; });
    for (int i = 0; i < 24; ++i) {
        ps3.app->key(Key::Select);
        if (i < 23) ps3.app->key(Key::Right);
    }
    ps3.app->key(Key::Downloads);
    until([](const View& view) { return view.title == "Ready to download"; });
    ps3.app->key(Key::Ok);
    ps3.app->key(Key::Select);  // pause all and resume all, while it works
    ps3.app->key(Key::Select);
    until([](const View& view) { return view.bar == "24 ready"; });
    ps3.app->stop();
    over = true;
    for (std::thread& thread : threads) thread.join();
}

TEST(a_job_without_enough_memory_can_be_tried_again) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press(Key::Select);
    ps3.files.before = [](std::string_view name, const std::string&) {
        if (name == "free_bytes") throw std::bad_alloc();
    };
    ps3.press(Key::Downloads);
    CHECK(has(ps3.view().message, "out of memory"));
    ps3.files.before = nullptr;
    CHECK(ps3.press(Key::Downloads).view().title == "Ready to download");
}

TEST(network_back_reaches_the_queue) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.downloads.next = {5, FetchEnd::Offline};
    int waited = 0;
    ps3.onWait = [&] {
        if (++waited == 80) ps3.app->network_back();
    };
    ps3.app->work(Worker::Downloads);
    CHECK(waited == 80 && ps3.downloads.fetches.size() == 6);
}

TEST(view_says_when_it_waits_for_an_answer) {
    Ps3 ps3;
    ps3.start();
    CHECK(!ps3.view().waiting);
    ps3.go_to("Super Nintendo").app->key(Key::Ok);
    CHECK(ps3.view().waiting && has(ps3.view().message, "Loading"));
    ps3.app->key(Key::Downloads);
    CHECK(!ps3.view().waiting);  // another screen is on top
    ps3.app->key(Key::Back);
    CHECK(ps3.view().waiting);
    CHECK(!ps3.settle().view().waiting);
}

TEST(stop_ends_a_download_and_keeps_it) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.downloads.beforeSink = [&](size_t sent) {
        if (sent == 400) ps3.app->stop();
    };
    ps3.app->work(Worker::Downloads);
    CHECK(!ps3.app->work(Worker::Downloads));
    ps3.downloads.beforeSink = nullptr;
    ps3.clock += 100;
    ps3.start().download().press(Key::Downloads);
    CHECK(ps3.view().bar == "1 ready");
    CHECK(ps3.downloads.fetches.size() == 2 && ps3.downloads.fetches.back().offset >= 400);
}

TEST(without_locks_the_app_only_says_so) {
    Ps3 ps3;
    rb::Lock::failForTest = true;
    ps3.start();
    rb::Lock::failForTest = false;
    ps3.press({Key::Ok, Key::Downloads, Key::Back}).download();
    CHECK(has(ps3.view().message, "Close RomMBridge and start it again"));
    CHECK(ps3.site.asked.empty());
}

TEST(pair_browse_and_download_from_the_python_server) {
    const char* port = std::getenv("RB_PORT_MAIN");
    CHECK(port != nullptr);
    if (!port) return;
    MemoryFiles files;
    uint64_t clock = 1000;
    App app({files, [] { return rb::curl_http(""); }, [&] { return clock; },
             [&](int seconds) { clock += static_cast<uint64_t>(seconds); }, {9}});
    const auto settle = [&] {
        while (app.work(Worker::Jobs) || app.work(Worker::Covers)) {}
        ++clock;
        app.tick();
    };
    app.key(Key::Ok);
    app.text(std::string("http://127.0.0.1:") + port);
    for (int i = 0; i < 15; ++i) settle();  // pending once, then approved
    CHECK(app.view().title == "Platforms");
    app.key(Key::Down);
    app.key(Key::Ok);
    settle();
    CHECK(app.view().cells.size() == 1 && app.view().cells.at(0).coverReady);
    app.key(Key::Ok);
    app.key(Key::Ok);
    settle();
    app.key(Key::Ok);
    app.work(Worker::Downloads);
    settle();
    CHECK(app.view().bar == "1 ready");
    CHECK(files.files["/dev_hdd0/ROMS/snes/small.sfc"].data.size() == 512);
}

TEST_MAIN
