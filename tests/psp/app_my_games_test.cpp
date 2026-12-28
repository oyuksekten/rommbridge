// My games: its tile on Home, the list and its pages, and what is kept of it. All names are made up.
#include "../../core/source/disc_ids.hpp"
#include "../../core/source/my_games.hpp"
#include "../../core/source/played.hpp"
#include "app_tools_psp.hpp"

#include <atomic>
#include <chrono>
#include <thread>

using Strings = std::vector<std::string>;

namespace {

const std::string away = "The memory stick can't be read now.", gone = "This game isn't on the memory stick any more.";
const std::string playedFile = data + "/played.dat", indexFile = data + "/my-games-" + rb::server_mark(origin) + ".dat";

struct Mine : Psp {
    Mine() {
        startsGames = true;
        extraMemoryOff = [] { return false; };
        packCover = [](const std::string& file, bool&) { return file; };
        add("Kid", 1000, "snes", ".sfc");
    }
    Mine& begin() {
        start();
        return *this;
    }
    // The lists of both consoles were seen once, and with them what is on the stick.
    Mine& seen(const std::string& games = "4 games") {
        put_all();
        begin();
        for (const char* console : {"PSP", "Super Nintendo"}) open_platform(console).press(Key::Back);
        CHECK(tile().detail == games);
        return *this;
    }
    // The app is closed and opened again. online: whether the server answers.
    Mine& again(bool online = true) {
        app->stop();
        while (app->work(Worker::Jobs)) {}
        off(!online);
        ++clock;
        start();
        return *this;
    }
    void end() {
        app->stop();
        while (app->work(Worker::Jobs)) {}
    }
    // The PSP sleeps, and somebody can take the stick meanwhile.
    Mine& wake() {
        app->hold("sleep");
        app->hold("");
        pass(15);
        return *this;
    }
    void other_stick() {
        for (const char* name : {"Alpha", "Beta", "Gamma"}) files.files.erase(std::string("ms0:/ISO/") + name + ".iso");
        put(data + "/install-id.txt", std::string(32, 'b'));
    }
    void lists_off() { files.write_atomic(data + "/save-lists.txt", "don't save\n"); }
    void off(bool isOff = true) {
        site.nets.clear();
        if (isOff) site.nets[origin] = rb::Net::Offline;
    }
    Tile tile() const { return my_games_tile(); }
    Mine& home() {
        for (int i = 0; i < 5 && view().kind != Kind::Home; ++i) press(Key::Back);
        return *this;
    }
    Mine& open() {
        home();
        open_platform("My games");
        CHECK(view().title == "My games" && view().kind == Kind::Library);
        return *this;
    }
    // Without "Surprise me", which app_surprise_test.cpp is about.
    std::vector<Cell> games() const {
        std::vector<Cell> all = view().cells;
        std::erase_if(all, [](const Cell& cell) { return cell.id == rb::surpriseId; });
        return all;
    }
    Strings names() const {
        Strings all;
        for (const Cell& cell : games()) all.push_back(cell.name);
        return all;
    }
    Mine& to_page(const std::string& name) {
        to_game(name).press(Key::Ok);
        CHECK(view().kind == Kind::Game && view().title == name);
        return *this;
    }
    // From its page.
    std::optional<rb::GameStart> play() {
        CHECK(row_at_cursor() == "Play");
        press(Key::Ok);
        return app->take_start();
    }
    void put_all() {
        for (Game& game : site.games) game.files[0].size = game.slug == "psp" ? 40'000 : 1000;
        for (const char* name : {"Alpha", "Beta", "Gamma"}) put(std::string("ms0:/ISO/") + name + ".iso", an_iso("", 40'000));
        put("ms0:/ROMs/snes/Kid.sfc", std::string(1000, 'k'));
    }
    // Until this is true, one piece of work of the Jobs thread after the other.
    template <typename Done>
    void jobs_until(const Done& done) {
        for (int i = 0; i < 300 && !done(); ++i) app->work(Worker::Jobs);
        CHECK(done());
    }
};

Cell at_cursor(const View& view) { return view.cells.at(static_cast<size_t>(view.cursor)); }
bool holds_text(const View& view, const std::string& text) { return std::ranges::contains(view.rows, text, &Row::text); }

}  // namespace

TEST(my_games_is_the_first_tile) {
    Mine psp;
    psp.begin();
    const View home = psp.view();
    CHECK(home.tiles.size() == 4 && home.total == 4 && home.cursor == 0 && label(home, Key::Ok) == "Open");
    CHECK(home.tiles[0].name == "My games" && home.tiles[0].detail == "No games yet" && home.tiles[0].usable && home.tiles[0].icon.empty());
    CHECK(home.tiles[1].name == "PSP" && home.tiles[1].symbol == rb::RowIcon::None && home.tiles[0].symbol != rb::RowIcon::None);
    psp.open();
    CHECK(psp.view().cells.empty() && has(psp.view().message, "There is no game on this PSP yet") && !psp.view().waiting);
    CHECK(label(psp.view(), Key::Ok).empty());
    CHECK(psp.press(Key::Back).view().kind == Kind::Home && psp.view().cursor == 0);
}

TEST(a_download_is_there_at_once_and_after_a_restart_without_a_server) {
    Mine psp;
    psp.begin();
    psp.download_one("Alpha").download();
    psp.home();
    CHECK(psp.tile().detail == "1 game");
    psp.open_platform("Super Nintendo").press({Key::Ok, Key::Ok}).download();
    psp.home();
    CHECK(psp.tile().detail == "2 games");
    CHECK(psp.holds(indexFile) && !has(psp.files.files.at(indexFile).data, "romm.example"));

    psp.again(false);
    CHECK(psp.tile().detail == "2 games");
    psp.open();
    CHECK(psp.names() == Strings({"Alpha", "Kid"}) && psp.view().detail == "2 games" && psp.view().bar.empty() && psp.view().message.empty());
    CHECK(psp.games()[0].console == "PSP" && psp.games()[1].console == "Super Nintendo" && psp.games()[0].onThisPs3);
    psp.to_page("Kid");
    CHECK(psp.view().detail == "Super Nintendo" && holds_text(psp.view(), "Get again") && holds_text(psp.view(), "Delete"));
    psp.press(Key::Back);
    const auto start = psp.to_page("Alpha").play();
    CHECK(start && start->file == "ms0:/ISO/Alpha.iso");
}

// Before anybody has asked the server or looked at the stick.
TEST(it_is_there_before_the_server_and_the_stick) {
    Mine psp;
    psp.seen();
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}

