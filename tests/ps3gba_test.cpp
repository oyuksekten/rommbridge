// The covers that the app saves for ps3gba, with the real picture code.
#include "../core/source/queue_file.hpp"
#include "app_tools.hpp"
#include "covers.hpp"
#include "pngs.hpp"
#include "short_memory.hpp"
#include "zips.hpp"

namespace {

const std::string gamesHere = "/dev_hdd0/ps3gba/roms/", coversHere = "/dev_hdd0/ps3gba/covers/";
const std::string addresses = origin + "/covers/";
const std::string content = bytes(5120, 5);

struct Old {
    std::string name, slug = "gb", folder = "/dev_hdd0/ps3gba/roms", from = origin;
    bool cover = true;
};

struct Gba : Ps3 {
    explicit Gba() {
        files.files[data + "/reminded.txt"] = {"1", 1, true};
        site.platforms = R"([{"id":4,"slug":"gb","name":"Game Boy","rom_count":1},{"id":6,"slug":"gbc","name":"Game Boy Color","rom_count":1},
            {"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":1}])";
        site.games.clear();
        site.picture = [](const std::string&) { return png(300, 450); };
        smallCover = small_cover;
        downloads.chunk = 1 << 16;
    }
    void put(const std::string& path, const std::string& text) { files.files[path] = {text, text.size(), true}; }
    // Adds a game to the server.
    void offer(const std::string& slug, const std::string& file, const std::string& inside = {}) {
        const int id = 11 + static_cast<int>(site.games.size());
        const std::string sent = inside.empty() ? content : zip_of({{inside, content, 0}});
        site.games.push_back({id, "Tetra", slug, {{id * 10, file, sent.size()}}});
        serve_as(site.games.back(), sent);
    }
    // Downloads the one game of this console.
    Gba& get(const std::string& console) {
        start().open_platform(console).press({Key::Ok, Key::Ok}).download();
        return *this;
    }
    // Only the covers of games other than the first one are `right`.
    void two_pictures() {
        site.picture = [](const std::string& url) { return has(url, "/11.png") ? png(450, 300) : png(300, 450); };
    }
    // From Home: the Game Boy Color game goes into the queue, to replace what is there.
    Gba& replace_with_the_second() {
        open_platform("Game Boy Color").press({Key::Ok, Key::Ok}).go_to("Replace").press(Key::Ok).go_to("Download").press(Key::Ok);
        CHECK(view().title == "Downloads");
        return *this;
    }
    // Games that were finished before the app starts. Their ids are 11, 12 and so on.
    void finished(const std::vector<Old>& games) {
        rb::Entries entries;
        for (const Old& game : games) {
            auto entry = std::make_unique<rb::Entry>();
            const int id = 11 + static_cast<int>(entries.size());
            entry->item.id = std::to_string(id);
            entry->item.origin = game.from;
            entry->item.rom = {id, "Tetra", game.slug, game.cover ? "/covers/" + entry->item.id + ".png" : "", {}};
            rb::RomFile file{};
            file.id = id * 10;
            file.name = game.name;
            file.size = content.size();
            entry->item.place.files = {{file, {game.folder, game.name, rb::Check::SizeOnly}}};
            entry->item.state = rb::State::Ready;
            entry->stage = rb::Stage::Placed;
            entry->parts = {{.position = content.size(), .checked = true}};
            entries.push_back(std::move(entry));
            put(game.folder + "/" + game.name, content);
        }
        put(queueFile, rb::to_text(entries, false));
    }
    std::set<std::string> covers() const {
        std::set<std::string> names;
        for (const auto& [path, file] : files.files)
            if (path.starts_with(coversHere)) names.insert(path.substr(coversHere.size()));
        return names;
    }
    bool right(const std::string& name) const {
        const auto file = files.files.find(coversHere + name);
        if (file == files.files.end()) return false;
        const Picture picture = decode_cover(file->second.data, 256, 256);
        return picture.width == 170 && picture.height == 256 && picture.pixels.front() == 0xffff0000 && picture.pixels.back() == 0xff0000ff;
    }
    // Only this cover is there, and it is whole.
    bool only(const std::string& name) const { return covers() == std::set{name} && right(name); }
};
using Names = std::set<std::string>;

}  // namespace

