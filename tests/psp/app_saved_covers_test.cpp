// Covers on the memory stick, in the whole app: while browsing, "Download all covers", and what the PSP may do meanwhile.
#include "app_tools_psp.hpp"

#include "../../core/source/app_text.hpp"

#include <zlib.h>

namespace {

const std::string covers = data + "/covers/", site = "/cover/small.png";
const std::string brokenPng = std::string("\x89PNG\r\n\x1a\n", 8) + "not a picture";

// 30 PSP games, 2 for the PS1 and one for the Super Nintendo: 32 covers. Opening the PSP's library shows 6 of them. One has no cover, and one has a cover that can't be opened.
struct Library : Psp {
    rb::CoverCounts counted;

    Library() {
        site.coverTime = "1";
        site.games.clear();
        for (int i = 10; i < 40; ++i) add("Game " + std::to_string(i), 1000);
        for (int i = 1; i < 3; ++i) add("Old " + std::to_string(i), 1000, "psx", ".bin");
        add("Other", 1000, "snes", ".sfc");
        site.games[25].cover = false;
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":30},
            {"id":5,"slug":"psx","name":"PlayStation","rom_count":2},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1},
            {"id":8,"slug":"arcade","name":"Arcade","rom_count":70}])";
        site.picture = [](const std::string& url) { return has(url, "/31/") ? brokenPng : "picture " + url; };
        packCover = [](const std::string& file, bool&) { return has(file, "not a") ? "" : "packed " + file; };
        this->covers = &counted;
    }
    int asked() { return site.count(::site); }
    // Of the game at the cursor.
    std::string shown() const {
        const View now = view();
        return app->cover(now.cells.at(static_cast<size_t>(now.cursor)).cover);
    }
    size_t parts() const {
        return static_cast<size_t>(std::ranges::count_if(files.files, [](const auto& file) { return file.first.starts_with(::covers); }));
    }
    // Of a server.
    std::string first_folder() const {
        for (const auto& [path, file] : files.files)
            if (path.starts_with(::covers)) return path.substr(0, path.rfind('/'));
        return "none";
    }
    // The parts are as an app from before the covers were compressed has written them, with other pictures.
    void make_old() {
        for (auto& [path, file] : files.files) {
            if (!path.starts_with(::covers)) continue;
            std::string& data = file.data;
            data[16] = 1;
            const uint32_t sum = static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(data.data()), 28));
            for (size_t i = 0; i < 4; ++i) data[28 + i] = static_cast<char>(sum >> (8 * i));
        }
    }
    Row the(const std::string& start) const { return row(view(), start); }
    Library& open_covers() {
        if (view().title != "Lists and covers") to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
        CHECK(view().title == "Lists and covers" && view().rows.size() == 7);
        return *this;
    }
    // Up to the question, for all consoles.
    Library& ask_for_all() {
        if (view().kind != Kind::Room) open_covers().go_to("Download all covers").press(Key::Ok);
        press(Key::Downloads);
        return *this;
    }
    // Agrees to it, and nothing comes yet.
    Library& start_all() {
        ask_for_all();
        CHECK(view().asks);
        app->key(Key::Right);
        app->key(Key::Ok);
        while (app->work(Worker::Jobs)) {}  // only the count
        return *this;
    }
    // Lets the workers go on until `count` covers were asked for since.
    void load(int count) {
        const int before = asked();
        for (int i = 0; i < 1000 && asked() < before + count; ++i) app->work(Worker::Jobs) || app->work(Worker::Covers);
        CHECK(asked() == before + count);
        ++clock;
        app->tick();
    }
    Library& restart() {
        Psp::start();
        return *this;
    }
};

}  // namespace

// ---- While browsing

TEST(a_second_visit_asks_for_nothing) {
    Library psp;
    psp.restart().open_library();
    const std::string first = psp.shown();
    CHECK(first.starts_with("packed picture") && psp.asked() == 6 && psp.parts() == 1);
    psp.restart().open_library();
    CHECK(psp.shown() == first && psp.asked() == 6);
    CHECK(has(psp.counted.take(), "6 saved, 0 not saved; 1 read, average "));
    // Also when only the covers don't come.
    psp.site.nets[origin + "/assets/romm"] = rb::Net::Offline;
    psp.restart().open_library();
    CHECK(psp.shown() == first && psp.asked() == 6);
    psp.site.nets.clear();
    // A changed cover comes from the server.
    psp.site.coverTime = "2";
    for (Game& game : psp.site.games) game.changed = "2026-02-01T00:00:00+00:00";  // which is where RomM takes that from
    psp.restart().open_library();
    CHECK(psp.shown() != first && psp.asked() == 12);
}