    // At the first look at the stick, and at the first question for the server.
    bool looked = false, shown = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        looked = looked || (call == "list" && (has(path, "ISO") || has(path, "ROMs")));
        if (call == "write_atomic" && path.ends_with("/consoles")) shown = psp.tile().detail == "4 games";
    };
    psp.site.platforms.insert(1, R"({"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":3},)");  // so that it is written
    psp.make();
    CHECK(psp.view().kind == Kind::Home && psp.tile().name == "My games" && psp.tile().detail.empty());
    psp.jobs_until([&] { return psp.tile().detail == "4 games"; });
    CHECK(shown && !looked);
    psp.app->key(Key::Ok);
    CHECK(psp.names() == Strings({"Alpha", "Beta", "Gamma", "Kid"}));
    psp.app->key(Key::Ok);
    CHECK(psp.view().title == "Alpha" && psp.row_at_cursor() == "Play" && !looked);
}

// The server has the connection and says nothing, as at each start with RomM off.
TEST(play_does_not_wait_for_the_server) {
    for (const bool here : {true, false}) {
        Mine psp;
        psp.seen();
        psp.end();
        if (!here) psp.files.files.erase("ms0:/ISO/Alpha.iso");
        psp.site.platforms.insert(1, R"({"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":3},)");
        psp.make();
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
        std::atomic<bool> over = false;
        std::thread jobs([&] {
            while (!over)
                if (!psp.app->work(Worker::Jobs)) std::this_thread::yield();
        });
        CHECK(until(asks) && psp.tile().detail == "4 games");
        for (int i = 0; i < 2; ++i) psp.app->key(Key::Ok);
        CHECK(psp.view().title == "Alpha" && psp.row_at_cursor() == "Play");
        psp.app->key(Key::Ok);
        if (here) {
            std::optional<rb::GameStart> start;
            CHECK(until([&] { return start || (start = psp.app->take_start()); }) && start->file == "ms0:/ISO/Alpha.iso");
            CHECK(psp.view().message == "Starting Alpha");
        } else {
            CHECK(until([&] { return psp.view().message == gone; }) && until(asks));
            // It was asked again by itself.
            hold(false);
            for (int i = 0; i < 2; ++i) psp.app->key(Key::Back);
            CHECK(until([&] { return psp.view().tiles.size() == 5; }) && psp.view().message.empty());
        }
        hold(false);
        over = true;
        jobs.join();
    }
}