TEST(a_game_gets_its_cover) {
    const struct {
        std::string slug, console, file, inside, game, cover;
    } cases[] = {
        {"gb", "Game Boy", "Tetra.zip", "inside.gb", "Tetra.gb", "Tetra.gb.png"},
        {"gbc", "Game Boy Color", "Tetra.zip", "inside.GBC", "Tetra.gbc", "Tetra.gbc.png"},
        {"gbc", "Game Boy Color", "Tetra.zip", "inside.gb", "Tetra.gb", "Tetra.gb.png"},
        {"gba", "Game Boy Advance", "Tetra.zip", "inside.gba", "Tetra.gba", "Tetra.png"},
        {"gb", "Game Boy", "Tetra.v1.gb", "", "Tetra.v1.gb", "Tetra.v1.gb.png"},
        {"gb", "Game Boy", "Tetra.GB", "", "Tetra.GB", "Tetra.GB.png"},
        {"gba", "Game Boy Advance", "Tetra.v1.GBA", "", "Tetra.v1.GBA", "Tetra.v1.png"},
        {"gba", "Game Boy Advance", "../a/b.gba", "", ".._a_b.gba", ".._a_b.png"},
    };
    for (const auto& one : cases) {
        Gba ps3;
        ps3.offer(one.slug, one.file, one.inside);
        ps3.get(one.console);
        CHECK(ps3.files.files.contains(gamesHere + one.game));
        CHECK(ps3.view().rows.at(0).detail.starts_with("Ready, 5 KB") && ps3.view().message.empty());
        CHECK(ps3.only(one.cover));
        for (const rb::Request& request : ps3.site.asked)
            if (has(request.url, "/covers/")) CHECK(request.url == addresses + "11.png" && request.bearer == oldToken);
        if (check::failed) return std::printf("  %s\n", one.cover.c_str()), void();
    }
}

// The new game takes over the name of the one that is there.
TEST(a_replaced_game_with_a_capital_ending) {
    for (const bool covered : {false, true}) {
        Gba ps3;
        ps3.offer("gb", "Tetra.zip", "inside.gb");
        ps3.put(gamesHere + "Tetra.GB", "old");
        if (covered) ps3.put(coversHere + "Tetra.GB.png", "the player's");
        ps3.start().open_platform("Game Boy").press({Key::Ok, Key::Ok}).go_to("Replace").press(Key::Ok).go_to("Download").press(Key::Ok).download();
        CHECK(ps3.files.files.at(gamesHere + "Tetra.GB").data == content);
        CHECK(ps3.covers() == Names{"Tetra.GB.png"} && ps3.right("Tetra.GB.png") == !covered);
        CHECK(!covered || ps3.files.files.at(coversHere + "Tetra.GB.png").data == "the player's");
    }
}

TEST(only_games_of_ps3gba) {
    Gba ps3;
    ps3.finished({{"One.gb", "gb", "/dev_hdd0/ROMS/gb"},
                  {"Two.gb", "gb", "/dev_hdd0/ps3gba/roms/more"},
                  {"Three.sfc", "snes", "/dev_hdd0/ROMS/snes"},
                  {"Four.zip"},
                  {"Five.gb", "gb", "/dev_hdd0/ps3gba/roms", "https://other.example:443"},
                  {"Six.gb", "gb", "/dev_hdd0/ps3gba/roms", origin, false},
                  {"Gone.gb"}});
    ps3.files.files.erase(gamesHere + "Gone.gb");
    ps3.start().pass(10);
    CHECK(ps3.covers().empty() && ps3.site.count("/covers/") == 0);
    // Nothing is looked for without a game.
    int listed = 0;
    ps3.files.before = [&](std::string_view, const std::string& path) { listed += path.starts_with("/dev_hdd0/ps3gba"); };
    ps3.files.files.erase(queueFile);
    ps3.start().pass(10);
    CHECK(listed == 0);
}

