// Covers on the memory stick, in the whole app: while browsing, "Download all covers", and what the PSP may do meanwhile.
#include "app_tools_psp.hpp"

namespace {

const std::string covers = data + "/covers/", site = "/cover/small.png";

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
        site.picture = [](const std::string& url) { return has(url, "/31/") ? std::string("not a picture") : "picture " + url; };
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
    Row the(const std::string& start) const { return row(view(), start); }
    Library& open_covers() {
        if (view().title != "Covers") to_tab("Settings").go_to("Covers").press(Key::Ok);
        CHECK(view().title == "Covers" && view().rows.size() == 3);
        return *this;
    }
    // Agrees to the question, and does nothing of it yet.
    Library& start_all() {
        open_covers().go_to("Download all").press(Key::Ok);
        CHECK(view().asks);
        app->key(Key::Right);
        app->key(Key::Ok);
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
    CHECK(has(psp.counted.take(), "6 saved, 0 not saved, 6 read in "));
    // Also when only the covers don't come.
    psp.site.nets[origin + "/assets/romm"] = rb::Net::Offline;
    psp.restart().open_library();
    CHECK(psp.shown() == first && psp.asked() == 6);
    psp.site.nets.clear();
    // A changed cover comes from the server.
    psp.site.coverTime = "2";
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

TEST(off_saves_nothing_and_still_shows_what_is_saved) {
    Library psp;
    psp.restart().open_library();
    psp.open_covers();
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
        if (what == 0) psp.files.space = 256 * MB;
        psp.files.before = [&](std::string_view call, const std::string& path) {
            if ((what == 1 && has(path, "/covers")) || (what == 2 && call == "append")) psp.files.failAt = psp.files.calls + 1;
        };
        psp.restart().open_library();
        CHECK(psp.shown().starts_with("packed") && psp.asked() == 6 && psp.parts() == 0);
        psp.to_game("Game 15");
        CHECK(psp.shown().starts_with("packed"));
        psp.open_covers();
        CHECK(has(psp.view().message, "256 MB on the memory stick") == (what == 0) && psp.view().warns == (what == 0));
    }
}

TEST(a_game_has_its_room_before_covers) {
    Library psp;
    psp.files.space = 256 * MB + 100'000;
    psp.restart().open_library();
    CHECK(psp.files.space >= 256 * MB && psp.parts() == 1);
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
    psp.open_covers().go_to("Delete");
    CHECK(has(psp.the("Delete").detail, "KB"));
    psp.press(Key::Ok);
    CHECK(psp.view().asks && has(psp.view().message, "Your games stay"));
    psp.press(Key::Ok);
    CHECK(psp.parts() == 1);
    psp.press({Key::Ok, Key::Right, Key::Ok});
    CHECK(psp.parts() == 0 && psp.the("Delete").detail == "None" && psp.view().message == "The saved covers are deleted.");
    psp.press(Key::Ok);
    CHECK(!psp.view().asks);  // there is nothing
}

// ---- All of them

TEST(all_covers) {
    Library psp;
    psp.restart().open_library();
    psp.open_covers().go_to("Download all").press(Key::Ok);
    // 33 games, 6 of them saved. The console that isn't shown doesn't count.
    CHECK(psp.view().title == "Download all covers?" && has(psp.view().message, "About 27 covers are missing. They take 1.2 MB on the memory stick."));
    psp.press(Key::Back);
    CHECK(psp.view().title == "Covers" && psp.the("Download all").detail.empty() && psp.asked() == 6);
    psp.start_all();
    CHECK(psp.view().title == "Covers" && psp.the("Download all").detail == "27 covers left" && psp.view().working);
    psp.load(5);
    CHECK(psp.the("Download all").detail == "22 covers left");
    psp.settle();
    // Each of them once. A game without a cover, and the one that can't be opened, are done too.
    CHECK(psp.asked() == 32 && psp.the("Download all").detail == "Done" && !psp.view().working);
    CHECK(psp.parts() == 4);
    // Then the library needs no request for a cover.
    psp.press({Key::Back, Key::Back});
    for (const char* game : {"Game 10", "Game 25", "Game 39"}) CHECK(psp.to_game(game).view().kind == Kind::Library && psp.shown().starts_with("packed"));
    CHECK(psp.asked() == 32);
    // Another time there is only the game without one.
    psp.open_covers().go_to("Download all").press(Key::Ok);
    CHECK(has(psp.view().message, "About 1 cover is missing. It takes "));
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
    CHECK(psp.asked() == 10 && psp.the("Download all").detail.empty() && !psp.view().working);
    psp.restart();
    CHECK(psp.asked() == 10);
    psp.open_covers().go_to("Download all").press(Key::Ok);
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

TEST(leaving_the_page_ends_the_count) {
    Library psp;
    psp.restart().open_covers().go_to("Download all");
    psp.app->key(Key::Ok);
    CHECK(psp.the("Download all").detail == "Counting" && psp.view().keys.front().second == "Stop");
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
    while (psp.app->work(Worker::Jobs) && psp.view().cells.empty()) {}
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
    CHECK(psp.view().message == "It waits until your games are downloaded." && psp.the("Download all").detail.ends_with(" covers left"));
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
    CHECK(has(psp.view().message, "It stopped because the server") && psp.view().warns && !psp.view().working);
    CHECK(psp.the("Download all").detail == "Stopped, 28 covers left");
    const int asked = psp.asked();
    psp.pass(500);
    CHECK(psp.asked() == asked);
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle();
    CHECK(psp.the("Download all").detail == "Done");
}

TEST(all_covers_on_a_stick_that_can_not_take_them) {
    for (const bool full : {true, false}) {
        Library psp;
        if (full) psp.files.space = 256 * MB + 10'000;
        psp.restart().open_covers().go_to("Download all").press(Key::Ok);
        CHECK(has(psp.view().message, "There is no room for them now: 256 MB always stay free.") == full);
        if (!full)
            psp.files.before = [&](std::string_view call, const std::string&) {
                if (call == "append") psp.files.failAt = psp.files.calls + 1;
            };
        psp.press({Key::Right, Key::Ok}).pass(300);
        CHECK(psp.the("Download all").detail.starts_with("Stopped, ") && psp.view().warns && !psp.view().working);
        CHECK(has(psp.view().message, full ? "256 MB on the memory stick" : "nothing can be saved on the memory stick"));
        CHECK(psp.files.space >= 256 * MB);
    }
}

TEST(all_covers_with_another_choice_of_consoles) {
    Library psp;
    psp.restart().start_all().load(3);
    psp.app->key(Key::Back);
    psp.app->key(Key::Down);
    CHECK(psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text == "Show all consoles");
    psp.press(Key::Ok).pass(1);
    CHECK(psp.site.count("platform_ids=8") > 0);
    CHECK(psp.the("Covers").detail.empty());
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
    CHECK(psp.parts() >= 4);
}

TEST_MAIN
