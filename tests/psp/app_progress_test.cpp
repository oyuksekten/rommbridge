// "Download all covers" and "Download all game lists": how far they are, and how long they still take, in the whole app.
#include "app_tools_psp.hpp"

namespace {

const std::string allLists = "Download all game lists", allCovers = "Download all covers", pictures = "/cover/small";
const std::string comesNext = "Comes next";

// 400 games for the PSP, of which every fifth has no cover, and 20 for the Super Nintendo.
struct Shelves : Psp {
    Shelves() {
        packCover = [](const std::string& file, bool&) { return "packed " + file; };
        site.coverTime = "1";
        site.games.clear();
        for (int i = 0; i < 400; ++i) site.games.push_back({1000 + i, "Game " + std::to_string(1000 + i), "psp", {{i + 1, "a.iso", 1000}}, i % 5 != 0});
        for (int i = 0; i < 20; ++i) site.games.push_back({2000 + i, "Other " + std::to_string(10 + i), "snes", {{2000 + i, "a.sfc", 1000}}});
        count(400);
    }
    void count(int games) {
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":)" + std::to_string(games) +
                         R"(},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":20}])";
    }
    Shelves& restart() {
        make();
        app->tick();
        while (app->work(Worker::Jobs)) {}
        return *this;
    }
    // Only the Jobs thread works, so nothing of it is loaded.
    void tap(std::initializer_list<Key> keys) {
        for (const Key key : keys) {
            app->key(key);
            while (app->work(Worker::Jobs)) {}
        }
    }
    void to(const std::string& text) {
        for (int i = 0; i < 20; ++i) app->key(Key::Up);
        for (int i = 0; i < 20 && view().rows.at(static_cast<size_t>(view().cursor)).text != text; ++i) app->key(Key::Down);
        CHECK(view().rows.at(static_cast<size_t>(view().cursor)).text == text);
    }
    Shelves& open() {
        for (int i = 0; i < 4 && view().title != "Settings"; ++i) tap({Key::NextTab});
        to("Lists and covers");
        tap({Key::Ok});
        CHECK(view().title == "Lists and covers");
        return *this;
    }
    // Up to the question.
    Shelves& ask_for(const std::string& what) {
        to(what);
        tap({Key::Ok});
        if (!view().asks) tap({Key::Downloads});
        CHECK(view().asks);
        return *this;
    }
    Shelves& start_all(const std::string& what) {
        ask_for(what);
        tap({Key::Right, Key::Ok});
        return *this;
    }
    // So many seconds, in each of which the Covers thread does `steps` things.
    void go(int seconds, int steps) {
        for (int i = 0; i < seconds; ++i) {
            for (int step = 0; step < steps; ++step) app->work(Worker::Covers);
            while (app->work(Worker::Jobs)) {}
            ++clock;
            app->tick();
        }
    }
    // The Covers thread works until so many covers came.
    void load(int covers) {
        const int before = site.count(pictures);
        for (int i = 0; i < 2000 && site.count(pictures) < before + covers; ++i) app->work(Worker::Covers);
        go(1, 0);
    }
    Row the(const std::string& text) const { return row(view(), text); }
    std::string notes(const std::string& what) const {
        for (const auto& [path, file] : files.files)
            if (path.starts_with(data + "/all-" + what + "-")) return file.data;
        return "";
    }
};

}  // namespace

TEST(the_bar_and_the_numbers) {
    Shelves psp;
    psp.restart().open().start_all(allCovers);
    CHECK(psp.the(allCovers).percent == 0 && psp.the(allCovers).detail == "0 of 420 covers, 0%" && psp.the(allLists).percent == -1);
    psp.load(10);
    CHECK(psp.the(allCovers).detail == "15 of 420 covers, 3%" && psp.the(allCovers).percent == 3);  // with five that have none
    psp.settle();
    CHECK(psp.the(allCovers).detail == "Done" && psp.the(allCovers).percent == -1);
}

TEST(the_lists_have_their_own) {
    Shelves psp;
    psp.restart().open().start_all(allLists);
    CHECK(psp.the(allLists).percent == 0 && psp.the(allLists).detail == "0 of 420 games, 0%" && psp.the(allCovers).percent == -1);
    for (int i = 0; i < 200 && psp.the(allLists).percent == 0; ++i) psp.go(1, 1);
    CHECK(psp.the(allLists).detail == "25 of 420 games, 5%");
    psp.start_all(allCovers);
    CHECK(psp.the(allCovers).detail == comesNext && psp.the(allCovers).percent == -1 && psp.the(allLists).percent == 5);
    for (int i = 0; i < 200 && psp.the(allLists).detail != "Done"; ++i) psp.go(1, 1);
    CHECK(psp.the(allCovers).detail.starts_with("0 of 420 covers") && psp.the(allLists).percent == -1);
}

TEST(the_time_left) {
    Shelves psp;
    psp.restart().open().start_all(allCovers);
    psp.go(10, 1);
    CHECK(psp.view().message == "Working out the time left. You can leave this page.");
    psp.go(50, 1);
    // A cover each second, and a page for 25 of them; a fifth has none.
    CHECK(psp.view().message == "About 5 min left for the covers. You can leave this page.");
    psp.tap({Key::Back});
    CHECK(has(psp.the("Lists and covers").detail, " covers left, ") && has(psp.the("Lists and covers").detail, "%, about 5 min"));
    psp.tap({Key::Back});
    CHECK(psp.view().kind == Kind::Home && has(psp.view().bar, " covers left, ") && has(psp.view().bar, "%, about 5 min"));
}