TEST(a_cover_that_is_there_stays) {
    const struct {
        std::string game, cover;
        bool counts = true;
    } cases[] = {{"Tetra.gb", "Tetra.gb.png"},   {"Tetra.gb", "TETRA.GB.PNG"}, {"Tetra.gb", "tetra.png"}, {"Tetra.GBC", "Tetra.gbc.png"},
                 {"Tetra.gbc", "Tetra.Png"},     {"Tetra.gba", "Tetra.png"},   {"Tetra.GBA", "TETRA.png"},
                 {"Tetra.gba", "Tetra.gba.png", false}, {"Tetra.gb", "Tetra.gbc.png", false}, {"Tetra.gb", "Tetra2.gb.png", false}};
    for (const auto& one : cases) {
        Gba ps3;
        ps3.finished({{one.game}});
        ps3.put(coversHere + one.cover, "the player's");
        ps3.start().pass(5);
        CHECK(ps3.files.files.at(coversHere + one.cover).data == "the player's");
        CHECK(ps3.covers().size() == (one.counts ? 1 : 2) && ps3.site.count("/covers/") == (one.counts ? 0 : 1));
        if (check::failed) return std::printf("  %s %s\n", one.game.c_str(), one.cover.c_str()), void();
    }
}

TEST(a_cover_that_comes_meanwhile_stays) {
    Gba ps3;
    ps3.finished({{"Tetra.gb"}});
    ps3.site.picture = [&](const std::string&) {
        ps3.put(coversHere + "Tetra.gb.png", "the player's");
        return png(300, 450);
    };
    ps3.start();
    CHECK(ps3.covers() == Names{"Tetra.gb.png"} && ps3.files.files.at(coversHere + "Tetra.gb.png").data == "the player's");
}

TEST(two_games_with_one_name) {
    Gba ps3;
    ps3.finished({{"Tetra.gb"}, {"Tetra.gba", "gba"}, {"Other.gba", "gba"}, {"Other.gb"}});
    ps3.start();
    // ps3gba finds Other.png for both.
    CHECK(ps3.covers() == (Names{"Tetra.gb.png", "Tetra.png", "Other.png"}));
}

// Of two finished downloads with one name, only the last one's game is on the drive.
TEST(the_newest_game_with_a_name_gets_the_cover) {
    const Old gb = {"Tetra.gb"}, gbc = {"Tetra.gb", "gbc"}, capital = {"TETRA.gb"};
    Old away = gb, without = gb;
    away.from = "https://other.example:443";
    without.cover = false;
    const struct {
        const char* what;
        std::vector<Old> games;
        bool missing, covered;
    } cases[] = {{"both", {gb, gb}, false, true},          {"two consoles", {gb, gbc}, false, true},
                 {"no cover for the old one", {gb, gb}, true, true}, {"the old one from another server", {away, gb}, false, true},
                 {"no cover for the new one", {gb, without}, false, false},
                 {"the new one from another server", {gb, away}, false, false}, {"another case", {capital, gb}, false, true}};
    for (const auto& one : cases) {
        Gba ps3;
        ps3.two_pictures();
        ps3.finished(one.games);
        if (one.missing) ps3.site.replies["/covers/11.png"] = {404, ""};
        for (int i = 0; i < 3; ++i) ps3.start().pass(3);
        CHECK(one.covered ? ps3.only("Tetra.gb.png") : ps3.covers().empty());
        CHECK(ps3.site.count("/covers/11") == 0);
        if (check::failed) return std::printf("  %s\n", one.what), void();
    }
}

TEST(a_failed_cover_of_a_game_that_is_replaced) {
    Gba ps3;
    ps3.two_pictures();
    ps3.offer("gb", "Tetra.zip", "inside.gb");
    ps3.offer("gbc", "Tetra.zip", "inside.gb");
    ps3.site.replies["/covers/11.png"] = {404, ""};
    ps3.get("Game Boy");
    CHECK(ps3.covers().empty());
    ps3.press({Key::Downloads, Key::Back, Key::Back});
    ps3.replace_with_the_second().download();
    CHECK(ps3.only("Tetra.gb.png"));
}

TEST(a_game_that_is_replaced_while_its_cover_comes) {
    for (const auto& [ends, cleared] : {std::pair{true, false}, {false, false}, {true, true}, {false, true}}) {
        Gba ps3;
        ps3.two_pictures();
        ps3.finished({{"Tetra.gb"}});
        ps3.offer("gb", "Unused.gb");
        ps3.offer("gbc", "Tetra.zip", "inside.gb");
        ps3.site.games.erase(ps3.site.games.begin());
        ps3.site.nets[addresses] = rb::Net::Offline;
        ps3.start();
        if (cleared) ps3.press({Key::Downloads, Key::ChangeView}).download().press(Key::Back);
        ps3.replace_with_the_second();
        ps3.site.nets.clear();
        const auto picture = ps3.site.picture;
        ps3.site.picture = [&, once = ends](const std::string& url) mutable {
            if (has(url, "/11.png") && std::exchange(once, false)) ps3.app->work(Worker::Downloads);
            return picture(url);
        };
        ps3.app->network_back();
        ps3.pass(5);
        CHECK(ends ? ps3.only("Tetra.gb.png") : ps3.covers().empty());
        ps3.download();
        CHECK(ps3.only("Tetra.gb.png"));
    }
}

