// A RomM server and a PS3 in memory, with the real App, for app_test.cpp and preview.cpp.
#pragma once
#include "../core/source/lock.hpp"
#include "../core/source/text.hpp"
#include "check.hpp"
#include "memory_files.hpp"
#include "queue_tools.hpp"
#include "rb/app.hpp"
#include "rb/url.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>

using rb::App;
using rb::Cell;
using rb::Key;
using rb::Kind;
using rb::Row;
using rb::RowKind;
using rb::Tile;
using rb::View;
using rb::Worker;

inline constexpr uint64_t GB = 1ull << 30;
inline const std::string origin = "https://romm.example.com:443";
inline const std::string deviceCode = "secret-device-code", newToken = "rmm_new-token", oldToken = "rmm_old-token";
inline const std::string certificateText = "Check the PS3's date and time, then the server's certificate";

inline bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

struct GameFile {
    int id;
    std::string name;
    uint64_t size;
    std::string updated = "2026-01-02", category = "game", folder = "roms/x";
    bool missing = false;
};
struct Game {
    int id;
    std::string name, slug;
    std::vector<GameFile> files;
    bool cover = true;
    std::string fsName = "x";  // its file or folder on the server
    bool webpCover = false;  // of a RomM that converts its covers
    std::string changed = "2026-01-02T03:04:05+00:00";  // its updated_at
    std::vector<std::string> genres = {}, regions = {};
    std::string players = {};
    bool favourite = false;
    std::string titleId = {};  // empty: RomM knows none
    std::vector<std::string> collections = {}, smartCollections = {};  // the numbers of those that have it
    std::string about = {};  // JSON: its summary and metadatum
};

// An icon file that holds only this PNG.
inline std::string an_ico(const std::string& png) {
    std::string size;
    for (const int shift : {0, 8, 16, 24}) size += static_cast<char>(png.size() >> shift & 255);
    return std::string("\0\0\1\0\1\0\0\0\0\0\1\0\x20\0", 14) + size + std::string("\x16\0\0\0", 4) + png;
}
inline const std::string smallPng = std::string("\x89PNG\r\n\x1a\n", 8) + "a picture";

// A RomM server in memory, for all threads.
struct Site {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<rb::Request> asked;
    std::map<std::string, rb::Net> nets;       // by the start of the address, for what doesn't answer
    std::set<std::string> missingNames;        // parts of addresses whose name is known not to exist
    std::map<std::string, rb::Reply> replies;  // by part of the address: answers that replace the normal ones
    std::string version = "5.5.2";
    std::deque<std::string> polls;  // RomM's words, "approved", or "offline"; pending when empty
    std::string platforms = R"([{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2},
        {"id":9,"slug":"ps2","name":"PlayStation 2","rom_count":4},{"id":1,"slug":"ps3","name":"PlayStation 3","rom_count":3},
        {"id":8,"slug":"n64","name":"Nintendo 64","rom_count":1}])";
    std::string collections = "[]", smartCollections = "[]";
    std::vector<Game> games;
    size_t mostGames = 1000;  // a longer page is too large
    int monster = 0;          // a game that is too large by itself
    std::set<int> monsters;   // more of them
    bool charIndex = true;    // false: a RomM that doesn't know with_char_index
    bool idIndex = true;      // the same for with_rom_id_index
    bool filterValues = true;  // the same for /api/roms/filter-values
    std::function<std::string(const std::string& url)> picture = [](const std::string& url) { return "picture " + url; };
    std::function<rb::Reply(const std::string& url)> icon = [](const std::string&) { return rb::Reply{404, ""}; };
    std::string noMemoryFor;  // requests with this in their address throw bad_alloc, unless it is empty
    std::function<void()> afterPage;  // after each page of games, for changes in the library
    std::string coverTime;    // covers have RomM's own paths, with this as their "?ts="
    bool hold = false;        // requests wait until it is false again
    int held = 0;
    std::function<bool(const rb::Request&)> whileAsked;  // called during each request. False: it was stopped

    rb::Net send(const rb::Request& request, rb::Reply& reply) {
        std::unique_lock lock(mutex);
        asked.push_back(request);
        ++held;
        changed.notify_all();
        bool goesOn = true;
        while (hold && goesOn) {  // as the real one: it asks while the server is silent
            changed.wait_for(lock, std::chrono::milliseconds(10));
            goesOn = !request.keepGoing || request.keepGoing();
        }
        --held;
        if (!goesOn) return rb::Net::Stopped;
        if (whileAsked) {
            lock.unlock();
            const bool goes = whileAsked(request);
            lock.lock();
            if (!goes) return rb::Net::Stopped;
        }
        if (!noMemoryFor.empty() && has(request.url, noMemoryFor)) throw std::bad_alloc();
        for (const std::string& name : missingNames)
            if (has(request.url, name)) return reply.nameMissing = true, rb::Net::Offline;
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
        } else if (has(request.url, "/api/collections")) {
            reply.body = request.url.ends_with("/smart") ? smartCollections : collections;
        } else if (has(request.url, "/api/roms?")) {
            reply = page(request.url);
            if (afterPage) afterPage();
        } else if (filterValues && has(request.url, "/api/roms/filter-values?")) {
            reply = {200, values(request.url)};
        } else if (has(request.url, "/api/roms/")) {
            reply = {404, R"({"detail":"Not found"})"};
            const int id = std::atoi(request.url.c_str() + request.url.rfind('/') + 1);
            for (const Game& game : games)
                if (game.id == id) reply = {200, json(game)};
        } else if (has(request.url, "/assets/platforms/")) {
            reply = icon(request.url);
        } else {
            reply.body = picture(request.url);
        }
        return rb::Net::Ok;
    }

    int count(const std::string& part) {
        const std::lock_guard lock(mutex);
        return count_now(part);
    }
    int count_now(const std::string& part) const {  // with the mutex held
        return static_cast<int>(std::ranges::count_if(asked, [&](const rb::Request& r) { return has(r.url, part); }));
    }