TEST(a_cover_that_can_not_be_opened_is_asked_for_once) {
    Library psp;
    for (int i = 0; i < 2; ++i) {
        psp.restart().open_library();
        psp.to_game("Game 30");
        CHECK(psp.shown().empty() && psp.site.count("/31/cover") == 1);
    }
}

// It can be anything on the way that answered, so it says nothing about the cover.
TEST(an_answer_that_is_no_picture_is_not_remembered) {
    Library psp;
    psp.site.picture = [](const std::string& url) { return has(url, "/31/") ? std::string("not a picture") : "picture " + url; };
    for (int i = 1; i <= 2; ++i) {
        psp.restart().open_library();
        psp.to_game("Game 30");
        CHECK(psp.shown().empty() && psp.site.count("/31/cover") == i);
    }
    psp.start_all().settle();
    CHECK(psp.the("Download all covers").detail == "Done" && psp.site.count("/31/cover") == 3);
    psp.site.picture = [](const std::string& url) { return "picture " + url; };
    psp.restart().open_library();
    psp.to_game("Game 30");
    CHECK(psp.shown().starts_with("packed"));
}

// It is tried again after a while, also when the player looked at the list without covers meanwhile, and no other waits for it.
TEST(a_cover_that_was_short_of_memory_holds_up_nothing) {
    for (const bool still : {false, true}) {
        Library psp;
        bool full = true;
        psp.packCover = [&](const std::string& file, bool& later) {
            later = full && has(file, "/12/");
            return later ? "" : "packed " + file;
        };
        psp.restart().open_library();
        const auto here = [&](size_t i) { return psp.app->cover(psp.view().cells.at(i).cover).starts_with("packed"); };
        CHECK(here(0) && !here(1) && here(2));
        psp.press(Key::ChangeView).pass(11);
        full = still;
        psp.press(Key::ChangeView);
        for (size_t i = 0; i < 6; ++i) CHECK(here(i) == (i != 1 || !still));
        CHECK(psp.site.count("/12/cover") == 2);
    }
}

TEST(off_saves_nothing_and_still_shows_what_is_saved) {
    Library psp;
    psp.restart().open_library();
    psp.open_covers().go_to("Save covers");
    CHECK(psp.the("Save covers").detail == "On");
    psp.press(Key::Ok);
    CHECK(psp.the("Save covers").detail == "Off");
    const size_t before = psp.files.files.rbegin()->second.data.size();
    for (int i = 0; i < 2; ++i) {
        psp.restart().open_library();
        CHECK(psp.shown().starts_with("packed") && psp.site.count("/20/cover") == i);
        psp.to_game("Game 19");
        CHECK(psp.shown().starts_with("packed") && psp.site.count("/20/cover") == i + 1);
    }
    CHECK(psp.parts() == 1 && psp.files.files.rbegin()->second.data.size() == before);
    CHECK(psp.open_covers().the("Save covers").detail == "Off");
}

TEST(a_stick_that_is_full_or_out_or_only_reads) {
    for (const int what : {0, 1, 2}) {
        Library psp;
        if (what == 0) psp.files.space = rb::spareBytes;
        psp.files.before = [&](std::string_view call, const std::string& path) {
            if ((what == 1 && has(path, "/covers")) || (what == 2 && call == "append")) psp.files.failAt = psp.files.calls + 1;
        };
        psp.restart().open_library();
        CHECK(psp.shown().starts_with("packed") && psp.asked() == 6 && psp.parts() == 0);
        psp.to_game("Game 15");
        CHECK(psp.shown().starts_with("packed"));
        psp.open_covers();
        CHECK(has(psp.view().message, "64 MB on the memory stick") == (what == 0) && psp.view().warns == (what == 0));
    }
}

TEST(a_game_has_its_room_before_covers) {
    Library psp;
    psp.files.space = rb::spareBytes + 100'000;
    psp.restart().open_library();
    CHECK(psp.files.space >= rb::spareBytes && psp.parts() == 1);
}

TEST(each_server_has_its_own_covers) {
    Library psp;
    psp.restart().open_library();
    CHECK(psp.parts() == 1);
    psp.to_tab("Settings").go_to("Disconnect").press({Key::Ok, Key::Right, Key::Ok});
    CHECK(psp.view().title == "Your RomM server" && psp.parts() == 0);
    for (const auto& [path, file] : psp.files.files) CHECK(!has(path, "example"));
}