TEST(one_refused_cover_holds_up_no_other) {
    Gba ps3;
    ps3.finished({{"One.gb"}, {"Two.gb"}, {"Three.gb"}});
    ps3.site.replies["/covers/11.png"] = {403, ""};
    ps3.start().pass(30);
    CHECK(ps3.covers() == (Names{"Two.gb.png", "Three.gb.png"}) && ps3.site.count("/covers/11") <= 2);
    ps3.site.replies.clear();
    ps3.start();
    CHECK(ps3.covers().size() == 3);
}

TEST(short_memory_for_one_cover_holds_up_no_other) {
    for (const bool saving : {false, true}) {
        Gba ps3;
        ps3.finished({{"One.gb"}, {"Two.gb"}, {"Three.gb"}});
        if (saving) {
            ps3.files.before = [](std::string_view name, const std::string& path) {
                if (name == "append" && path.starts_with(coversHere + "One")) throw std::bad_alloc();
            };
        } else {
            ps3.smallCover = [first = true](std::string_view file) mutable {
                if (std::exchange(first, false)) throw std::bad_alloc();
                return small_cover(file);
            };
        }
        ps3.start().pass(30);
        CHECK(ps3.covers() == (Names{"Two.gb.png", "Three.gb.png"}) && ps3.site.count("/covers/") == 3);
        ps3.files.before = nullptr;
        ps3.smallCover = small_cover;
        ps3.start();
        CHECK(ps3.covers().size() == 3);
    }
}

// Other.png would do for both, but it never comes.
TEST(a_missing_cover_reserves_no_name) {
    Gba ps3;
    ps3.finished({{"Other.gba", "gba"}, {"Other.gb"}});
    ps3.site.replies["/covers/11.png"] = {404, ""};
    ps3.start();
    CHECK(ps3.only("Other.gb.png"));
}

TEST(removing_a_download_keeps_its_cover) {
    Gba ps3;
    ps3.offer("gb", "Tetra.zip", "inside.gb");
    ps3.get("Game Boy").press(Key::Search).download();
    CHECK(ps3.view().rows.empty() && ps3.only("Tetra.gb.png"));
    CHECK(ps3.start().view().message.empty() && ps3.only("Tetra.gb.png"));
}

// Before the app has looked for covers, before the server can be asked, and while the cover is on its way.
TEST(clearing_the_list_costs_no_cover) {
    for (const int moment : {1, 2, 3}) {
        Gba ps3;
        ps3.offer("gb", "Tetra.zip", "inside.gb");
        if (moment == 2) ps3.site.nets[addresses] = rb::Net::Offline;
        const auto clear = [&] {
            ps3.app->key(Key::ChangeView);
            ps3.app->work(Worker::Downloads);
            CHECK(ps3.view().title == "Downloads" && ps3.view().rows.empty());
        };
        bool asked = false;
        const auto picture = ps3.site.picture;
        ps3.site.picture = [&](const std::string& url) {
            if (moment == 3 && ps3.files.files.contains(gamesHere + "Tetra.gb") && !std::exchange(asked, true)) clear();
            return picture(url);
        };
        ps3.start().open_platform("Game Boy").press({Key::Ok, Key::Ok});
        ps3.app->work(Worker::Downloads);
        if (moment == 1) {
            ++ps3.clock;
            ps3.app->tick();
            clear();
        }
        ps3.pass(2);
        CHECK(asked == (moment == 3));
        if (moment == 2) {
            CHECK(ps3.covers().empty());
            clear();
            ps3.pass(2);
            ps3.site.nets.clear();
            ps3.app->network_back();
            ps3.pass(2);
        }
        CHECK(ps3.only("Tetra.gb.png") && ps3.view().rows.empty());
        if (check::failed) return std::printf("  moment %d\n", moment), void();
    }
}