private:
    static std::string query(const std::string& url, const std::string& name) {
        const size_t at = url.find(name + "=");
        if (at == url.npos) return "";
        const size_t start = at + name.size() + 1;
        return url.substr(start, url.find('&', start) - start);
    }
    std::string cover_of(const Game& game) const {
        const std::string id = std::to_string(game.id), folder = "/assets/romm/resources/roms/";
        if (!game.cover) return "null";
        if (game.webpCover) return '"' + folder + "1/" + id + "/cover/small.webp?ts=1\"";
        if (coverTime.empty()) return "\"/covers/" + id + ".png\"";
        const std::string console = game.slug == "psp" ? "10/" : game.slug == "psx" ? "5/" : "2/";
        return '"' + folder + console + id + "/cover/small.png?ts=" + coverTime + '"';
    }
    std::string json(const Game& game) const {
        std::string files;
        for (const GameFile& f : game.files)
            files += std::string(files.empty() ? "" : ",") + R"({"id":)" + std::to_string(f.id) + R"(,"file_name":")" + f.name +
                     R"(","file_path":")" + f.folder + R"(","category":")" + f.category + R"(","file_size_bytes":)" +
                     std::to_string(f.size) + R"(,"updated_at":")" + f.updated + R"(","missing_from_fs":)" + (f.missing ? "true}" : "false}");
        const std::string id = std::to_string(game.id);
        const std::string console = game.slug == "ps3"   ? "PlayStation 3"
                                    : game.slug == "ps2" ? "PlayStation 2"
                                    : game.slug == "psx" ? "PlayStation"
                                    : game.slug == "gb"  ? "Game Boy"
                                    : game.slug == "psp" ? "PlayStation Portable"
                                    : game.slug == "nds" ? "Nintendo DS"
                                                         : "Super Nintendo";
        return R"({"id":)" + id + R"(,"name":")" + game.name + R"(","fs_name":")" + game.fsName + R"(","platform_slug":")" + game.slug +
               R"(","platform_display_name":")" + console +
               R"(","full_path":"roms/x/)" + id + R"(","path_cover_small":)" +
               cover_of(game) + R"(,"title_id":)" + (game.titleId.empty() ? "null" : "\"" + game.titleId + "\"") + R"(,"updated_at":")" + game.changed +
               R"(","missing_from_fs":false,"files":[)" + files + "]" + (game.about.empty() ? "" : "," + game.about) + "}";
    }
    // The games are in the order of their names. A game with a higher id came later.
    static void sort(std::vector<const Game*>& found, const std::string& by, bool down) {
        const auto value = [&](const Game* game) {
            uint64_t bytes = 0;
            for (const GameFile& f : game->files) bytes += f.size;
            return by == "fs_size_bytes" ? bytes : static_cast<uint64_t>(game->id);
        };
        if (by == "updated_at") std::ranges::stable_sort(found, {}, [](const Game* game) { return std::pair(game->changed, game->id); });
        else if (by != "name") std::ranges::stable_sort(found, {}, value);
        if (down) std::ranges::reverse(found);
    }
    static std::set<std::string> slugs_of(const std::string& url) {
        const std::string name = "platform_ids=";
        std::set<std::string> slugs;
        for (size_t at = url.find(name); at != url.npos; at = url.find(name, at + 1)) {
            const int id = std::atoi(url.c_str() + at + name.size());
            slugs.insert(id == 1 ? "ps3" : id == 4 ? "gb" : id == 5 ? "psx" : id == 6 ? "gbc" : id == 7 ? "gba" : id == 8 ? "n64" : id == 9 ? "ps2" : id == 10 ? "psp" : id == 11 ? "nds" : "snes");
        }
        return slugs;
    }
    std::string values(const std::string& url) const {
        const std::set<std::string> slugs = slugs_of(url);
        std::set<std::string> genres, players, regions;
        for (const Game& game : games) {
            if (!slugs.contains(game.slug)) continue;
            genres.insert(game.genres.begin(), game.genres.end());
            regions.insert(game.regions.begin(), game.regions.end());
            if (!game.players.empty()) players.insert(game.players);
        }
        const auto list = [](const std::set<std::string>& all) {
            std::string text;
            for (const std::string& one : all) text += (text.empty() ? "\"" : ",\"") + one + '"';
            return "[" + text + "]";
        };
        return R"({"genres":)" + list(genres) + R"(,"companies":["Someone"],"player_counts":)" + list(players) + R"(,"regions":)" + list(regions) + "}";
    }
    static bool matches(const Game& game, const std::string& url) {
        const auto asked = [&](const char* name, const std::vector<std::string>& values) {
            const std::string wanted = query(url, name);
            return wanted.empty() || std::ranges::any_of(values, [&](const std::string& one) { return rb::percent_encode(one) == wanted; });
        };
        return asked("&genres", game.genres) && asked("&player_counts", {game.players}) && asked("&regions", game.regions) &&
               asked("&collection_id", game.collections) && asked("&smart_collection_id", game.smartCollections) &&
               (query(url, "&favorite") != "true" || game.favourite);
    }
    rb::Reply page(const std::string& url) const {
        const std::string search = query(url, "search_term");
        const std::set<std::string> slugs = slugs_of(url);
        // These games, in this order and without a total.
        if (const std::string ids = "&rom_ids="; has(url, ids)) {
            std::string items;
            size_t count = 0;
            for (size_t at = url.find(ids); at != url.npos; at = url.find(ids, at + 1), ++count)
                for (const Game& game : games) {
                    if (game.id != std::atoi(url.c_str() + at + ids.size())) continue;
                    if (game.id == monster || monsters.contains(game.id)) return {200, "[]"};
                    items += (items.empty() ? "" : ",") + json(game);
                }
            return {200, count > mostGames ? "[]" : R"({"items":[)" + items + R"(],"total":null})"};
        }
        const std::string after = query(url, "updated_after").substr(0, 23);  // with its colons encoded
        const size_t offset = std::stoul(query(url, "offset")), limit = std::stoul(query(url, "limit"));
        std::vector<const Game*> found;
        for (const Game& game : games)
            if ((slugs.empty() || slugs.contains(game.slug)) && has(game.name, search) && matches(game, url) &&
                (after.empty() || rb::percent_encode(game.changed) > after + "~"))
                found.push_back(&game);
        sort(found, query(url, "order_by"), query(url, "order_dir") == "desc");
        std::string items;
        const bool order = query(url, "with_rom_id_index") == "true";  // nobody reads its games
        for (size_t i = offset; i < std::min(found.size(), offset + (order ? 0 : limit)); ++i) {
            if (limit > mostGames || found[i]->id == monster || monsters.contains(found[i]->id)) return {200, "[]"};
            items += (items.empty() ? "" : ",") + json(*found[i]);
        }
        std::string letters;
        if (charIndex && query(url, "with_char_index") == "true" && query(url, "order_by") == "name") {
            std::map<char, size_t> starts;
            for (size_t i = 0; i < found.size(); ++i) starts.emplace(rb::lower(found[i]->name.substr(0, 1)).at(0), i);
            for (const auto& [letter, first] : starts)
                letters += std::string(letters.empty() ? "" : ",") + '"' + letter + "\":" + std::to_string(first);
            letters = R"(,"char_index":{)" + letters + "}";
        }
        if (idIndex && order) {
            std::string ids;
            for (const Game* game : found) ids += (ids.empty() ? "" : ",") + std::to_string(game->id);
            letters += R"(,"rom_id_index":[)" + ids + "]";
        }
        return {200, R"({"items":[)" + items + R"(],"total":)" + std::to_string(found.size()) + letters + "}"};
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
    bool append_at(S p, uint64_t o, std::string_view d) override { return alone([&] { return files.append_at(p, o, d); }); }
    bool flush(S p) override { return alone([&] { return files.flush(p); }); }
    void drop() override { alone([&] { files.drop(); }); }
    bool truncate(S p, uint64_t b) override { return alone([&] { return files.truncate(p, b); }); }
    bool rename(S f, S t) override { return alone([&] { return files.rename(f, t); }); }
    bool remove(S p) override { return alone([&] { return files.remove(p); }); }
    bool remove_folder(S p) override { return alone([&] { return files.remove_folder(p); }); }
    R free_bytes(S p, uint64_t& b) override { return alone([&] { return files.free_bytes(p, b); }); }
    R list(S p, std::vector<std::string>& n) override { return alone([&] { return files.list(p, n); }); }
    R list_kinds(S p, std::vector<rb::Listed>& n) override { return alone([&] { return files.list_kinds(p, n); }); }
};