// The scan at the start, with many folders on the stick.
TEST(play_does_not_wait_for_the_scan) {
    for (const bool here : {true, false}) {
        Mine psp;
        for (int i = 0; i < 60; ++i) psp.put("ms0:/ISO/Folder " + std::to_string(i) + "/Other.iso", an_iso("", 40'000));
        std::vector<long long> scans;
        psp.log = [&](const char* text, long long number) {
            if (std::string(text) == "memory stick looked through in ms:") scans.push_back(number);
        };
        psp.seen("64 games");
        CHECK(scans.size() == 1 && scans[0] >= 0);
        psp.end();
        if (!here) psp.files.files.erase("ms0:/ISO/Alpha.iso");
        psp.make();
        int lists = 0;
        bool pressed = false;
        psp.files.before = [&](std::string_view call, const std::string& path) {
            if (call != "list" || !path.starts_with("ms0:/ISO/Folder")) return;
            ++lists;
            if (std::exchange(pressed, true)) return;
            for (int i = 0; i < 3; ++i) psp.app->key(Key::Ok);
        };
        std::optional<rb::GameStart> start;
        for (int i = 0; i < 300 && !start && psp.app->work(Worker::Jobs); ++i) start = psp.app->take_start();
        CHECK(pressed);
        if (here) {
            CHECK(start && start->file == "ms0:/ISO/Alpha.iso" && lists == 1);
        } else {
            // It is gone, and the scan was made in full after that.
            CHECK(!start && psp.view().message == gone && lists > 60);
            CHECK(psp.home().tile().detail == "63 games" && scans.size() > 1);
        }
    }
}

// A copy that the player has put into a folder of their own: Play finds it by the index.
TEST(play_during_the_scan_of_a_game_in_another_folder) {
    Mine psp;
    psp.put("ms0:/ISO/RPG/Alpha.iso", an_iso("ABCD-12345", 40'000));
    psp.put("ms0:/PSP/GAME/Other/EBOOT.PBP", "no game");
    psp.begin();
    psp.open_platform("PSP").press(Key::Back);
    psp.end();
    psp.make();
    bool pressed = false, further = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "list" || !path.starts_with("ms0:/")) return;
        if (path == "ms0:/ISO" && !std::exchange(pressed, true))
            for (int i = 0; i < 3; ++i) psp.app->key(Key::Ok);
        further = further || path == "ms0:/PSP/GAME/Other";
    };
    std::optional<rb::GameStart> start;
    for (int i = 0; i < 300 && !start && psp.app->work(Worker::Jobs); ++i) start = psp.app->take_start();
    CHECK(pressed && start && start->file == "ms0:/ISO/RPG/Alpha.iso" && !further);
}

// The button is there from the start on, but the game isn't.
TEST(a_game_that_was_deleted_elsewhere) {
    Mine psp;
    psp.seen();
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    psp.files.files.erase("ms0:/ISO/Alpha.iso");

    psp.make();
    psp.jobs_until([&] { return !psp.tile().detail.empty(); });
    for (int i = 0; i < 2; ++i) psp.app->key(Key::Ok);
    CHECK(psp.view().title == "Alpha" && psp.row_at_cursor() == "Play");
    psp.press(Key::Ok);
    CHECK(!psp.app->take_start() && psp.view().message == gone && !holds_text(psp.view(), "Play"));
    CHECK(psp.press(Key::Back).view().title == "My games" && psp.names() == Strings({"Beta", "Gamma", "Kid"}));

    // Nobody plays it: the look behind the first page finds out.
    psp.files.files.erase("ms0:/ISO/Beta.iso");
    psp.again(false);
    CHECK(psp.tile().detail == "2 games");
    CHECK(psp.again(false).tile().detail == "2 games");
}

TEST(a_game_that_is_deleted_here_leaves_the_list) {
    Mine psp;
    psp.seen();
    psp.open().to_page("Beta").go_to("Delete").press(Key::Ok);
    CHECK(psp.view().asks);
    psp.press({Key::Down, Key::Ok}).download();
    CHECK(!psp.holds("ms0:/ISO/Beta.iso") && psp.view().title == "Beta" && !holds_text(psp.view(), "Play"));
    psp.press(Key::Back);
    CHECK(psp.names() == Strings({"Alpha", "Gamma", "Kid"}) && psp.view().cells[static_cast<size_t>(psp.view().cursor)].name == "Gamma");

    // Several, with ticks.
    psp.select({"Alpha", "Kid"}).press(Key::Downloads).go_to("Delete").press(Key::Ok);
    CHECK(psp.view().asks);
    psp.press({Key::Down, Key::Ok}).download();
    CHECK(psp.names() == Strings({"Gamma"}) && label(psp.view(), Key::Downloads) == "Downloads");
    CHECK(psp.home().tile().detail == "1 game" && psp.again(false).tile().detail == "1 game");
}

TEST(last_played_is_first_whatever_the_clock_says) {
    Mine psp;
    psp.seen();
    psp.clock = 900'000;
    CHECK(psp.open().to_page("Beta").play());
    psp.clock = 5000;  // set back
    psp.again(false);
    CHECK(psp.open().names() == Strings({"Beta", "Alpha", "Gamma", "Kid"}));
    CHECK(psp.to_page("Gamma").play());
    psp.again(false);
    CHECK(psp.open().names() == Strings({"Gamma", "Beta", "Alpha", "Kid"}));

    rb::PlayedGames played;
    played.take(*rb::read_played(psp.files));
    CHECK(played.games().size() == 2 && played.games()[0].file == "ms0:/ISO/Gamma.iso" && played.games()[0].program.empty() && played.games()[0].times == 1);
    CHECK(!has(psp.files.files.at(playedFile).data, "romm.example"));
}

TEST(the_program_is_noted_too) {
    Mine psp;
    psp.put("ms0:/PSP/GAME/RETROARCH/cores/snes9x2005_libretro.PBP", "core");
    psp.seen();
    CHECK(psp.open().to_page("Kid").play());
    rb::PlayedGames played;
    played.take(*rb::read_played(psp.files));
    CHECK(played.games().size() == 1 && !played.games()[0].program.empty() && played.games()[0].file == "ms0:/ROMs/snes/Kid.sfc");
}

TEST(what_was_played_is_written_before_the_game_starts) {
    Mine psp;
    psp.seen();
    psp.open().to_page("Alpha");
    psp.app->key(Key::Ok);
    for (int i = 0; i < 50; ++i) {
        const bool written = psp.holds(playedFile);
        if (psp.app->take_start()) {
            CHECK(written);
            return;
        }
        psp.app->work(Worker::Jobs);
    }
    CHECK(!"it never started");
}

TEST(a_failed_write_never_stops_the_start) {
    for (const std::string call : {"write_atomic", "read"}) {
        Mine psp;
        psp.seen();
        psp.open().to_page("Alpha");
        psp.files.before = [&](std::string_view name, const std::string& path) {
            if (name == call && (path == playedFile || path.ends_with("install-id.txt"))) psp.files.failAt = psp.files.calls + 1;
        };
        CHECK(psp.play() && !psp.holds(playedFile));
        psp.files.before = nullptr;
        psp.files.failAt = 0;
        psp.again(false);  // it is tried once more when the app closes
        CHECK(psp.holds(playedFile) && psp.open().names().at(0) == "Alpha");
    }
}

// Nothing is lost from a file that can't be read at the start.
TEST(a_file_of_played_games_that_cannot_be_read_stays) {
    Mine psp;
    psp.seen();
    CHECK(psp.open().to_page("Beta").play());
    const std::string before = psp.files.files.at(playedFile).data;
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (path == playedFile) psp.files.failAt = psp.files.calls + 1;
    };
    psp.again(false);
    CHECK(psp.open().names().size() == 4 && psp.to_page("Alpha").play());
    CHECK(psp.files.files.at(playedFile).data == before);
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    CHECK(psp.again(false).open().names() == Strings({"Beta", "Alpha", "Gamma", "Kid"}));
}

TEST(without_the_memory_stick) {
    Mine psp;
    psp.seen();
    psp.open().to_page("Alpha");
    psp.files.noDrives.insert("ms0:");
    psp.press(Key::Ok);
    CHECK(!psp.app->take_start() && psp.view().message == away);
    psp.press(Key::Back).pass(11);
    // A look has found out, and shows nothing that can't be started.
    psp.app->network_back();
    psp.settle();
    psp.files.noDrives.erase("ms0:");
    psp.pass(12);
    CHECK(psp.names() == Strings({"Alpha", "Beta", "Gamma", "Kid"}) && psp.view().message.empty());
}

TEST(a_stick_that_is_out_at_a_look) {
    Mine psp;
    psp.seen();
    psp.open();
    psp.files.noDrives.insert("ms0:");
    psp.app->hold("The PSP is going to sleep");
    psp.app->hold("");
    psp.pass(1);
    psp.home();
    psp.files.noDrives.erase("ms0:");
    psp.pass(12);
    CHECK(psp.tile().detail == "4 games");
    // It goes out while a finished game is looked for.
    psp.open();
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "list" && has(path, "ISO")) psp.files.noDrives.insert("ms0:");
    };
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.settle();
    psp.files.before = nullptr;
    CHECK(psp.view().cells.empty() && psp.view().message == away && !psp.view().waiting);
    CHECK(psp.home().tile().detail == "Can't be read");
    psp.files.noDrives.erase("ms0:");
    psp.pass(12);
    CHECK(psp.tile().detail == "4 games");
}