TEST(what_fails_is_tried_again_at_the_next_start) {
    const auto on_call = [](Gba& ps3, std::string_view call, const std::string& path, bool throws) {
        ps3.files.before = [&ps3, call, path, throws](std::string_view name, const std::string& at) {
            if (name != call || at != path) return;
            if (throws) throw std::bad_alloc();
            ps3.files.failAt = ps3.files.calls + 1;
        };
    };
    const std::string part = coversHere + "Tetra.gb.png.part";
    using Fault = std::function<void(Gba&)>;
    std::vector<std::pair<const char*, Fault>> faults = {
        {"offline", [](Gba& ps3) { ps3.site.nets[addresses] = rb::Net::Offline; }},
        {"certificate", [](Gba& ps3) { ps3.site.nets[addresses] = rb::Net::BadCertificate; }},
        {"too large", [](Gba& ps3) { ps3.site.nets[addresses] = rb::Net::TooLarge; }},
        {"signed out", [](Gba& ps3) { ps3.site.replies["/covers/"] = {401, ""}; }},
        {"not there", [](Gba& ps3) { ps3.site.replies["/covers/"] = {404, ""}; }},
        {"busy", [](Gba& ps3) { ps3.site.replies["/covers/"] = {503, ""}; }},
        {"nothing", [](Gba& ps3) { ps3.site.replies["/covers/"] = {200, ""}; }},
        {"WebP", [](Gba& ps3) { ps3.site.replies["/covers/"] = {200, std::string("RIFF\x10\0\0\0WEBPVP8 ", 16)}; }},
        {"cut off", [](Gba& ps3) { ps3.site.replies["/covers/"] = {200, png(300, 450).substr(0, 300)}; }},
        {"no memory for the request", [](Gba& ps3) { ps3.site.noMemoryFor = "/covers/"; }},
        {"no memory for the picture", [](Gba& ps3) { ps3.smallCover = [](std::string_view) -> std::string { throw std::bad_alloc(); }; }},
        {"full", [](Gba& ps3) {
             ps3.files.before = [&ps3](std::string_view name, const std::string& path) {
                 if (name == "append" && path.starts_with(coversHere)) ps3.files.space = 100;
             };
         }},
    };
    for (const bool throws : {false, true}) {
        for (const char* call : {"remove", "append", "flush", "size", "rename"})
            faults.emplace_back(call, [=](Gba& ps3) { on_call(ps3, call, part, throws); });
        for (const std::string folder : {"covers", "roms"})
            faults.emplace_back(folder == "roms" ? "list roms" : "list covers",
                                [=](Gba& ps3) { on_call(ps3, "list", "/dev_hdd0/ps3gba/" + folder, throws); });
    }
    for (const auto& [name, fault] : faults) {
        Gba ps3;
        ps3.finished({{"Tetra.gb"}});
        fault(ps3);
        ps3.start().pass(30);
        CHECK(!ps3.files.files.contains(coversHere + "Tetra.gb.png") && ps3.site.count("/covers/") <= 1);
        CHECK(ps3.view().title == "Your consoles" && ps3.view().message.empty());
        CHECK(ps3.open_downloads().view().rows.at(0).detail == "Ready, 5 KB" && ps3.view().message.empty());
        ps3.site.nets.clear();
        ps3.site.replies.clear();
        ps3.site.noMemoryFor.clear();
        ps3.files.before = nullptr;
        ps3.files.space = 1 << 30;
        ps3.smallCover = small_cover;
        ps3.start();
        CHECK(ps3.only("Tetra.gb.png"));
        if (check::failed) return std::printf("  fault: %s\n", name), void();
    }
}

// The one after it doesn't wait for the next start.
TEST(a_game_without_a_cover_holds_up_no_other) {
    Gba ps3;
    ps3.finished({{"One.gb"}, {"Two.gb"}, {"Three.gb"}});
    ps3.site.replies["/covers/11.png"] = {404, ""};
    ps3.site.replies["/covers/12.png"] = {200, "no picture"};
    ps3.start().pass(30);
    CHECK(ps3.only("Three.gb.png"));
    ps3.app->network_back();
    ps3.pass(30);
    CHECK(ps3.site.count("/covers/11") == 1 && ps3.site.count("/covers/12") == 1 && ps3.site.count("/covers/13") == 1);
}