TEST(the_player_deletes_the_covers) {
    Library psp;
    psp.restart().open_library();
    psp.open_covers().go_to("Delete saved covers");
    CHECK(has(psp.the("Delete saved covers").detail, "KB"));
    psp.press(Key::Ok);
    CHECK(psp.view().asks && has(psp.view().message, "Your games stay"));
    psp.press(Key::Ok);
    CHECK(psp.parts() == 1);
    psp.press({Key::Ok, Key::Right, Key::Ok});
    CHECK(psp.parts() == 0 && psp.the("Delete saved covers").detail == "None" && psp.view().message == "The saved covers are deleted.");
    psp.press(Key::Ok);
    CHECK(!psp.view().asks);  // there is nothing
}

// ---- Compressed

TEST(a_saved_cover_is_unpacked_before_it_is_shown) {
    Library psp;
    psp.unpackCover = [](const std::string& file, bool&) { return "shown " + file; };
    psp.restart().open_library();
    CHECK(psp.shown().starts_with("shown packed picture"));
    CHECK(has(psp.counted.take(), "6 saved, 0 not saved; 6 unpacked, average "));
    CHECK(!has(psp.files.files.rbegin()->second.data, "shown"));
    psp.restart().open_library();
    CHECK(psp.shown().starts_with("shown packed picture") && psp.asked() == 6);
    const std::string line = psp.counted.take();
    CHECK(has(line, "; 1 read, average ") && has(line, "; 6 unpacked, average ") && has(line, " ms, longest "));
}

// Only one of all is wrong, though its checksum is right. It comes from the server again, once, and nothing wrong is shown.
TEST(a_saved_cover_that_can_not_be_unpacked) {
    Library psp;
    psp.restart().open_library();
    bool bad = true;
    psp.unpackCover = [&](const std::string& file, bool&) { return bad && has(file, "/11/") ? "" : "shown " + file; };
    psp.restart().open_library();
    CHECK(psp.shown().empty() && psp.site.count("/11/cover") == 2 && psp.asked() == 7);
    bad = false;
    for (int i = 0; i < 2; ++i) {
        psp.restart().open_library();
        CHECK(psp.shown().starts_with("shown packed") && psp.asked() == 7);
    }
}

TEST(a_saved_cover_that_is_short_of_memory) {
    Library psp;
    psp.restart().open_library();
    bool full = true;
    int tries = 0;
    psp.unpackCover = [&](const std::string& file, bool& later) {
        later = full && has(file, "/11/");
        tries += later;
        return later ? "" : "shown " + file;
    };
    psp.restart().open_library();
    CHECK(psp.shown().empty() && tries == 1);
    psp.pass(5);
    CHECK(tries == 1 && psp.app->cover(psp.view().cells.at(1).cover).starts_with("shown"));
    full = false;
    psp.pass(6);
    CHECK(psp.shown().starts_with("shown") && psp.asked() == 6);
}

// It came from the server just now. When it was saved it comes from the stick the next time.
TEST(a_new_cover_that_is_short_of_memory) {
    for (const bool canSave : {true, false}) {
        Library psp;
        if (!canSave) psp.files.space = rb::spareBytes;
        bool full = true;
        psp.unpackCover = [&](const std::string& file, bool& later) {
            later = full && has(file, "/11/");
            return later ? "" : "shown " + file;
        };
        psp.restart().open_library();
        CHECK(psp.shown().empty() && psp.asked() == 6);
        psp.pass(11);  // still too little memory
        CHECK(psp.shown().empty() && psp.asked() == (canSave ? 6 : 7));
        full = false;
        psp.pass(11);
        CHECK(psp.shown().starts_with("shown packed") && psp.asked() == (canSave ? 6 : 8));
    }
}

// Unpacking takes memory and time, so Jobs does it only while the Covers thread waits for the server.
TEST(who_unpacks_covers) {
    Library psp;
    psp.restart().open_library();
    psp.restart();
    psp.app->key(Key::Ok);
    while (psp.view().kind != Kind::Library || psp.view().cells.empty()) psp.app->work(Worker::Jobs);
    while (psp.app->work(Worker::Jobs)) {}
    CHECK(psp.shown().empty());
    const auto picture = psp.site.picture;
    int during = 0;
    psp.files.files.erase(psp.files.files.find(psp.first_folder() + "/10-1.covers"));
    psp.settle();
    CHECK(psp.shown().starts_with("packed") && psp.asked() == 12);
    // While one far away comes from the server, the player goes back to a saved one.
    psp.site.picture = [&](const std::string& url) {
        if (during++ == 0) {
            for (int i = 0; i < 25; ++i) psp.app->key(Key::Up);
            while (psp.app->work(Worker::Jobs)) {}
            CHECK(psp.shown().starts_with("packed"));
        }
        return picture(url);
    };
    for (int i = 0; i < 25; ++i) psp.app->key(Key::Down);
    CHECK(psp.shown().empty());
    psp.settle();
    CHECK(during > 0);
}