// The PSP slept meanwhile. The other one has this app too, with its own index.
TEST(another_stick) {
    Mine psp;
    psp.seen();
    const auto first = psp.files.files;
    for (const char* name : {"Alpha", "Beta", "Gamma"}) psp.files.files.erase(std::string("ms0:/ISO/") + name + ".iso");
    psp.put(data + "/install-id.txt", std::string(32, 'b'));
    psp.put(indexFile, "its own");
    psp.put(playedFile, "its own too");
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.settle();
    CHECK(psp.tile().detail == "1 game");  // what both have
    CHECK(psp.open().to_page("Kid").view().kind == Kind::Game);
    psp.pass(25);
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    CHECK(psp.files.files.at(indexFile).data == "its own" && psp.files.files.at(playedFile).data == "its own too");

    psp.files.files = first;
    psp.start();
    CHECK(psp.tile().detail == "4 games");
}

// Back in the same run of the app. Without saved lists only the index knows the games.
TEST(another_stick_and_back) {
    for (const bool lists : {true, false}) {
        Mine psp;
        if (!lists) psp.lists_off();
        psp.seen();
        const auto first = psp.files.files;
        psp.other_stick();
        CHECK(psp.wake().tile().detail == "1 game");
        psp.files.files = first;
        CHECK(psp.wake().tile().detail == "4 games");
        CHECK(psp.again(false).tile().detail == "4 games");
    }
}

// The PSP didn't sleep, and no look came while there was none. A look that finds something else than before notices it.
TEST(another_stick_without_a_sleep) {
    Mine psp;
    psp.lists_off();
    psp.seen();
    const auto first = psp.files.files;
    psp.other_stick();
    psp.files.files.erase("ms0:/ROMs/snes/Kid.sfc");
    psp.open_platform("Super Nintendo").press(Key::Back).pass(25);
    CHECK(psp.tile().detail == "No games yet");
    psp.files.files = first;
    psp.open_platform("Super Nintendo").press(Key::Back).pass(25);
    CHECK(psp.tile().detail == "4 games");
    CHECK(psp.again(false).tile().detail == "4 games");
}