inline const std::string accountFile = data + "/account.txt";

// A PS3 with the app. Without threads: settle and download do the workers' work.
struct Ps3 {
    MemoryFiles files;
    SharedFiles shared{files};
    Site site;
    FakeHttp downloads;
    std::atomic<uint64_t> clock = 1000;
    std::function<void()> onWait;
    std::function<std::string(std::string_view)> smallCover;
    std::function<void(const char*, long long)> log;
    rb::CoverCounts* covers = nullptr;
    std::function<std::string(const std::string&, bool&)> packCover, unpackCover;
    std::function<uint64_t()> freeMemory;
    bool startsGames = false;
    std::function<bool()> extraMemoryOff;
#ifdef RB_PSP
    rb::Updates updates;
    rb::TextLines textLines;
#endif
    std::unique_ptr<App> app;

    explicit Ps3(bool paired = true) {
        if (paired) rb::save_account(files, {origin, oldToken, "device-7", std::string(32, 'a'), 40});
#ifdef RB_PSP
        // A PSP-3000 whose folders are chosen: the usual ones.
        files.write_atomic(rb::data_folder() + "/folders.txt", "folders 1\ndrive\t" + rb::games_drive() + "\nend\n");
        files.noDrives = {rb::games_drive() == "ms0:" ? "ef0:" : "ms0:"};
#endif
        site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000}}}, {12, "Beta", "snes", {{121, "beta.sfc", 1000}}}};
        serve();
    }
    void serve() {
        for (const Game& game : site.games)
            for (const GameFile& f : game.files)
                if (f.size < 1 << 20) downloads.served[rb::file_address(origin, game.id, f.id, f.name)] = {bytes(f.size, f.id)};
    }
    // Another content for a file, which has to have this size in `site.games` too.
    void serve_as(const Game& game, const std::string& content) {
        const GameFile& f = game.files.at(0);
        CHECK(f.size == content.size());
        downloads.served[rb::file_address(origin, game.id, f.id, f.name)] = {content};
    }
    // Only the app, before its threads have done anything.
    void make() {
        app.reset();
        app = std::make_unique<App>(rb::Outside{shared, [this] { return std::make_unique<SiteHttp>(site, downloads); },
                                                [this] { return clock.load(); },
                                                [this](int seconds) {
                                                    clock += static_cast<uint64_t>(seconds);
                                                    app->tick();
                                                    if (onWait) onWait();
                                                },
                                                {1, 2, 3}, log, smallCover, {}, {}, covers, packCover, unpackCover, freeMemory, startsGames, extraMemoryOff
#ifdef RB_PSP
                                                ,
                                                {},  // lookupsEnd
                                                updates, textLines
#endif
        });
    }
    Ps3& start() {
        make();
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
        for (View now = view(); now.first + now.cursor > 0; now = view())
            if (press(Key::Up).view().cursor == now.cursor && view().first == now.first) break;  // below a heading
        for (int i = 0; i < 100; ++i) {
            const View now = view();
            const size_t at = static_cast<size_t>(std::max(now.cursor, 0));
            if (now.cursor >= 0 && has(now.rows.at(at).text, text)) return *this;
            const bool tiles = at + 1 < now.rows.size() && now.rows[at].kind == rb::RowKind::Tile && now.rows[at + 1].kind == rb::RowKind::Tile;
            press(tiles ? Key::Right : Key::Down);
        }
        std::printf("  no row: %s\n", text.c_str());
        CHECK(false);
        return *this;
    }
    // Puts the cursor on the console's tile, from anywhere on Home.
    Ps3& go_to_tile(const std::string& name) {
        const auto place = [&] { return view().first + view().cursor; };
        CHECK(view().kind == Kind::Home && !view().inMenu);
        if (view().shelfCursor >= 0) press(Key::Down);
        for (int i = 0; i < 100 && place() > 0; ++i) press(place() >= rb::tileColumns ? Key::Up : Key::Left);
        for (int i = 0; i < 100 && !view().tiles.empty(); ++i) {
            const View now = view();
            if (now.tiles.at(static_cast<size_t>(now.cursor)).name == name) return *this;
            if (now.cursor % rb::tileColumns < rb::tileColumns - 1 && place() + 1 < now.total) {
                press(Key::Right);
                continue;
            }
            press(Key::Down);
            while (place() % rb::tileColumns > 0) press(Key::Left);
        }
        std::printf("  no tile: %s\n", name.c_str());
        CHECK(false);
        return *this;
    }
    // Another order for the open list. On a PSP that of one console has a page for it, which shows the list when it closes.
    Ps3& sort_by(const std::string& order) {
        press(Key::Sort);
        const bool ownPage = view().kind != Kind::Card;
        if (ownPage) go_to("Sort by").press(Key::Ok);
        go_to(order).press(Key::Ok);
        return ownPage ? press(Key::Back) : *this;
    }
    Ps3& open_platform(const std::string& name) { return go_to_tile(name).press(Key::Ok); }
    // From a page with a menu, also where Start does something else.
    Ps3& open_downloads() {
        press({Key::Left, Key::Downloads});
        CHECK(view().title == "Downloads" && !view().inMenu);
        return *this;
    }
    // From the first column of a page with a menu.
    Ps3& open_settings() {
        if (!rb::sideMenu) {
            while (view().title != "Settings") press(Key::NextTab);
            return *this;
        }
        press(Key::Left);
        for (int i = 0; i < 10 && view().title != "Settings"; ++i) press(Key::Down);
        CHECK(view().inMenu && view().title == "Settings");
        return press(Key::Right);
    }
    // In Downloads, on the PS3: the game's card, and there "Remove from the list". An unfinished game is asked about then.
    Ps3& remove() { return press(Key::Search).go_to("Remove from the list").press(Key::Ok); }
    Ps3& ask_to_disconnect() { return open_settings().go_to("Disconnect").press(Key::Ok); }
    // The setting, from the first column of Home and back to the same tile.
    Ps3& show_all_consoles() {
        open_settings().go_to("Show all consoles").press(Key::Ok);
        if (rb::sideMenu) press({Key::Left, Key::Up, Key::Up, Key::Right});
        else press(Key::Back);
        CHECK(view().kind == Kind::Home && !view().inMenu);
        return *this;
    }
    // Square on the first games, row by row. The cursor starts on the first one and ends on the last.
    Ps3& select_games(int count) {
        for (int i = 0; i < count; ++i) {
            if (i > 0) press(i % 5 == 0 ? Key::Down : Key::Right);
            while (i % 5 == 0 && view().cursor % 5 > 0) press(Key::Left);
            press(Key::Select);
        }
        return *this;
    }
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