TEST(no_time_while_it_waits) {
    Shelves psp;
    psp.restart().open().start_all(allCovers);
    psp.go(60, 1);
    psp.site.nets[origin] = rb::Net::Offline;
    psp.go(4, 1);
    CHECK(psp.view().message == "The server doesn't answer. It tries again soon." && psp.the(allCovers).percent > 10);
    psp.tap({Key::Back});
    CHECK(psp.the("Lists and covers").detail.ends_with("%"));
    psp.open();
    psp.site.nets.clear();
    psp.go(28, 0);
    const std::string before = psp.the(allCovers).detail;
    // It goes on where it was, and the wait isn't in the time.
    psp.go(3, 1);
    CHECK(psp.view().message.starts_with("About 5 min left") && psp.the(allCovers).detail != before);
    psp.app->hold("Battery is low. Connect the charger.");
    CHECK(psp.view().message == "Battery is low. Connect the charger.");
}

TEST(the_same_percent_after_a_restart) {
    Shelves psp;
    psp.restart().open().start_all(allCovers);
    psp.load(160);  // eight pages: 200 of 400 games, of which 40 have no cover
    const Row before = psp.the(allCovers);
    CHECK(before.detail == "200 of 420 covers, 47%" && has(psp.notes("covers"), "percent 47") && has(psp.notes("covers"), "without 10 40"));
    psp.restart().open();
    CHECK(psp.the(allCovers).detail == before.detail && psp.the(allCovers).percent == before.percent);
    // It only looks through the pages from before.
    psp.go(2, 4);
    CHECK(psp.the(allCovers).detail == before.detail && psp.view().message == "Working out the time left. You can leave this page.");
    psp.settle();
    CHECK(psp.the(allCovers).detail == "Done" && has(psp.notes("covers"), "percent 0"));
}

TEST(a_total_that_grows_and_shrinks) {
    Shelves psp;
    psp.restart().open().start_all(allCovers);
    psp.load(80);
    CHECK(psp.the(allCovers).detail == "100 of 420 covers, 23%");
    // More games on the server: the number says so, and the bar stays.
    for (int i = 0; i < 400; ++i) psp.site.games.push_back({3000 + i, "Later " + std::to_string(1000 + i), "psp", {{3000 + i, "a.iso", 1000}}});
    psp.go(1, 1);
    CHECK(has(psp.the(allCovers).detail, " of 820 covers, 23%") && psp.the(allCovers).percent == 23);
    psp.count(800);
    psp.restart().open();
    CHECK(has(psp.the(allCovers).detail, "105 of 820 covers, 23%") && psp.the(allCovers).percent == 23);
    psp.load(120);
    const int most = psp.the(allCovers).percent;
    CHECK(most >= 23);
    psp.site.games.resize(420);
    psp.go(1, 5);
    CHECK(has(psp.the(allCovers).detail, " of 420 covers, ") && psp.the(allCovers).percent >= most);
    int before = 0;
    for (int i = 0; i < 500 && psp.the(allCovers).percent >= 0; ++i) {
        const int now = psp.the(allCovers).percent;
        CHECK(now >= before && now < 100);
        before = now;
        psp.go(1, 3);
    }
    CHECK(psp.the(allCovers).detail == "Done");
}

TEST(a_new_start_begins_anew) {
    Shelves psp;
    psp.restart().open().start_all(allCovers);
    psp.load(160);
    CHECK(psp.the(allCovers).percent == 47);
    psp.to(allCovers);
    psp.tap({Key::Ok});  // stops it
    psp.to("Delete saved covers");
    psp.tap({Key::Ok, Key::Right, Key::Ok});
    psp.start_all(allCovers);
    CHECK(psp.the(allCovers).percent < 47);
}

// From what was measured the last time, and without that no guess.
TEST(the_time_in_the_question) {
    Shelves psp;
    psp.restart().open().ask_for(allCovers);
    CHECK(has(psp.view().message, "MB on the memory stick.") && !has(psp.view().message, " min"));
    psp.tap({Key::Right, Key::Ok});
    psp.go(100, 1);
    CHECK(has(psp.notes("covers"), "in an hour "));
    psp.to(allCovers);
    psp.tap({Key::Ok});  // stops it
    psp.restart().open().ask_for(allCovers);
    CHECK(has(psp.view().message, " on the memory stick and about 5 min."));
    // Nobody has measured the lists yet.
    psp.tap({Key::Back, Key::Back});
    if (psp.view().title == "Settings") psp.open();
    psp.ask_for(allLists);
    CHECK(!has(psp.view().message, " min"));
    psp.tap({Key::Back, Key::Back});
    if (psp.view().title == "Settings") psp.open();
    psp.ask_for("Download all lists and covers");
    CHECK(has(psp.view().message, "Together they take") && !has(psp.view().message, " min"));
}

// The notes are written while the walk goes on, but not for each cover, and never when the PSP is about to sleep.
TEST(how_often_it_is_noted) {
    Shelves psp;
    psp.restart().open().start_all(allCovers);
    int writes = 0;
    psp.files.before = [&](std::string_view call, const std::string& path) { writes += call == "write_atomic" && has(path, "/all-covers-"); };
    psp.settle();
    CHECK(writes > 0 && writes <= 100 + 17 + 5 && psp.site.count(pictures) == 340);
    psp.start_all(allCovers);
    psp.load(40);
    psp.app->hold("Going to sleep.");
    writes = 0;
    psp.go(3, 3);
    CHECK(writes == 0 && psp.app->holding());
}

TEST_MAIN