// ---- From before they were compressed

TEST(old_covers_go_and_come_again) {
    Library psp;
    psp.restart().start_all().settle();
    CHECK(psp.asked() == 32 && psp.parts() == 3);
    psp.make_old();
    psp.packCover = [](const std::string& file, bool&) { return has(file, "not a") ? "" : "new " + file; };
    psp.restart().open_library();
    CHECK(psp.shown().starts_with("new picture") && psp.asked() == 38);
    CHECK(psp.parts() == 1);  // also those of the consoles that weren't opened
    psp.open_covers();
    CHECK(psp.the("Delete saved covers").detail != "None");
    psp.go_to("Download all covers").press({Key::Ok, Key::Downloads});
    CHECK(has(psp.view().message, "About 26 covers are missing."));  // and one game has none
}

TEST(old_covers_and_new_ones_are_counted_and_deleted) {
    Library psp;
    psp.restart().start_all().settle();
    psp.make_old();
    uint64_t old = 0;
    for (const auto& [path, file] : psp.files.files) old += path.starts_with(covers) ? file.data.size() : 0;
    // The Covers thread hasn't done anything yet.
    psp.make();
    const auto jobs = [&] {
        while (psp.app->work(Worker::Jobs)) {}
    };
    for (int i = 0; i < 3 && psp.view().title != "Settings"; ++i) psp.app->key(Key::NextTab), jobs();
    for (int i = 0; i < 30 && psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text != "Lists and covers"; ++i) psp.app->key(Key::Down);
    psp.app->key(Key::Ok), jobs();
    CHECK(psp.the("Delete saved covers").detail == rb::size_text(old) && psp.parts() == 3);
    for (int i = 0; i < 20 && psp.parts() == 3; ++i) psp.app->work(Worker::Covers);
    CHECK(psp.parts() == 2 && psp.the("Delete saved covers").detail != rb::size_text(old) && psp.the("Delete saved covers").detail != "None");  // one with each step
    for (int i = 0; i < 6; ++i) psp.app->key(Key::Down);
    for (const Key key : {Key::Ok, Key::Right, Key::Ok}) psp.app->key(key), jobs();
    CHECK(psp.parts() == 0 && psp.the("Delete saved covers").detail == "None");
}

TEST(old_covers_wait_for_sleep_and_the_end) {
    for (const bool sleep : {true, false}) {
        Library psp;
        psp.restart().start_all().settle();
        psp.make_old();
        psp.make();
        int removed = 0;
        psp.files.before = [&](std::string_view call, const std::string& path) {
            if (call != "remove" || !has(path, ".covers") || ++removed > 1) return;
            if (sleep) psp.app->hold("Going to sleep.");
            else psp.app->stop();
            CHECK(!sleep || !psp.app->holding());
        };
        for (int i = 0; i < 20; ++i) psp.app->work(Worker::Covers);
        CHECK(removed == 1 && psp.parts() == 2 && (!sleep || psp.app->holding()));
        if (!sleep) continue;
        psp.app->hold("");
        for (int i = 0; i < 20; ++i) psp.app->work(Worker::Covers);
        CHECK(psp.parts() == 0);
    }
}

// ---- All of them

TEST(all_covers) {
    Library psp;
    psp.restart().open_library();
    psp.ask_for_all();
    // 33 games, 6 of them saved. The console that isn't shown doesn't count.
    CHECK(psp.view().title == "Download all covers?" && has(psp.view().message, "About 27 covers are missing. They take 378 KB on the memory stick."));
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Room);
    psp.press(Key::Back);
    CHECK(psp.view().title == "Lists and covers" && psp.the("Download all covers").detail.empty() && psp.asked() == 6);
    psp.start_all();
    CHECK(psp.view().title == "Lists and covers" && psp.the("Download all covers").detail == "6 of 33 covers, 18%" && psp.view().working);
    psp.load(5);
    CHECK(psp.the("Download all covers").detail == "11 of 33 covers, 33%");
    psp.settle();
    // Each of them once. A game without a cover, and the one that can't be opened, are done too.
    CHECK(psp.asked() == 32 && psp.the("Download all covers").detail == "Done" && !psp.view().working);
    CHECK(psp.parts() == 4);
    // Then the library needs no request for a cover.
    psp.press({Key::Back, Key::Back});
    for (const char* game : {"Game 10", "Game 25", "Game 39"}) CHECK(psp.to_game(game).view().kind == Kind::Library && psp.shown().starts_with("packed"));
    CHECK(psp.asked() == 32);
    // Another time there is only the game without one.
    psp.ask_for_all();
    CHECK(has(psp.view().message, "All covers are saved, but 1 game had none. The server is asked for it once more."));
}