TEST(an_index_that_cannot_be_read_once) {
    for (const bool lists : {true, false})
        for (const bool wakes : {true, false}) {
            Mine psp;
            if (!lists) psp.lists_off();
            psp.seen();
            if (!wakes) psp.end();
            const std::string before = psp.files.files.at(indexFile).data;
            bool failed = false;
            psp.files.before = [&](std::string_view, const std::string& path) {
                if (path == indexFile && !std::exchange(failed, true)) psp.files.failAt = psp.files.calls + 1;
            };
            if (wakes) psp.wake();
            else psp.start().pass(15);
            CHECK(psp.tile().detail == "4 games" && psp.files.files.at(indexFile).data == before);
            psp.files.before = nullptr;
            psp.files.failAt = 0;
            CHECK(psp.again(false).tile().detail == "4 games");
        }
}

// Nothing is written over it before that, whatever is downloaded meanwhile. In the end the app goes on without it.
TEST(an_index_that_can_never_be_read) {
    Mine psp;
    psp.lists_off();
    psp.seen();
    psp.files.files.erase("ms0:/ROMs/snes/Kid.sfc");
    psp.end();
    const std::string before = psp.files.files.at(indexFile).data;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (path == indexFile && call != "write_atomic") psp.files.failAt = psp.files.calls + 1;
    };
    psp.start().pass(15);
    CHECK(psp.tile().detail == "Can't be read");
    psp.open_platform("Super Nintendo").press({Key::Ok, Key::Ok}).download().pass(1);
    CHECK(psp.files.files.at(indexFile).data == before);
    psp.home().pass(100);
    // The others are on the stick, but nobody has seen now that they are RomM's.
    CHECK(psp.tile().detail == "4 games" && psp.files.files.at(indexFile).data != before);
    for (const Cell& cell : psp.open().games()) CHECK(cell.state == "On this PSP");
}

// "Try again" and Home itself read it once more each time. Only the time counts.
TEST(an_index_that_cannot_be_read_while_home_is_loaded_again) {
    Mine psp;
    psp.lists_off();
    psp.seen();
    psp.end();
    const std::string before = psp.files.files.at(indexFile).data;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (path == indexFile && call != "write_atomic") psp.files.failAt = psp.files.calls + 1;
    };
    psp.off();
    std::erase_if(psp.files.files, [](const auto& file) { return has(file.first, "/lists/"); });
    psp.start();
    for (int i = 0; i < 10; ++i) {
        psp.press(Key::Select);
        CHECK(psp.tile().detail == "Can't be read");
    }
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    CHECK(psp.files.files.at(indexFile).data == before);
    psp.pass(15);
    CHECK(psp.tile().detail == "4 games");
}

// Another stick is in, and whose it is can't be read when a look finds other games on it. Then the own one is back.
TEST(a_look_that_does_not_know_whose_stick_it_is) {
    Mine psp;
    psp.lists_off();
    psp.seen();
    const auto first = psp.files.files;
    psp.other_stick();
    int tries = 0;
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (!path.ends_with("install-id.txt")) return;
        ++tries;
        psp.files.failAt = psp.files.calls + 1;
    };
    psp.files.files.erase("ms0:/ROMs/snes/Kid.sfc");
    psp.open_platform("Super Nintendo").press(Key::Back).pass(25);
    CHECK(tries > 0 && tries < 20);
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    psp.files.files = first;
    psp.pass(25);
    CHECK(psp.tile().detail == "4 games" && psp.files.files.at(indexFile).data == first.at(indexFile).data);
    CHECK(psp.again(false).tile().detail == "4 games");
}

// The same file as before, so the stick is as it was when all games of the list were in the index.
TEST(a_deleted_game_that_is_copied_back) {
    Mine psp;
    psp.seen();
    const auto file = psp.files.files.at("ms0:/ISO/Beta.iso");
    psp.open().to_page("Beta").go_to("Delete").press({Key::Ok, Key::Down, Key::Ok}).download();
    CHECK(!psp.holds("ms0:/ISO/Beta.iso") && psp.home().tile().detail == "3 games");
    psp.end();
    psp.files.files["ms0:/ISO/Beta.iso"] = file;
    psp.start();
    CHECK(psp.tile().detail == "4 games" && psp.again(false).tile().detail == "4 games");
}

// The app goes on without My games, and Home has its consoles.
TEST(no_memory_for_the_index) {
    Mine psp;
    psp.seen();
    psp.end();
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (path == indexFile) throw std::bad_alloc();
    };
    psp.start();
    CHECK(psp.view().tiles.size() == 4 && psp.view().message.empty() && psp.tile().detail == "Can't be read");
    psp.files.before = nullptr;
    CHECK(psp.pass(15).view().tiles.at(0).detail == "4 games");
}