TEST(without_the_server_all_wait) {
    for (const bool signedOut : {false, true}) {
        Gba ps3;
        ps3.finished({{"One.gb"}, {"Two.gb"}});
        if (signedOut) ps3.site.replies["/covers/"] = {401, ""};
        else ps3.site.nets[addresses] = rb::Net::Offline;
        ps3.start().pass(30);
        CHECK(ps3.site.count("/covers/") == (signedOut ? 2 : 1));  // one refusal can be about that cover only
        ps3.site.replies.clear();
        ps3.site.nets.clear();
        ps3.pass(30);
        CHECK(ps3.covers().empty());
        if (signedOut) {
            ps3.ask_to_disconnect().press({Key::Down, Key::Ok});
            ps3.settle();
            CHECK(ps3.covers().empty());
            ps3.site.polls = {"approved"};
            ps3.pair_with("romm.example.com").pass(6);
            CHECK(ps3.site.asked.back().bearer == newToken);
        } else {
            ps3.app->network_back();
            ps3.settle();
        }
        CHECK(ps3.covers() == (Names{"One.gb.png", "Two.gb.png"}));
    }
}

TEST(a_download_that_ends_lets_the_others_try_again) {
    Gba ps3;
    ps3.finished({{"One.gb"}});
    ps3.offer("gba", "Unused.gba");  // has the id of the finished one
    ps3.offer("gba", "Tetra.gba");
    ps3.site.games.erase(ps3.site.games.begin());
    ps3.site.nets[addresses] = rb::Net::Offline;
    ps3.start().settle();
    ps3.site.nets.clear();
    ps3.open_platform("Game Boy Advance").press({Key::Ok, Key::Ok}).download();
    CHECK(ps3.covers() == (Names{"One.gb.png", "Tetra.png"}));
}

// ps3gba's folders can hold thousands of files.
TEST(the_folders_are_listed_once_for_each_start_and_each_finished_game) {
    Gba ps3;
    ps3.offer("gb", "Tetra.zip", "inside.gb");
    int lists = 0;
    const auto count = [&] {
        lists = 0;
        ps3.files.before = [&](std::string_view name, const std::string& path) { lists += name == "list" && path == "/dev_hdd0/ps3gba/covers"; };
    };
    ps3.start().open_platform("Game Boy").press({Key::Ok, Key::Ok});
    count();
    ps3.download().pass(30);
    CHECK(lists == 1);
    count();
    ps3.start().pass(30);
    ps3.app->network_back();
    ps3.pass(30);
    CHECK(lists == 1);
}

TEST(a_temporary_file_that_was_left_behind) {
    Gba ps3;
    ps3.finished({{"One.gb"}, {"Two.gb"}});
    ps3.put(coversHere + "One.gb.png.part", std::string(300000, 'x'));
    ps3.put(coversHere + "Two.gb.png", "the player's");
    ps3.put(coversHere + "Two.gb.png.part", "half");
    ps3.put(coversHere + "Foreign.gb.png.part", "of another program");
    ps3.start();
    CHECK(ps3.covers() == (Names{"One.gb.png", "Two.gb.png", "Foreign.gb.png.part"}) && ps3.right("One.gb.png"));
}

// The queue's Files::drop can take what the cover's file got.
TEST(bytes_that_another_thread_dropped) {
    for (const int times : {1, 1000}) {
        Gba ps3;
        ps3.finished({{"Tetra.gb"}});
        ps3.files.before = [&, left = times](std::string_view name, const std::string& path) mutable {
            if (name == "flush" && path == coversHere + "Tetra.gb.png.part" && left-- > 0) ps3.files.files.at(path).data.clear();
        };
        ps3.start();
        CHECK(times == 1 ? ps3.only("Tetra.gb.png") : ps3.covers().empty());
    }
}

TEST(a_power_loss_at_any_call) {
    for (const bool vanish : {false, true}) {
        for (const bool done : {false, true}) {
            for (int call = 1;; ++call) {
                Gba ps3;
                ps3.finished({{"Tetra.gb"}});
                ps3.files.newFilesVanish = vanish;
                ps3.files.lastCallDone = done;
                ps3.files.unflushedKept = 100;
                ps3.files.losePowerAt = call;
                ps3.start();
                const bool over = ps3.files.calls < call;
                CHECK(ps3.right("Tetra.gb.png") || !ps3.files.files.contains(coversHere + "Tetra.gb.png"));
                ps3.files.restart();
                ps3.start();
                CHECK(ps3.only("Tetra.gb.png"));
                if (check::failed) return std::printf("  call %d\n", call), void();
                if (over) break;
            }
        }
    }
}