TEST(all_covers_goes_on_after_a_restart) {
    Library psp;
    psp.restart().start_all().load(10);
    psp.restart();  // settles until all are here
    CHECK(psp.asked() == 32);
    psp.restart();
    CHECK(psp.asked() == 32 && psp.site.count("with_files=false") > 0);
    const int pages = psp.site.count("with_files=false");
    psp.restart();
    CHECK(psp.site.count("with_files=false") == pages);  // it has come to its end
}

TEST(all_covers_can_be_stopped) {
    Library psp;
    psp.restart().start_all().load(10);
    CHECK(psp.view().keys.front().second == "Stop");
    psp.press(Key::Ok);
    CHECK(psp.asked() == 10 && psp.the("Download all covers").detail.empty() && !psp.view().working);
    psp.restart();
    CHECK(psp.asked() == 10);
    psp.ask_for_all();
    CHECK(has(psp.view().message, "About 23 covers are missing"));
    psp.press({Key::Right, Key::Ok});
    CHECK(psp.asked() == 32);
}

// Even one that was on its way isn't written to the stick afterwards.
TEST(no_cover_comes_after_deleting_or_disconnecting) {
    for (const bool disconnect : {false, true}) {
        Library psp;
        int packed = 0;
        psp.packCover = [&](const std::string& file, bool&) {
            if (++packed != 4) return file;
            if (disconnect) psp.app->key(Key::Back);
            for (int i = 0; i < (disconnect ? 2 : 1); ++i) psp.app->key(Key::Down);
            for (const Key key : {Key::Ok, Key::Right, Key::Ok}) psp.app->key(key);
            while (psp.app->work(Worker::Jobs)) {}
            CHECK(psp.parts() == 0);
            return file;
        };
        psp.restart().start_all().load(3);
        CHECK(psp.parts() == 1);
        psp.settle();
        CHECK(packed == 4 && psp.parts() == 0);
    }
}

// Then there is no time for the server, but the covers go. A part that can't be deleted is in the log.
TEST(disconnecting_just_before_the_app_closes) {
    for (const bool fails : {false, true}) {
        Library psp;
        std::vector<std::string> log;
        psp.log = [&](const char* what, long long) { log.push_back(what); };
        psp.restart().open_library();
        psp.to_tab("Settings").go_to("Disconnect").press(Key::Ok);
        CHECK(psp.parts() == 1);
        psp.files.before = [&](std::string_view call, const std::string& path) {
            if (fails && call == "remove" && has(path, ".covers")) psp.files.failAt = psp.files.calls + 1;
        };
        psp.app->key(Key::Right);
        psp.app->key(Key::Ok);
        psp.app->stop();
        CHECK(!psp.app->work(Worker::Jobs));
        CHECK(psp.parts() == (fails ? 1u : 0u) && !psp.files.files.contains(accountFile));
        CHECK(std::ranges::contains(log, "FAIL deleting the server's lists and covers") == fails);
    }
}

// HOME while a job is already deleting them: 5 seconds more, and then the app has to end. A slow stick takes 4 for each file.
TEST(the_app_closes_while_covers_are_deleted) {
    for (const bool all : {false, true}) {
        Library psp;
        psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":30},
            {"id":5,"slug":"psx","name":"PlayStation","rom_count":2},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1}])";
        psp.restart().start_all().settle();
        CHECK(psp.the("Download all covers").detail == "Done");
        for (int i = 0; i < 4; ++i) psp.put(psp.first_folder() + "/more-" + std::to_string(i) + ".covers", "x");
        const size_t parts = psp.parts();
        if (all) psp.go_to("Delete saved covers").press(Key::Ok);
        else psp.press(Key::Back).go_to("Disconnect").press(Key::Ok);
        CHECK(psp.view().asks);
        psp.app->key(Key::Right);
        psp.app->key(Key::Ok);
        std::string last;  // call for the covers
        psp.files.before = [&, first = true](std::string_view call, const std::string& path) mutable {
            if (has(path, "/covers")) last = call;
            if (call != "remove" || !has(path, ".covers")) return;
            if (!std::exchange(first, false)) psp.app->stop();  // during the second one
            psp.clock += 4;
        };
        while (psp.app->work(Worker::Jobs)) {}
        CHECK(parts >= 5 && psp.parts() == parts - 4 && psp.files.files.contains(accountFile) == all);
        CHECK(last == "remove");  // what is left isn't counted: nobody sees that any more
    }
}