// Only its own drive's index may be written, so the app has to know which one that is.
TEST(an_install_id_that_cannot_be_read_at_the_start) {
    Mine psp;
    psp.put(data + "/install-id.txt", std::string(32, 'c'));
    psp.seen();
    psp.end();
    psp.files.files.erase("ms0:/ISO/Beta.iso");
    bool failed = false;
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (path.ends_with("install-id.txt") && !std::exchange(failed, true)) psp.files.failAt = psp.files.calls + 1;
    };
    const std::string before = psp.files.files.at(indexFile).data;
    psp.start().pass(15);
    CHECK(failed && psp.tile().detail == "3 games" && psp.files.files.at(indexFile).data != before);
}

// In one run of the app. The first try to write it fails, and the next one would come only after the other server is there.
TEST(what_is_not_saved_yet_when_the_server_changes) {
    Mine psp;
    psp.seen();
    psp.end();
    psp.files.files.erase("ms0:/ISO/Beta.iso");
    const std::string before = psp.files.files.at(indexFile).data;
    int writes = 0;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == indexFile && writes++ == 0) psp.files.failAt = psp.files.calls + 1;
    };
    psp.start();
    CHECK(psp.tile().detail == "3 games" && writes == 1 && psp.files.files.at(indexFile).data == before);
    psp.ask_to_disconnect().go_to("Disconnect").press(Key::Ok);
    CHECK(psp.view().title == "Your RomM server");
    psp.site.polls = {"approved"};
    psp.press(Key::Ok).type("https://other.example.com");
    for (int i = 0; i < 6 && psp.view().kind != Kind::Home; ++i) psp.pass(1);
    CHECK(psp.view().kind == Kind::Home && psp.tile().detail == "3 games");
    CHECK(writes == 2 && psp.files.files.at(indexFile).data != before);
}

TEST(sort_filter_and_search) {
    Mine psp;
    psp.seen();
    psp.open().press(Key::Sort);
    CHECK(psp.view().title == "Sort and filter" && psp.view().detail == "My games");
    psp.go_to("Console").press(Key::Ok);
    CHECK(psp.row_texts() == Strings({"Any", "PlayStation Portable", "Super Nintendo"}));
    psp.go_to("Super Nintendo").press({Key::Ok, Key::Back});
    CHECK(psp.names() == Strings({"Kid"}) && psp.view().detail == "Super Nintendo: 1 game");
    // Its only game goes: the filter stays, and says why there is nothing.
    psp.to_page("Kid").go_to("Delete").press({Key::Ok, Key::Down, Key::Ok}).download();
    psp.press(Key::Back);
    CHECK(psp.view().cells.empty() && psp.view().message == "No game matches the filters.\nHold SELECT to change them.");
    CHECK(label(psp.view(), Key::Ok) == "Clear filters" && !psp.press(Key::Ok).view().cells.empty() && psp.names().size() == 3);

    psp.press(Key::Search);
    CHECK(psp.view().keyboard->title == "Search my games");
    psp.type("ga");
    CHECK(psp.view().title == "Search: ga" && psp.names() == Strings({"Gamma"}) && psp.site.count("search_term") == 0);
    psp.press(Key::Search).type("zzz");
    CHECK(psp.view().cells.empty() && psp.view().message == "No games found.");
    CHECK(psp.press(Key::Back).view().title == "My games" && psp.names().size() == 3);

    psp.press(Key::Sort).go_to("Sort by").press(Key::Ok).go_to("Name A-Z").press({Key::Ok, Key::Back});
    CHECK(psp.view().letters == "ABG");
    psp.again(false);
    CHECK(psp.open().view().letters == "ABG");
}

TEST(the_libraries_keep_their_own_sort_and_filter) {
    Mine psp;
    psp.seen();
    psp.open_platform("PSP").sort_by("Largest first");
    const Strings before = psp.names();
    psp.press(Key::Back);
    psp.open().press(Key::Sort).go_to("Sort by").press(Key::Ok).go_to("Console").press({Key::Ok, Key::Back, Key::Back});
    CHECK(psp.open_platform("PSP").view().title == "PSP" && psp.names() == before && psp.view().total == 3);
}

// No page has shown them since. The lists that were saved know them.
TEST(games_that_were_copied_by_hand_are_found) {
    Mine psp;
    for (int i = 0; i < 120; ++i) psp.add("Many " + std::to_string(100 + i), 1000, "snes", ".sfc");
    psp.put("ms0:/ROMs/snes/Many 219.sfc", std::string(1000, 'k'));
    psp.begin();
    psp.open_platform("Super Nintendo");
    while (psp.view().first + psp.view().cursor + 1 < psp.view().total) psp.press(Key::Next);
    psp.press(Key::Back);
    CHECK(psp.tile().detail == "1 game");
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    psp.put("ms0:/ROMs/snes/Many 190.sfc", std::string(1000, 'k'));
    CHECK(psp.again(false).tile().detail == "2 games");

    // Nothing has changed, so no list is looked through.
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    int reads = 0;
    psp.files.before = [&](std::string_view call, const std::string& path) { reads += call == "read" && has(path, "/lists/") && path.ends_with(".games") && !has(path, "icons"); };
    psp.start();
    CHECK(psp.tile().detail == "2 games" && reads < 10);
}

