// "Continue" on Home, in the whole app: what it offers, what it starts, and that nothing moves under the player's finger. All names are
// made up.
#include "../../core/source/disc_ids.hpp"
#include "../../core/source/played.hpp"
#include "app_tools_psp.hpp"

#include <atomic>
#include <chrono>
#include <thread>

using Strings = std::vector<std::string>;

namespace {

const std::string playedFile = data + "/played.dat", away = "The memory stick can't be read now.";

struct Player : Psp {
    Player() {
        startsGames = true;
        extraMemoryOff = [] { return false; };
        packCover = [](const std::string& file, bool&) { return file; };
        for (Game& game : site.games) game.files[0].size = 40'000;
        add("Kid", 1000, "snes", ".sfc");
        for (const char* name : {"Alpha", "Beta", "Gamma"}) put(std::string("ms0:/ISO/") + name + ".iso", an_iso("", 40'000));
        put("ms0:/ROMs/snes/Kid.sfc", std::string(1000, 'k'));
        put("ms0:/ISO/Mine.iso", a_named_disc("My disc", "", "\x89PNG its own picture"));
    }
    void put_core(const std::string& core) {
        const std::string folder = "ms0:/PSP/GAME/RETROARCH";
        put(folder + "/cores/" + core + "_libretro.PBP", "core");
        put(folder + "/info/" + core + "_libretro.info", "corename = \"" + core + "\"\nsupported_extensions = \"sfc|smc\"\n");
    }
    Player& begin() {
        start();
        for (const char* console : {"PSP", "Super Nintendo"}) open_platform(console).press(Key::Back);
        return *this;
    }
    void end() {
        app->stop();
        while (app->work(Worker::Jobs)) {}
    }
    void off(bool isOff = true) {
        site.nets.clear();
        if (isOff) site.nets[origin] = rb::Net::Offline;
    }
    Player& again(bool online = true) {
        end();
        off(!online);
        start();
        return seen();
    }
    // The shell has shown the page for a moment.
    Player& seen() {
        for (int i = 0; i < 3; ++i) view();
        return *this;
    }
    Player& home() {
        for (int i = 0; i < 5 && view().kind != Kind::Home; ++i) press(Key::Back);
        return seen();
    }
    // From its page, as the player does it. Then the app is closed.
    Player& play(const std::string& name, const std::string& pick = "") {
        home();
        open_platform("My games");
        to_game(name).press({Key::Ok, Key::Ok});
        if (!pick.empty()) go_to(pick).press(Key::Ok);
        CHECK(app->take_start());
        return *this;
    }
    // Its download waits then, because nothing works on it here.
    Player& queue(const std::string& name, const std::string& button) {
        home();
        open_platform("PSP");
        to_game(name).press(Key::Ok).settle().go_to(button).press(Key::Ok);
        for (int i = 0; i < 3 && view().asks; ++i) press({Key::Right, Key::Ok});
        home();
        CHECK(view().bar == "1 download left");
        return *this;
    }
    Strings tiles() const {
        Strings all;
        for (const Tile& tile : view().tiles) all.push_back(tile.name);
        return all;
    }
    // The game of the tile, empty without one.
    std::string next() const {
        const View now = view();
        CHECK(now.kind == Kind::Home && !now.tiles.empty());
        return now.first == 0 && now.tiles[0].name == "Continue" ? now.tiles[0].detail : "";
    }
    std::string at_cursor() const {
        const View now = view();
        return now.tiles.at(static_cast<size_t>(now.cursor)).name;
    }
    std::optional<rb::GameStart> start_it() {
        CHECK(at_cursor() == "Continue");
        press(Key::Ok);
        return app->take_start();
    }
    void erase(const std::string& path) { files.files.erase(path); }
    rb::PlayedGames played() {
        rb::PlayedGames all;
        all.take(*rb::read_played(files));
        return all;
    }
    template <typename Done>
    void jobs_until(const Done& done) {
        for (int i = 0; i < 300 && !done(); ++i) app->work(Worker::Jobs);
        CHECK(done());
    }
};

}  // namespace

TEST(a_first_start_with_nothing) {
    Psp psp;
    psp.startsGames = true;
    psp.start();
    CHECK(psp.view().tiles.at(0).name == "My games" && psp.view().cursor == 0 && label(psp.view(), Key::Ok) == "Open");
    Player other;
    other.begin().again();
    CHECK(other.next().empty() && other.tiles().at(0) == "My games");
}

TEST(it_is_the_first_tile_and_starts_the_last_game) {
    Player psp;
    psp.begin().play("Alpha").again().play("Beta").again();
    CHECK(psp.tiles() == Strings({"Continue", "My games", "PSP", "PlayStation", "Super Nintendo"}) && psp.next() == "Beta" && psp.view().cursor == 0);
    const Tile tile = psp.view().tiles[0];
    CHECK(tile.symbol == rb::RowIcon::Play && tile.usable && tile.icon.empty() && tile.coverReady && !psp.app->cover(tile.cover).empty());
    CHECK(label(psp.view(), Key::Ok) == "Play" && psp.view().bar == "Beta");
    const auto start = psp.start_it();
    CHECK(start && start->kind == rb::StartKind::Disc && start->file == "ms0:/ISO/Beta.iso" && psp.view().message == "Starting Beta");
    CHECK(psp.view().kind == Kind::Home && psp.view().tiles.size() == 5);
    // Another press does nothing more.
    psp.press(Key::Ok);
    CHECK(!psp.app->take_start());
    psp.again();
    const auto games = psp.played();
    CHECK(psp.next() == "Beta" && games.games().size() == 2 && games.games()[0].times == 2);
}

// Before Wi-Fi, without a server, and before anybody has looked at the stick.
TEST(it_is_there_at_once_and_starts_without_a_server) {
    Player psp;
    psp.begin().play("Alpha");
    psp.end();
    psp.off();
    bool looked = false;
    psp.files.before = [&](std::string_view call, const std::string& path) { looked = looked || (call == "list" && path != "ms0:/ISO" && (has(path, "ISO") || has(path, "ROMs") || has(path, "GAME"))); };
    psp.make();
    CHECK(psp.tiles() == Strings({"My games"}));  // the first picture waits for nothing
    psp.jobs_until([&] { return psp.next() == "Alpha"; });
    CHECK(psp.view().cursor == 0 && !looked);
    psp.seen();
    psp.app->key(Key::Ok);
    CHECK(psp.view().waiting && has(psp.view().message, "Looking at the memory stick") && label(psp.view(), Key::Back) == "Back" && psp.view().keys.size() == 1);
    std::optional<rb::GameStart> start;
    psp.jobs_until([&] { return start || (start = psp.app->take_start()); });
    CHECK(start->file == "ms0:/ISO/Alpha.iso" && !looked);
}

// The server has the connection and says nothing. The consoles come all the same when the game doesn't start.
TEST(it_does_not_wait_for_the_server) {
    for (const bool here : {true, false}) {
        Player psp;
        psp.begin().play("Alpha");
        psp.end();
        std::erase_if(psp.files.files, [](const auto& file) { return has(file.first, "/lists/"); });
        if (!here) psp.erase("ms0:/ISO/Alpha.iso");
        const auto hold = [&](bool on) {
            const std::lock_guard lock(psp.site.mutex);
            psp.site.hold = on;
            psp.site.changed.notify_all();
        };
        const auto until = [](const auto& done) {
            for (int i = 0; i < 1000 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return done();
        };
        const auto asks = [&] {
            const std::lock_guard lock(psp.site.mutex);
            return psp.site.held > 0;
        };
        hold(true);
        psp.make();
        std::atomic<bool> over = false;
        std::thread jobs([&] {
            while (!over)
                if (!psp.app->work(Worker::Jobs)) std::this_thread::yield();
        });
        CHECK(until(asks) && psp.next() == "Alpha" && psp.view().tiles.size() == 2);
        psp.seen();
        psp.app->key(Key::Ok);
        if (here) {
            std::optional<rb::GameStart> start;
            CHECK(until([&] { return start || (start = psp.app->take_start()); }) && start->file == "ms0:/ISO/Alpha.iso");
        } else {
            CHECK(until([&] { return psp.view().message == "Alpha isn't on the memory stick any more."; }) && until(asks));
            CHECK(psp.next().empty() && !psp.view().waiting);
            hold(false);
            CHECK(until([&] { return psp.view().tiles.size() == 4; }) && has(psp.view().message, "Alpha"));
        }
        hold(false);
        over = true;
        jobs.join();
    }
}

TEST(the_last_one_is_gone) {
    Player psp;
    psp.begin().play("Alpha").again().play("My disc").again().play("Beta").again();
    CHECK(psp.next() == "Beta");
    // The app doesn't know it yet.
    psp.erase("ms0:/ISO/Beta.iso");
    CHECK(!psp.start_it() && psp.view().message == "Beta isn't on the memory stick any more." && !psp.view().waiting);
    CHECK(psp.next() == "My disc" && psp.at_cursor() == "Continue" && psp.view().kind == Kind::Home);
    // The next one isn't started by a press that was meant for the one before.
    psp.end();
    psp.start();
    psp.seen();
    psp.erase("ms0:/ISO/Mine.iso");
    psp.app->key(Key::Ok);
    psp.jobs_until([&] { return psp.next() == "Alpha"; });
    psp.end();
    psp.start().press(Key::Ok);
    CHECK(!psp.app->take_start());
    CHECK(psp.seen().next() == "Alpha" && psp.start_it());
    // The app was closed meanwhile.
    psp.end();
    psp.erase("ms0:/ISO/Alpha.iso");
    CHECK(psp.again(false).next().empty() && psp.at_cursor() == "My games");
}

// It isn't there any more as soon as the player has said so.
TEST(the_last_one_is_deleted_here) {
    Player psp;
    psp.begin().play("Beta").again().play("Alpha").again();
    psp.open_platform("My games");
    psp.to_game("Alpha").press(Key::Ok).go_to("Delete").press(Key::Ok).press({Key::Right, Key::Ok});
    psp.home();
    CHECK(psp.next() == "Beta");
    psp.download().pass(3);
    CHECK(psp.seen().next() == "Beta" && !psp.holds("ms0:/ISO/Alpha.iso") && psp.at_cursor() == "My games");
    psp.go_to_tile("Continue");
    CHECK(psp.start_it()->file == "ms0:/ISO/Beta.iso");
}

// Its files are only whole once it has arrived.
TEST(while_it_is_downloaded_again) {
    Player psp;
    psp.begin().play("Beta").again().play("Alpha").again();
    psp.queue("Alpha", "Get again");
    CHECK(psp.next() == "Beta");
}

// The clock was never set, is set back, or stands still.
TEST(the_clock_is_wrong) {
    for (const uint64_t second : {uint64_t{0}, uint64_t{1000}, uint64_t{1}}) {
        Player psp;
        psp.clock = 5'000'000;
        psp.begin().play("Alpha");
        psp.end();
        psp.clock = second;
        psp.start();
        psp.seen().play("Beta").again();
        CHECK(psp.next() == "Beta" && psp.start_it()->file == "ms0:/ISO/Beta.iso");
        psp.end();
        psp.clock = 9'000'000'000;
        psp.start();
        CHECK(psp.next() == "Beta");
        psp.seen().play("Gamma");
        psp.end();
        psp.clock = second;
        psp.start();
        CHECK(psp.next() == "Gamma");
    }
}

TEST(the_program_of_the_last_time) {
    Player psp;
    for (const char* core : {"snes9x2002", "snes9x2005", "catsfc"}) psp.put_core(core);
    psp.begin().play("Kid", "snes9x2002").again();
    auto start = psp.start_it();
    CHECK(start && start->kind == rb::StartKind::RetroArch && start->file.ends_with("snes9x2002_libretro.PBP") && start->program == "core snes9x2002");
    // Also when the setting is another one since.
    psp.end();
    psp.put(data + "/play-with.txt", "play with 1\nsnes\tcore catsfc\n");
    psp.start();
    start = psp.seen().start_it();
    CHECK(start && start->program == "core snes9x2002");

    // It is gone: another one is never started without a question.
    psp.end();
    psp.erase("ms0:/PSP/GAME/RETROARCH/cores/snes9x2002_libretro.PBP");
    psp.start();
    CHECK(!psp.seen().start_it() && psp.view().detail == "Play with" && has(psp.view().message, "snes9x2002 isn't there now"));
    CHECK(psp.press(Key::Back).view().kind == Kind::Home && psp.next() == "Kid" && psp.view().message.empty());
    psp.press(Key::Ok).go_to("catsfc").press(Key::Ok);
    start = psp.app->take_start();
    CHECK(start && start->program == "core catsfc");
    CHECK(psp.again().start_it()->program == "core catsfc");

    // Also when only one is left, and with none it says so.
    psp.end();
    psp.erase("ms0:/PSP/GAME/RETROARCH/cores/catsfc_libretro.PBP");
    psp.start();
    CHECK(!psp.seen().start_it() && psp.view().detail == "Play with" && psp.view().rows.size() == 1);
    psp.end();
    psp.erase("ms0:/PSP/GAME/RETROARCH/cores/snes9x2005_libretro.PBP");
    psp.start();
    CHECK(!psp.seen().start_it() && has(psp.view().message, "RetroArch") && psp.view().kind == Kind::Home && psp.next() == "Kid");
}

// The disc of the last time, without the question.
// Whatever is set for the game since: the player goes on where they were.
TEST(the_program_of_the_last_time_and_one_for_this_game) {
    Player psp;
    for (const char* core : {"snes9x2002", "snes9x2005"}) psp.put_core(core);
    psp.begin().play("Kid", "RetroArch: snes9x2005");
    psp.end();
    const std::string key = rb::game_key(rb::server_mark(origin), 0);
    std::string id;
    for (const auto& game : psp.site.games)
        if (game.name == "Kid") id = std::to_string(game.id);
    psp.put(data + "/play-with.txt", "play with 1\n" + key.substr(0, key.size() - 1) + id + "\tcore snes9x2002\tRetroArch: snes9x2002\n");
    psp.start();
    psp.seen();
    psp.press(Key::Ok);
    const auto start = psp.app->take_start();
    CHECK(start && start->file.ends_with("snes9x2005_libretro.PBP"));
    psp.again();
    psp.home().open_platform("My games");
    psp.to_game("Kid").press(Key::Ok);
    CHECK(row(psp.view(), "Always with").detail == "RetroArch: snes9x2002");
    psp.press(Key::Ok);
    const auto page = psp.app->take_start();
    CHECK(page && page->file.ends_with("snes9x2002_libretro.PBP"));
}

TEST(one_of_several_discs) {
    Player psp;
    psp.site.games.push_back({90, "Saga", "snes", {{901, "Saga (Disc 1).sfc", 1000}, {902, "Saga (Disc 2).sfc", 1000}}, true, "Saga"});
    psp.put_core("snes9x2005");
    for (const char* disc : {"1", "2"}) psp.put(std::string("ms0:/ROMs/snes/Saga (Disc ") + disc + ").sfc", "game");
    psp.begin().play("Saga", "Disc 2").again();
    CHECK(psp.start_it()->from.path == "ms0:/ROMs/snes/Saga (Disc 2).sfc");
    // The other one is another disc, so the player is asked.
    psp.end();
    psp.erase("ms0:/ROMs/snes/Saga (Disc 2).sfc");
    psp.start();
    CHECK(!psp.seen().start_it() && psp.view().detail == "Which one?" && psp.view().rows.size() == 1);
    psp.press(Key::Ok);
    CHECK(psp.app->take_start()->from.path == "ms0:/ROMs/snes/Saga (Disc 1).sfc");
}

TEST(an_own_game_and_another_file_in_its_place) {
    Player psp;
    psp.begin().play("Alpha").again().play("My disc").again();
    CHECK(psp.next() == "My disc" && psp.view().tiles[0].coverReady);
    CHECK(psp.start_it()->file == "ms0:/ISO/Mine.iso");
    psp.again();
    psp.put("ms0:/ISO/Mine.iso", a_named_disc("Another disc") + std::string(5000, 'x'));
    psp.app->key(Key::Ok);
    bool other = false;
    psp.jobs_until([&] { return !(other = has(psp.view().message, "has changed")) ? !psp.view().waiting : true; });
    CHECK(other && !psp.app->take_start() && psp.next() == "Alpha");
    psp.settle();
    CHECK(psp.next() == "Another disc" && !psp.app->take_start());  // by its own name
}

TEST(another_stick) {
    Player psp;
    psp.put_core("snes9x2005");
    psp.begin().play("Kid").again().play("Beta").again();
    const auto first = psp.files.files;
    const auto wake = [&] {
        psp.app->hold("sleep");
        psp.clock += 20;
        psp.app->hold("");
    };
    psp.erase("ms0:/ISO/Beta.iso");
    psp.put(data + "/install-id.txt", std::string(32, 'b'));
    psp.put(playedFile, "its own");
    wake();
    psp.settle();
    CHECK(psp.next() == "Kid" && psp.at_cursor() == "Continue");
    psp.files.files = first;
    wake();
    psp.settle();
    CHECK(psp.next() == "Beta");

    // It is out: the tile stays, and nothing starts.
    psp.files.noDrives.insert("ms0:");
    wake();
    psp.settle();
    CHECK(psp.seen().next() == "Beta" && !psp.start_it() && psp.view().message == away && psp.next() == "Beta");
    psp.files.noDrives.erase("ms0:");
    psp.pass(12);
    CHECK(psp.seen().start_it()->file == "ms0:/ISO/Beta.iso");
    // The other one has another list of what was played.
    psp.end();
    psp.put(playedFile, "nonsense");
    psp.start();
    CHECK(psp.next().empty() && psp.at_cursor() == "My games");
}

TEST(the_cursor_stays_when_the_tile_comes_later) {
    Player psp;
    psp.begin().play("Alpha");
    psp.end();
    // The player has opened My games before anything was known, and comes back.
    psp.make();
    psp.app->key(Key::Ok);
    CHECK(psp.view().title == "My games");
    psp.settle();
    psp.press(Key::Back);
    CHECK(psp.next() == "Alpha" && psp.at_cursor() == "My games" && psp.view().cursor == 1);
    // On a console, whose list the server changes too.
    psp.end();
    psp.make();
    psp.site.platforms.insert(1, R"({"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":3},)");
    bool moved = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (moved || call != "write_atomic" || !path.ends_with("/consoles")) return;
        moved = true;
        for (int i = 0; i < 3; ++i) psp.app->key(Key::Right);
        CHECK(psp.at_cursor() == "PlayStation");
    };
    psp.settle();
    CHECK(moved && psp.at_cursor() == "PlayStation" && psp.view().tiles.size() == 6);
    // When the tile goes, the others move up and the cursor goes along.
    psp.erase("ms0:/ISO/Alpha.iso");
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.settle();
    CHECK(psp.next().empty() && psp.at_cursor() == "PlayStation");
}

// The consoles are loaded again while the player is on My games: that never puts the cursor on Continue.
TEST(home_that_is_loaded_again) {
    Player psp;
    psp.begin().play("Alpha");
    psp.end();
    std::erase_if(psp.files.files, [](const auto& file) { return has(file.first, "/lists/"); });
    psp.off();
    psp.start();
    CHECK(psp.tiles() == Strings({"Continue", "My games"}) && psp.at_cursor() == "Continue");
    psp.press(Key::Right);
    psp.off(false);
    psp.app->network_back();
    CHECK(psp.at_cursor() == "My games");
    psp.settle();
    CHECK(psp.at_cursor() == "My games" && psp.view().tiles.size() == 5);
}

// X in the moment when another tile comes is still meant for the one before.
TEST(a_press_that_was_meant_for_something_else) {
    Player psp;
    psp.begin().play("Alpha");
    psp.end();
    psp.make();
    CHECK(psp.at_cursor() == "My games");
    psp.jobs_until([&] { return !psp.next().empty(); });
    psp.app->key(Key::Ok);
    psp.settle();
    CHECK(!psp.app->take_start() && psp.view().message.empty() && psp.view().kind == Kind::Home);
    CHECK(psp.seen().start_it());
}

TEST(the_player_goes_on_meanwhile) {
    for (const Key key : {Key::Back, Key::Right, Key::NextTab, Key::Downloads, Key::Search}) {
        Player psp;
        psp.begin().play("Alpha").again();
        psp.app->key(Key::Ok);
        CHECK(psp.view().waiting);
        psp.app->key(Key::Ok);  // twice is once
        CHECK(psp.view().waiting);
        psp.app->key(key);
        CHECK(!has(psp.view().message, "Looking") && !psp.view().waiting);
        if (key == Key::Back) CHECK(psp.at_cursor() == "Continue");
        if (key == Key::Right) CHECK(psp.at_cursor() == "My games");
        if (key == Key::NextTab || key == Key::Downloads) CHECK(psp.view().title == "Downloads");
        if (key == Key::Search) CHECK(psp.view().keyboard);
        psp.settle();
        CHECK(!psp.app->take_start() && psp.view().message.find("Starting") == std::string::npos);
    }
}

// From then on the app ends.
TEST(nothing_ends_a_start) {
    Player psp;
    psp.begin().play("Alpha").again();
    psp.app->key(Key::Ok);
    psp.jobs_until([&] { return psp.view().message == "Starting Alpha"; });
    CHECK(psp.view().keys.empty());
    for (const Key key : {Key::Back, Key::Right, Key::NextTab, Key::Ok}) psp.app->key(key);
    CHECK(psp.view().kind == Kind::Home && psp.view().message == "Starting Alpha" && psp.at_cursor() == "Continue");
    std::optional<rb::GameStart> start;
    psp.jobs_until([&] { return start || (start = psp.app->take_start()); });
    CHECK(start->file == "ms0:/ISO/Alpha.iso");
}

// Its look runs out of memory once the player has pressed Back and X again.
TEST(an_older_try_fails_and_this_one_starts) {
    Player psp;
    psp.begin().play("Alpha").again();
    bool failed = false;
    psp.files.before = [&](std::string_view, const std::string&) {
        if (std::exchange(failed, true)) return;
        psp.app->key(Key::Back);
        psp.app->key(Key::Ok);
        throw std::bad_alloc();
    };
    psp.app->key(Key::Ok);
    std::optional<rb::GameStart> start;
    psp.jobs_until([&] { return start || (start = psp.app->take_start()); });
    CHECK(failed && start->file == "ms0:/ISO/Alpha.iso");
}

// The PSP slept, and a PC has put another file there.
TEST(another_file_in_the_place_of_a_game_of_romm) {
    Player psp;
    psp.begin().play("Beta").again().play("Alpha").again();
    psp.put("ms0:/ISO/Alpha.iso", an_iso("", 50'000));
    psp.app->key(Key::Ok);
    psp.jobs_until([&] { return !psp.view().waiting; });
    CHECK(!psp.app->take_start() && has(psp.view().message, "Alpha's file has changed"));
}

TEST(it_asks_as_play_does) {
    Player psp;
    bool isOff = true;
    psp.extraMemoryOff = [&] { return isOff; };
    psp.put_core("snes9x2005");
    psp.begin();
    psp.open_platform("My games");
    psp.to_game("Kid").press({Key::Ok, Key::Ok});
    CHECK(psp.view().asks);
    psp.press({Key::Right, Key::Ok});
    CHECK(psp.app->take_start());
    psp.again();
    CHECK(!psp.start_it() && psp.view().asks && has(psp.view().message, "Extra Memory"));
    CHECK(psp.press(Key::Back).view().kind == Kind::Home && !psp.view().asks && psp.view().message.empty());
    psp.seen().press(Key::Ok).press({Key::Right, Key::Ok});
    CHECK(psp.app->take_start());
    // And before downloads stop.
    isOff = false;
    psp.again();
    psp.queue("Beta", "Get again");
    psp.go_to_tile("Continue");
    CHECK(!psp.start_it() && psp.view().asks && has(psp.view().message, "Downloads stop"));
}

TEST(no_continue_where_the_psp_cannot_start_games) {
    Player psp;
    psp.begin().play("Alpha");
    psp.startsGames = false;
    CHECK(psp.again().next().empty());
}

// At each call for the drive while the game is looked for.
TEST(no_memory_while_it_looks) {
    int calls = 0, most = 1;
    for (int fail = 0; fail <= most; ++fail) {
        Player psp;
        psp.put_core("snes9x2005");
        psp.begin().play("Kid").again();
        calls = 0;
        psp.files.before = [&](std::string_view, const std::string&) {
            if (++calls == fail) throw std::bad_alloc();
        };
        psp.app->key(Key::Ok);
        bool started = false;
        for (int i = 0; i < 50 && psp.view().waiting && !(started = psp.app->take_start().has_value()); ++i) psp.app->work(Worker::Jobs);
        psp.files.before = nullptr;
        if (fail == 0) most = calls;
        if (!started) CHECK(!psp.view().waiting && has(psp.view().message, "ran out of memory"));
        if (!started) CHECK(psp.settle().view().kind == Kind::Home && psp.seen().next() == "Kid" && psp.start_it());
    }
    CHECK(most > 5);
}

TEST_MAIN