// The covers can take all of the time that is left, so what is quick comes first.
TEST(covers_are_the_last_when_the_app_closes) {
    Library psp;
    psp.restart().open_library();
    psp.to_tab("Settings").go_to("Disconnect").press(Key::Ok);
    std::vector<std::string> calls;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" || call == "remove") calls.push_back(path);
    };
    psp.app->key(Key::Right);
    psp.app->key(Key::Ok);
    psp.app->stop();
    CHECK(!psp.app->work(Worker::Jobs));
    CHECK(calls.size() >= 3 && calls.front() == accountFile && has(calls.back(), ".covers"));
    for (size_t i = 0; i + 1 < calls.size(); ++i) CHECK(!has(calls[i], ".covers"));
}

// The list of games can take long. What the player does meanwhile doesn't wait for it.
TEST(a_slow_page_of_all_keeps_nobody_waiting) {
    Library psp;
    psp.restart().start_all();
    std::atomic<bool> over = false;
    const auto held = [&](int count) {
        std::unique_lock lock(psp.site.mutex);
        return psp.site.changed.wait_for(lock, std::chrono::seconds(3), [&] { return psp.site.held == count; });
    };
    {
        const std::lock_guard lock(psp.site.mutex);
        psp.site.hold = true;
    }
    std::vector<std::thread> threads;
    for (const Worker worker : {Worker::Jobs, Worker::Covers})
        threads.emplace_back([&, worker] {
            while (!over)
                if (!psp.app->work(worker)) std::this_thread::yield();
        });
    CHECK(held(1) && psp.site.count("with_files=false") == 1);
    for (const Key key : {Key::Back, Key::Back, Key::Ok}) psp.app->key(key);
    CHECK(held(2) && psp.site.count("with_rom_id_index=true") == 1);
    {
        const std::lock_guard lock(psp.site.mutex);
        psp.site.hold = false;
        psp.site.changed.notify_all();
    }
    over = true;
    for (std::thread& thread : threads) thread.join();
    psp.settle();
    CHECK(psp.asked() == 32);
}

// Then nobody knows how many are saved.
TEST(all_covers_when_the_stick_can_not_be_read) {
    Library psp;
    bool away = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (away && ((call == "read" && has(path, ".covers")) || (call == "free_bytes" && has(path, "/covers")))) psp.files.failAt = psp.files.calls + 1;
    };
    psp.restart().open_library();
    away = true;
    psp.restart().ask_for_all();
    CHECK(!psp.view().asks && psp.view().message == "The memory stick can't be read now. Try again." && !psp.view().working);
    away = false;
    psp.pass(10).press(Key::Downloads);
    CHECK(has(psp.view().message, "About 27 covers are missing"));
    psp.app->key(Key::Right);
    psp.app->key(Key::Ok);
    psp.load(4);
    // After a restart nobody asked, so it tries again by itself, and not for ever.
    away = true;
    psp.restart().pass(5);
    CHECK(psp.asked() == 10 && psp.view().working);
    away = false;
    psp.pass(40);
    CHECK(psp.asked() == 32);
}

TEST(leaving_the_page_ends_the_count) {
    Library psp;
    psp.restart().open_covers().go_to("Download all covers");
    psp.app->key(Key::Ok);
    psp.app->key(Key::Downloads);
    CHECK(psp.view().kind == Kind::Room && has(psp.view().message, "Counting what is saved already"));
    psp.app->key(Key::Back);
    psp.settle();
    CHECK(!psp.view().asks && psp.asked() == 0 && !psp.view().working);
}

TEST(the_player_s_own_cover_comes_first) {
    Library psp;
    psp.restart().start_all().load(2);
    psp.app->key(Key::Back);
    psp.app->key(Key::Back);
    while (psp.view().kind != Kind::Home || psp.view().waiting) psp.app->work(Worker::Jobs);
    psp.app->key(Key::Ok);
    while (psp.app->work(Worker::Jobs) && (psp.view().cells.empty() || psp.view().cells[0].cover.empty())) {}
    for (int i = 0; i < 5; ++i) psp.app->key(Key::Down);
    const std::string name = psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).cover;
    for (int i = 0; i < 10 && psp.app->cover(name).empty(); ++i) psp.app->work(Worker::Covers);
    CHECK(psp.shown().starts_with("packed") && psp.asked() == 3 && has(psp.site.asked.back().url, name));
}