// A saved list is looked through in steps. Of what the first step has looked for, something comes later, or that look fails.
TEST(a_look_through_a_list_that_is_disturbed) {
    for (const bool sleeps : {true, false}) {
        Mine psp;
        psp.site.platforms = R"([{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":250}])";  // the only one, so it is the next one again
        psp.site.games.clear();
        for (int i = 0; i < 250; ++i) psp.add("Many " + std::to_string(100 + i), 1000, "snes", ".sfc");
        psp.begin();
        psp.open_platform("Super Nintendo");
        while (psp.view().first + psp.view().cursor + 1 < psp.view().total) psp.press(Key::Next);
        psp.press(Key::Back);
        CHECK(psp.tile().detail == "No games yet");
        psp.end();
        psp.put("ms0:/ROMs/snes/Many 101.sfc", std::string(1000, 'k'));
        const std::string last = "ms0:/ROMs/snes/Many 349.sfc";
        if (!sleeps) psp.put(last, std::string(1000, 'k'));
        bool list = false, looked = false;
        psp.files.before = [&](std::string_view call, const std::string& path) {
            list = list || (call == "read" && has(path, "/lists/") && path.ends_with(".games"));
            if (call != "free_bytes" || !list || std::exchange(looked, true)) return;
            if (!sleeps) psp.files.failAt = psp.files.calls + 1;
        };
        psp.make();
        for (int i = 0; i < 300 && !looked; ++i) psp.app->work(Worker::Jobs);
        CHECK(looked);
        if (sleeps) {
            psp.put(last, std::string(1000, 'k'));
            psp.wake();
        }
        psp.pass(25);
        CHECK(psp.tile().detail == "2 games");
    }
}

TEST(two_servers) {
    Mine psp;
    psp.seen();
    CHECK(psp.tile().detail == "4 games" && psp.open().to_page("Beta").play());
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}

    const std::string elsewhere = "https://other.example.com:443";
    rb::save_account(psp.files, {elsewhere, "rmm_other", "device-9", std::string(32, 'a'), 40});
    const auto games = psp.site.games;
    psp.site.games = {{11, "Other game", "snes", {{111, "Kid.sfc", 1000}}, true, "Kid.sfc"}};
    psp.start();
    // The files are on the stick, whatever server has them, and what was played is known.
    CHECK(psp.tile().detail == "4 games" && psp.open().names() == Strings({"Beta", "Alpha", "Gamma", "Kid"}) && !holds_text(psp.to_page("Beta").view(), "Delete"));
    psp.home().open_platform("Super Nintendo").press(Key::Back);
    CHECK(psp.tile().detail == "4 games" && psp.open().names() == Strings({"Beta", "Alpha", "Gamma", "Other game"}));
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}

    rb::save_account(psp.files, {origin, oldToken, "device-7", std::string(32, 'a'), 40});
    psp.site.games = games;
    CHECK(psp.again(false).open().names() == Strings({"Beta", "Alpha", "Gamma", "Kid"}));
}

// The app has seen it on the stick, and it goes while the PSP sleeps: the other pages notice too.
TEST(a_file_that_goes_after_the_app_has_seen_it) {
    Mine psp;
    psp.begin();
    psp.download_one("Alpha").download();
    psp.home();
    psp.press(Key::Search).type("Alpha");
    CHECK(at_cursor(psp.to_game("Alpha").view()).onThisPs3);
    psp.home().to_tab("Downloads");
    while (psp.view().title != "Downloads" || psp.view().rows.empty()) psp.press(Key::PreviousTab);
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Alpha" && holds_text(psp.view(), "Play"));
    psp.press(Key::Back);

    psp.files.files.erase("ms0:/ISO/Alpha.iso");
    psp.wake();
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Alpha" && !holds_text(psp.view(), "Play"));
    psp.home();
    psp.press(Key::Search).type("Alpha");
    CHECK(!at_cursor(psp.to_game("Alpha").view()).onThisPs3);
}