TEST(short_memory_at_every_allocation) {
    bool enough = false;
    for (int good = 0; !enough && good < 2000; ++good) {
        Gba ps3;
        ps3.finished({{"Tetra.gb"}});
        ps3.start();
        ps3.files.files.erase(coversHere + "Tetra.gb.png");
        ps3.app = nullptr;
        ps3.app = std::make_unique<App>(rb::Outside{ps3.shared, [&] { return std::make_unique<SiteHttp>(ps3.site, ps3.downloads); },
                                                    [&] { return ps3.clock.load(); }, [](int) {}, {1, 2, 3}, {}, small_cover});
        while (ps3.app->work(Worker::Jobs)) {}
        const auto draw = [&] {
            for (int i = 0; i < 10; ++i) ps3.app->work(Worker::Covers);
        };
        try {
            const ShortMemory memory(good);
            draw();
            enough = !ShortMemory::failed();
        } catch (const std::bad_alloc&) {
            CHECK(!"it threw");
        }
        CHECK(ps3.right("Tetra.gb.png") || (!enough && !ps3.files.files.contains(coversHere + "Tetra.gb.png")));
        ps3.start();
        CHECK(ps3.only("Tetra.gb.png"));
        if (check::failed) return std::printf("  allocation %d\n", good), void();
    }
    CHECK(enough);
}

TEST(nothing_waits_for_a_cover) {
    Gba ps3;
    ps3.finished({{"One.gb"}});
    ps3.offer("gba", "Unused.gba");
    ps3.offer("gba", "Tetra.gba");
    ps3.site.games.erase(ps3.site.games.begin());
    ps3.site.nets[addresses] = rb::Net::Offline;
    ps3.start().open_platform("Game Boy Advance").press({Key::Ok, Key::Ok});
    ps3.site.nets.clear();
    ps3.app->network_back();
    std::thread covers;
    {
        std::unique_lock lock(ps3.site.mutex);
        ps3.site.hold = true;
        covers = std::thread([&] {
            while (ps3.app->work(Worker::Covers)) {}
        });
        ps3.site.changed.wait(lock, [&] { return ps3.site.held == 1; });
    }
    ps3.app->work(Worker::Downloads);
    ++ps3.clock;
    ps3.app->tick();
    CHECK(ps3.view().detail == "2 ready" && ps3.files.files.contains(gamesHere + "Tetra.gba"));
    {
        const std::lock_guard lock(ps3.site.mutex);
        ps3.site.hold = false;
        ps3.site.changed.notify_all();
    }
    covers.join();
    ps3.settle();
    CHECK(ps3.covers() == (Names{"One.gb.png", "Tetra.png"}));
}

TEST(covers_beside_downloads) {
    Gba ps3;
    for (int i = 0; i < 12; ++i) ps3.offer("gb", "Tetra " + std::to_string(i) + ".zip", "inside.gb");
    CoverDecoder decoder([](const Cover&) { return png(300, 450); });
    ps3.smallCover = [&](std::string_view file) { return decoder.small_cover(file); };
    ps3.start().open_platform("Game Boy").select_games(12).press({Key::Downloads, Key::Ok});
    std::atomic<bool> over = false;
    std::vector<std::thread> threads;
    for (const Worker worker : {Worker::Jobs, Worker::Covers, Worker::Downloads})
        threads.emplace_back([&, worker] {
            while (!over)
                if (!ps3.app->work(worker)) std::this_thread::yield();
        });
    threads.emplace_back([&] {
        while (!over) {
            decoder.want({{"a", 134, 150}});
            decoder.work();
            decoder.take();
        }
    });
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(40);
    const auto all = [&] {
        const std::lock_guard lock(ps3.shared.mutex);
        return std::ranges::count_if(ps3.covers(), [](const std::string& name) { return name.ends_with(".png"); }) == 12;
    };
    while (!all() && std::chrono::steady_clock::now() < give_up) {
        ++ps3.clock;
        ps3.app->tick();
        ps3.app->network_back();
        (void)ps3.view();
        std::this_thread::yield();
    }
    ps3.app->stop();
    over = true;
    for (std::thread& thread : threads) thread.join();
    CHECK(ps3.covers().size() == 12 && ps3.view().detail == "12 ready");
    for (const std::string& name : ps3.covers()) CHECK(ps3.right(name));
}

TEST_MAIN