inline std::string all_text(const View& view) {
    std::string text = view.title + "\n" + view.detail + "\n" + view.message + "\n" + view.bar + "\n" + view.qr + "\n";
    for (const Row& row : view.rows) {
        text += row.text + "|" + (row.before.empty() ? "" : row.before + ": ") + row.detail + "|" + row.note + "|" + row.cover + "\n";
        for (const rb::FileLine& file : row.files) text += file.name + "|" + file.detail + "\n";
    }
    for (const Cell& cell : view.cells) text += cell.name + "|" + cell.size + "|" + cell.cover + "|" + cell.console + "\n";
    for (const Tile& tile : view.tiles) text += tile.name + "|" + tile.detail + "|" + tile.icon + "\n";
    for (const rb::MenuItem& item : view.menu) text += item.text + "\n";
    text += view.who + "\n";
    for (const auto& [key, label] : view.keys) text += label + "\n";
    if (view.keyboard) text += view.keyboard->title + "|" + view.keyboard->text + "\n";
    return text;
}
inline Row row(const View& view, const std::string& text) {
    for (const Row& row : view.rows)
        if (has(row.text, text)) return row;
    std::printf("  no row: %s\n%s", text.c_str(), all_text(view).c_str());
    CHECK(false);
    return {};
}
inline std::string label(const View& view, Key wanted) {
    for (const auto& [key, label] : view.keys)
        if (key == wanted) return label;
    return "";
}
inline std::vector<Game> many_games(int count, uint64_t size = 1000) {
    std::vector<Game> games;
    for (int i = 0; i < count; ++i) {
        const std::string name = "Game " + std::to_string(100 + i);
        games.push_back({100 + i, name, "snes", {{1000 + i, name + ".sfc", size}}});
    }
    return games;
}