TEST(the_same_game_in_two_folders_is_one) {
    Mine psp;
    psp.put("ms0:/ISO/Alpha.iso", an_iso("ABCD-12345", 40'000));
    psp.put("ms0:/ISO/RPG/Alpha.iso", an_iso("ABCD-12345", 40'000));
    psp.begin();
    psp.open_platform("PSP").press(Key::Back);
    CHECK(psp.tile().detail == "1 game");
    psp.files.files.erase("ms0:/ISO/Alpha.iso");
    psp.again(false);
    CHECK(psp.tile().detail == "1 game");
    const auto start = psp.open().to_page("Alpha").play();
    CHECK(start && start->file == "ms0:/ISO/RPG/Alpha.iso");
}

TEST(a_game_with_several_discs_is_one_and_asks_which) {
    Mine psp;
    psp.site.games.push_back({90, "Saga", "snes", {{901, "Saga (Disc 1).sfc", 1000}, {902, "Saga (Disc 2).sfc", 1000}}, true, "Saga"});
    psp.put("ms0:/PSP/GAME/RETROARCH/cores/snes9x2005_libretro.PBP", "core");
    for (const char* disc : {"1", "2"}) psp.put(std::string("ms0:/ROMs/snes/Saga (Disc ") + disc + ").sfc", "game");
    psp.begin();
    psp.open_platform("Super Nintendo").press(Key::Back);
    psp.again(false);
    CHECK(psp.tile().detail == "1 game");
    psp.open().to_page("Saga").press(Key::Ok);
    CHECK(psp.view().detail == "Which one?" && psp.view().rows.size() == 2);
    psp.press({Key::Down, Key::Ok});
    const auto start = psp.app->take_start();
    CHECK(start && start->from.path == "ms0:/ROMs/snes/Saga (Disc 2).sfc");
}

// Also while the consoles are on their way, and when they didn't come.
TEST(it_opens_without_the_consoles) {
    Mine psp;
    psp.seen();
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    std::erase_if(psp.files.files, [](const auto& file) { return has(file.first, "/lists/"); });
    psp.off();
    psp.start();
    const View home = psp.view();
    CHECK(home.tiles.size() == 1 && home.tiles[0].detail == "4 games" && has(home.message, "can't be reached") && !home.waiting);
    CHECK(label(home, Key::Ok) == "Open" && label(home, Key::Select) == "Try again");
    CHECK(psp.open().names().size() == 4 && psp.to_page("Alpha").play());
    psp.off(false);
    psp.home();
    CHECK(psp.view().tiles.size() == 4);

    psp.off();
    std::erase_if(psp.files.files, [](const auto& file) { return has(file.first, "/lists/"); });
    psp.start();
    psp.off(false);
    CHECK(psp.press(Key::Select).view().tiles.size() == 5);  // Alpha was played, so Continue is there too
    // Before any of the work was done.
    psp.make();
    psp.app->key(Key::Ok);
    CHECK(psp.view().title == "My games" && psp.view().waiting && psp.view().message == "Loading the games");
    psp.settle();
    CHECK(psp.names().size() == 4 && psp.press(Key::Back).view().tiles.size() == 5);
}

TEST(the_cursor_on_home_does_not_jump) {
    Mine psp;
    psp.seen();
    psp.go_to_tile("PlayStation");
    const int before = psp.view().cursor;
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    psp.site.platforms.insert(1, R"({"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":3},)");
    // The number changes while the cursor is on another tile, and the server has one more console.
    psp.make();
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "write_atomic" || !path.ends_with("/consoles")) return;
        CHECK(psp.view().tiles.size() == 4 && psp.view().cursor == 0);
        for (int i = 0; i < before; ++i) psp.app->key(Key::Right);
    };
    psp.settle();
    const View now = psp.view();
    CHECK(now.tiles.size() == 5 && now.tiles.at(static_cast<size_t>(now.cursor)).name == "PlayStation");
}

TEST(nothing_is_written_while_the_psp_is_to_sleep) {
    Mine psp;
    psp.seen();
    psp.app->hold("sleep");
    int writes = 0;
    psp.files.before = [&](std::string_view call, const std::string&) { writes += call == "write_atomic"; };
    psp.app->key(Key::Ok);
    psp.pass(30);
    CHECK(writes == 0 && psp.app->holding());
}

TEST(a_thousand_games) {
    Mine psp;
    psp.site.games.clear();
    for (int i = 0; i < 1000; ++i) {
        const std::string name = "Game " + std::to_string(1000 + i);
        psp.site.games.push_back({100 + i, name, i % 2 ? "snes" : "psp", {{10'000 + i, name + (i % 2 ? ".sfc" : ".iso"), 40'000}}, true, name + (i % 2 ? ".sfc" : ".iso")});
        psp.put(i % 2 ? "ms0:/ROMs/snes/" + name + ".sfc" : "ms0:/ISO/" + name + ".iso", i % 2 ? "game" : an_iso("", 40'000));
    }
    psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":500},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":500}])";
    psp.begin();
    for (const char* console : {"PSP", "Super Nintendo"}) {
        psp.open_platform(console);
        while (psp.view().first + psp.view().cursor < 499) psp.press(Key::Next);
        psp.press(Key::Back);
    }
    CHECK(psp.tile().detail == "1,000 games");
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    psp.off();
    psp.make();
    const auto ms = [](auto since) { return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - since).count()); };
    const auto begun = std::chrono::steady_clock::now();
    psp.jobs_until([&] { return psp.tile().detail == "1,000 games"; });
    std::printf("  the number is there after %lld ms\n", ms(begun));
    const auto pressed = std::chrono::steady_clock::now();
    psp.app->key(Key::Ok);
    CHECK(psp.view().cells.size() == 7);
    std::printf("  the list is there after %lld ms\n", ms(pressed));
    // Every part is there without any work of the other threads.
    const auto scrolls = std::chrono::steady_clock::now();
    while (psp.view().first + psp.view().cursor < 1000) {
        psp.app->key(Key::Next);
        for (const Cell& cell : psp.games()) CHECK(cell.loaded && cell.name.starts_with("Game "));
    }
    std::printf("  143 pages took %lld ms\n", ms(scrolls));
    const auto checked = std::chrono::steady_clock::now();
    psp.settle();
    std::printf("  all were looked at again in %lld ms\n", ms(checked));
    CHECK(psp.view().total == 1001 && psp.view().detail == "1,000 games");
}

TEST_MAIN