TEST(games_come_first) {
    Library psp;
    psp.restart().open_library();
    psp.to_game("Game 12").press({Key::Ok, Key::Ok});
    psp.start_all().pass(1);
    const int before = psp.asked();
    CHECK(psp.view().message == "It waits until your games are downloaded." && psp.the("Download all covers").detail.ends_with("%"));
    psp.pass(5);
    CHECK(psp.asked() == before);
    // A paused one doesn't count: nothing of it goes on.
    psp.press(Key::Back);
    psp.press({Key::PreviousTab, Key::Select});
    CHECK(psp.asked() == 32);
}

TEST(a_game_that_comes_later_stops_the_covers) {
    Library psp;
    psp.restart().open_library();
    psp.to_game("Game 12").press(Key::Ok);
    psp.start_all().load(3);
    for (const Key key : {Key::Back, Key::Back, Key::Ok}) psp.app->key(key);
    CHECK(psp.view().kind == Kind::Game);
    const int asked = psp.asked();
    while (psp.files.files[queueFile].data.empty() && psp.app->work(Worker::Jobs)) {}
    psp.settle();
    CHECK(psp.view().working && psp.asked() == asked);
    psp.download().download();
    CHECK(psp.asked() == 32);
}

TEST(all_covers_without_the_server) {
    Library psp;
    psp.restart().start_all().load(5);
    psp.site.nets[origin] = rb::Net::Offline;
    psp.pass(2);
    CHECK(psp.view().message == "The server doesn't answer. It tries again soon." && psp.view().working);
    psp.pass(200);
    CHECK(has(psp.view().message, "The covers stopped because the server") && psp.view().warns && !psp.view().working);
    CHECK(psp.the("Download all covers").detail == "Stopped, 28 covers left");
    const int asked = psp.asked();
    psp.pass(500);
    CHECK(psp.asked() == asked);
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle();
    CHECK(psp.the("Download all covers").detail == "Done");
}

TEST(all_covers_on_a_stick_that_can_not_take_them) {
    for (const bool full : {true, false}) {
        Library psp;
        if (full) psp.files.space = rb::spareBytes + 10'000;
        psp.restart().ask_for_all();
        CHECK(has(psp.view().message, "There is no room for them now: 64 MB always stay free.") == full);
        if (!full)
            psp.files.before = [&](std::string_view call, const std::string&) {
                if (call == "append") psp.files.failAt = psp.files.calls + 1;
            };
        psp.press({Key::Right, Key::Ok}).pass(300);
        CHECK(psp.the("Download all covers").detail.starts_with("Stopped, ") && psp.view().warns && !psp.view().working);
        CHECK(has(psp.view().message, full ? "64 MB on the memory stick" : "nothing can be saved on the memory stick"));
        CHECK(psp.files.space >= rb::spareBytes);
    }
}

// A part of the PSP's covers can't be read: they come from the server, and the other consoles' from the stick.
TEST(all_covers_past_a_part_that_can_not_be_read) {
    Library psp;
    psp.restart().start_all().settle();
    CHECK(psp.the("Download all covers").detail == "Done" && psp.asked() == 32 && psp.parts() == 3);
    const std::string bad = psp.first_folder() + "/10-1.covers";
    CHECK(psp.files.files.contains(bad));
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "read" && path == bad) psp.files.failAt = psp.files.calls + 1;
    };
    psp.restart().open_library();
    CHECK(psp.shown().starts_with("packed picture") && psp.asked() == 38 && psp.parts() == 4);
    psp.start_all().settle();
    CHECK(psp.the("Download all covers").detail == "Done" && !psp.view().warns && psp.asked() == 61);
    psp.restart().open_library();
    CHECK(psp.shown().starts_with("packed picture") && psp.asked() == 61);
    psp.open_covers().go_to("Delete saved covers").press({Key::Ok, Key::Right, Key::Ok});
    CHECK(psp.parts() == 0);
}

TEST(all_covers_while_another_program_changes_a_part) {
    Library psp;
    psp.restart().start_all().load(12);
    for (auto& [path, file] : psp.files.files)
        if (path.starts_with(::covers)) file.data += "x";
    psp.pass(31);
    psp.settle();
    CHECK(psp.the("Download all covers").detail == "Done");
    const int asked = psp.asked();
    psp.restart().open_library();
    CHECK(psp.shown().starts_with("packed") && psp.asked() == asked);
}

TEST(all_covers_with_one_that_is_too_long) {
    Library psp;
    psp.packCover = [](const std::string& file, bool&) { return has(file, "/12/") ? std::string(70'000, 'x') : "packed " + file; };
    psp.restart().start_all().settle();
    CHECK(psp.the("Download all covers").detail == "Done" && !psp.view().warns && psp.asked() == 32);
    CHECK(has(psp.counted.take(), "31 saved, 1 not saved"));
}

TEST(all_covers_with_another_choice_of_consoles) {
    Library psp;
    psp.restart().start_all().load(3);
    psp.app->key(Key::Back);
    psp.app->key(Key::Down);
    CHECK(psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text == "Show all consoles");
    psp.press(Key::Ok).pass(1);
    CHECK(psp.site.count("platform_ids=8") > 0);
    CHECK(psp.the("Lists and covers").detail.empty());
}

// ---- Sleep

TEST(no_sleep_while_covers_come_and_then_sleep) {
    Library psp;
    psp.restart().start_all().load(3);
    CHECK(psp.view().working && !psp.app->should_sleep());
    psp.app->hold("Battery is low. Connect the charger.");
    CHECK(psp.view().working && psp.view().message == "Battery is low. Connect the charger." && !psp.app->holding() == false);
    const int asked = psp.asked();
    psp.pass(3);
    CHECK(psp.asked() == asked && !psp.app->should_sleep());
    psp.app->hold("");
    psp.settle();
    CHECK(psp.asked() == 32 && !psp.view().working && psp.app->should_sleep());
    psp.press(Key::Back);
    psp.go_to("When downloads are done").press(Key::Ok);
    CHECK(!psp.app->should_sleep());
}

// The PSP waits for a cover that is being written, and none is begun once it is about to sleep.
TEST(no_cover_is_cut_by_sleep) {
    Library psp;
    psp.restart().start_all();
    bool seen = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "append" || !has(path, "/covers/") || std::exchange(seen, true)) return;
        psp.app->hold("Going to sleep.");
        CHECK(!psp.app->holding());
    };
    psp.settle();
    CHECK(seen && psp.app->holding() && psp.asked() == 1);
    // During a request: what came isn't saved, and comes again.
    const size_t size = psp.files.files.rbegin()->second.data.size();
    psp.app->hold("");
    const auto picture = psp.site.picture;
    psp.site.picture = [&](const std::string& url) {
        psp.app->hold("Going to sleep.");
        return picture(url);
    };
    psp.settle();
    CHECK(psp.asked() == 2 && psp.app->holding() && psp.files.files.rbegin()->second.data.size() == size);
    psp.site.picture = picture;
    psp.app->hold("");
    psp.settle();
    CHECK(psp.asked() == 33);
}

TEST(all_threads_with_covers) {
    Library psp;
    psp.restart().start_all();
    std::atomic<bool> over = false;
    std::vector<std::thread> threads;
    for (const Worker worker : {Worker::Jobs, Worker::Covers, Worker::Downloads})
        threads.emplace_back([&, worker] {
            while (!over)
                if (!psp.app->work(worker)) std::this_thread::yield();
        });
    psp.app->key(Key::Back);
    psp.app->key(Key::Back);
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    for (int i = 0; !psp.app->should_sleep(); ++i) {
        ++psp.clock;
        psp.app->tick();
        const View now = psp.view();
        for (const Cell& cell : now.cells) (void)psp.app->cover(cell.cover);
        if (i % 7 == 0) psp.app->key(now.kind == Kind::Home ? Key::Ok : Key::Down);
        if (i % 50 == 0) {
            psp.app->hold("Going to sleep.");
            while (!psp.app->holding() && std::chrono::steady_clock::now() < give_up) std::this_thread::yield();
            psp.app->hold("");
        }
        if (std::chrono::steady_clock::now() > give_up) {
            CHECK(!"it took too long");
            break;
        }
        std::this_thread::yield();
    }
    psp.app->stop();
    over = true;
    for (std::thread& thread : threads) thread.join();
    // All are saved, whoever was first with each.
    const int asked = psp.asked();
    psp.restart().start_all().settle();
    CHECK(asked >= 32 && psp.asked() == asked && psp.the("Download all covers").detail == "Done");
}

TEST_MAIN
