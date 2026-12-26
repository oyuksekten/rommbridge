// Covers while the player goes through a list with the button held, in the whole app. The times are made up, see below.
#include "app_tools_psp.hpp"
#include "../../core/source/saved_covers.hpp"

namespace {

constexpr int rowTime = 90;  // milliseconds: a held button's next row
// On a PSP-3000 a read took 20 ms on average and 201 at most, and unpacking 31 and 69. These are made up so that they give about the
// same averages and the same most. A read of 64 KB takes as long here as one of 16 KB, which nobody has measured.
constexpr int read_time(int number) { return number % 25 == 24 ? 201 : number % 8 == 7 ? 40 : 10; }
constexpr int unpack_time(int number) { return number % 10 == 9 ? 69 : 27; }
constexpr size_t shownBytes = 46'132, packedBytes = 11'800;
constexpr size_t limit = 2 << 20;  // for all covers that can be drawn

// 402 games, and their covers are all saved.
struct Shelf : Psp {
    int took = 0;  // by the thread for covers, in a step
    int reads = 0, unpacked = 0;
    bool stickAway = false;
    size_t pictureBytes = shownBytes;

    explicit Shelf(int games = 402) {
        site.coverTime = "1";
        site.games.clear();
        for (int i = 0; i < games; ++i) site.games.push_back({1000 + i, "Game " + std::to_string(1000 + i), "psp", {{i + 1, "a.iso", 1000}}});
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":)" + std::to_string(games) + "}]";
        packCover = [](const std::string& file, bool&) { return file + std::string(packedBytes - file.size(), '.'); };
        unpackCover = [this](const std::string& file, bool&) {
            took += unpack_time(unpacked++);
            return file + std::string(pictureBytes - file.size(), '.');
        };
        files.before = [this](std::string_view call, const std::string& path) {
            if (stickAway && has(path, "/covers")) files.failAt = files.calls + 1;
            else if (call == "read" && path.ends_with(".covers")) took += read_time(reads++);
        };
        start();
        to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to("Download all covers").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
        CHECK(row(view(), "Download all covers").detail == "Done");
        start();
    }
    std::string at_cursor() const {
        const View now = view();
        return now.cells.at(static_cast<size_t>(now.cursor)).cover;
    }
    bool shows() const { return !app->cover(at_cursor()).empty(); }
    std::string cover_of(int game) const { return "/assets/romm/resources/roms/10/" + std::to_string(1000 + game) + "/cover/small.png?ts=1"; }
    // What all covers that are here take, and how many there are.
    std::pair<size_t, int> held() const {
        size_t bytes = 0;
        int count = 0;
        for (const Game& game : site.games) {
            const size_t size = app->cover(name_of(game)).size();
            bytes += size;
            count += size > 0;
        }
        return {bytes, count};
    }
    std::string name_of(const Game& game) const {
        std::string name = at_cursor();
        const std::string id = std::to_string(1000 + app_id());
        const size_t place = name.find("/" + id + "/");
        CHECK(place != name.npos);
        return name.replace(place + 1, id.size(), std::to_string(game.id));
    }
    int app_id() const { return view().cells.at(static_cast<size_t>(view().cursor)).id - 1000; }
    // The threads work for so long.
    int time = 0;
    void work(int milliseconds) {
        time += milliseconds;
        while (app->work(Worker::Jobs)) {}
        while (time > 0) {
            took = 0;
            if (!app->work(Worker::Covers)) time = 0;
            time -= took;
        }
    }
    // With the button held.
    struct Held {
        int atOnce = 0;  // so many rows had their cover when the cursor came to them
        int shown = 0;   // before the next row
    };
    Held hold(Key key, int rows) {
        Held held;
        for (int i = 0; i < rows; ++i) {
            app->key(key);
            held.atOnce += shows();
            work(rowTime);
            held.shown += shows();
        }
        return held;
    }
};

}  // namespace

TEST(most_rows_show_their_cover_with_the_button_held) {
    Shelf psp;
    psp.open_library();
    for (const auto& [key, rows] : {std::pair(Key::Down, 200), std::pair(Key::Up, 100), std::pair(Key::Down, 100)}) {
        const int reads = psp.reads, unpacked = psp.unpacked;
        const auto [atOnce, shown] = psp.hold(key, rows);
        std::printf("  held for %d rows: %d had their cover at once, %d before the next row; %d reads, %d unpacked\n", rows, atOnce, shown,
                    psp.reads - reads, psp.unpacked - unpacked);
        CHECK(atOnce >= rows * 95 / 100 && shown >= rows * 95 / 100);
    }
}

TEST(the_memory_for_covers_has_a_limit) {
    Shelf psp;
    psp.open_library();
    size_t most = 0;
    int covers = 0;
    for (const auto& [key, rows] : {std::pair(Key::Down, 60), std::pair(Key::Up, 30), std::pair(Key::Next, 9), std::pair(Key::NextLetter, 3), std::pair(Key::Down, 20)})
        for (int i = 0; i < rows; ++i) {
            psp.app->key(key);
            psp.work(400);
            const auto [bytes, count] = psp.held();
            most = std::max(most, bytes);
            covers = std::max(covers, count);
        }
    std::printf("  held at once: %d covers, %zu bytes\n", covers, most);
    CHECK(most <= limit && covers > 30 && covers <= 45);
}

// The app's pictures are never larger than shownBytes, and 45 of those fit. Only with larger ones the bytes are the limit. The app
// expects shownBytes of the one that it unpacks, so that one can be too much until the next step.
TEST(the_memory_for_larger_covers_has_the_same_limit) {
    Shelf psp;
    const size_t large = psp.pictureBytes = 70'000;
    psp.open_library();
    size_t most = 0;
    int covers = 0;
    for (const auto& [key, rows] : {std::pair(Key::Down, 40), std::pair(Key::Up, 20), std::pair(Key::Next, 5)})
        for (int i = 0; i < rows; ++i) {
            psp.app->key(key);
            psp.work(400);
            CHECK(psp.shows());
            const auto [bytes, count] = psp.held();
            most = std::max(most, bytes);
            covers = std::max(covers, count);
        }
    std::printf("  held at once: %d covers, %zu bytes\n", covers, most);
    CHECK(most <= limit + large - shownBytes && covers > 25 && covers < 45);
}

// After a jump and after a change of direction, the one that the player is at comes before all others.
TEST(the_cursor_s_cover_is_the_first) {
    Shelf psp;
    psp.open_library();
    psp.settle();
    for (const Key key : {Key::Next, Key::Next, Key::Next, Key::Next, Key::Next, Key::Next, Key::Next}) {
        psp.app->key(key);
        const int before = psp.unpacked;
        while (!psp.shows() && psp.unpacked < before + 5) psp.app->work(Worker::Jobs) || psp.app->work(Worker::Covers);
        CHECK(psp.shows() && psp.unpacked <= before + 1);
    }
}

TEST(the_order_at_a_change_of_direction) {
    Shelf psp;
    psp.open_library();
    for (int i = 0; i < 12; ++i) psp.press(Key::Next);
    psp.app->key(Key::Down);
    psp.work(200);
    const int here = psp.app_id();
    // Now those below come. After a turn, those above.
    psp.app->key(Key::Next);
    psp.app->key(Key::Next);
    psp.app->key(Key::Next);
    psp.app->key(Key::Next);
    psp.app->key(Key::Next);
    psp.app->key(Key::Next);
    psp.app->key(Key::Up);
    while (psp.app->work(Worker::Jobs)) {}
    const int turned = psp.app_id();
    CHECK(turned > here);
    const auto id = [&](int game) { return !psp.app->cover(psp.name_of(psp.site.games.at(static_cast<size_t>(game)))).empty(); };
    std::vector<int> order, before;
    for (int game = 0; game < 402; ++game)
        if (id(game)) before.push_back(game);
    CHECK(!std::ranges::contains(before, turned));
    for (int i = 0; i < 400 && order.size() < 6; ++i) {
        psp.app->work(Worker::Covers);
        for (int game = std::max(turned - 30, 0); game < std::min(turned + 30, 402); ++game)
            if (id(game) && !std::ranges::contains(before, game) && !std::ranges::contains(order, game)) order.push_back(game);
    }
    CHECK(order == (std::vector{turned, turned - 1, turned - 2, turned - 3, turned - 4, turned - 5}));
}

// Those that lie beside each other on the stick come with one call.
TEST(neighbours_are_read_together) {
    Shelf psp;
    psp.open_library();
    psp.settle();
    std::printf("  at first: %d reads, %d unpacked\n", psp.reads, psp.unpacked);
    CHECK(psp.unpacked == 25 && psp.reads <= 16);  // 11 of them tell what is saved
    const int reads = psp.reads, unpacked = psp.unpacked;
    for (int i = 0; i < 100; ++i) psp.press(Key::Down);
    std::printf("  in 100 rows: %d reads\n", psp.reads - reads);
    CHECK(psp.unpacked == unpacked + 100 && psp.reads - reads <= 100 / 4);
}

// A console whose covers have no list yet: the first ones don't wait until all heads are read.
TEST(the_first_look_at_a_console) {
    Shelf psp(150);
    std::vector<std::pair<std::string, long long>> log;
    psp.log = [&](const char* text, long long number) { log.emplace_back(text, number); };
    psp.start();
    psp.reads = 0;
    psp.app->key(Key::Ok);  // the only console
    for (int i = 0; i < 500 && (psp.view().cells.empty() || !psp.shows()); ++i) psp.app->work(Worker::Jobs) || psp.app->work(Worker::Covers);
    std::printf("  the first cover after %d reads", psp.reads);
    CHECK(psp.shows() && psp.reads <= 25);
    psp.settle();
    std::printf(", those around it after %d\n", psp.reads);
    CHECK(std::ranges::count(log, "the list's first saved cover was here after ms:", &std::pair<std::string, long long>::first) == 1);
}

// Covers that can't be read now are saved all the same: they are read when the stick is back, and the server isn't asked for them.
TEST(the_stick_is_away_for_a_moment) {
    for (const bool online : {false, true}) {
        Shelf psp;
        psp.open_library();
        for (int i = 0; i < 10; ++i) psp.press(Key::Down);
        if (!online) psp.site.nets[origin + "/assets/romm"] = rb::Net::Offline;
        const int asked = psp.site.count("/cover/small");
        psp.stickAway = true;
        for (int i = 0; i < 12; ++i) psp.press(Key::Down);
        psp.pass(25);
        psp.stickAway = false;
        psp.pass(static_cast<int>(rb::SavedCovers::pauseSeconds) + 1);
        CHECK(psp.shows());  // nobody has pressed a key
        int shown = 0;
        for (int i = 0; i < 60; ++i) {
            psp.press(Key::Down);
            shown += psp.shows();
        }
        std::printf("  the server %s: %d of 60 shown, %d asked for\n", online ? "answers" : "is away", shown, psp.site.count("/cover/small") - asked);
        CHECK(shown == 60 && psp.site.count("/cover/small") == asked);
    }
}

// But one that isn't saved comes from the server meanwhile.
TEST(a_new_cover_while_the_stick_is_away) {
    Shelf psp;
    psp.site.games.insert(psp.site.games.begin() + 20, {5000, "Game 1019b", "psp", {{5000, "a.iso", 1000}}});
    psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":403}])";
    psp.start();
    psp.open_library();
    psp.stickAway = true;
    const int asked = psp.site.count("/cover/small");
    for (int i = 0; i < 40 && psp.at_cursor().find("/5000/") == std::string::npos; ++i) psp.press(Key::Down);
    CHECK(psp.at_cursor().find("/5000/") != std::string::npos && psp.shows() && psp.site.count("/cover/small") == asked + 1);
}

// The console was never looked at before the stick was away, so nobody knows what is saved. The server isn't there either.
TEST(a_console_that_is_opened_while_the_stick_is_away) {
    Shelf psp;
    psp.stickAway = true;
    psp.start();
    psp.site.nets[origin + "/assets/romm"] = rb::Net::Offline;
    psp.open_library();
    CHECK(!psp.shows());
    psp.stickAway = false;
    psp.pass(static_cast<int>(rb::SavedCovers::pauseSeconds) + 1);
    for (int i = 0; i < 40; ++i) {
        CHECK(psp.shows());
        psp.press(Key::Down);
    }
}

// The log tells how long the first cover took, not how long the player was in the list before the covers were wanted.
TEST(the_time_of_the_first_cover_is_only_for_a_list_with_covers) {
    Shelf psp(60);
    int told = 0;
    psp.log = [&](const char* text, long long) { told += std::string(text) == "the list's first saved cover was here after ms:"; };
    psp.start();
    psp.open_library();
    CHECK(told == 1);
    psp.press({Key::ChangeView, Key::Back});
    psp.open_library();
    for (int i = 0; i < 40; ++i) psp.press(Key::Down);
    CHECK(told == 1);
    psp.press(Key::ChangeView);
    CHECK(told == 1 && psp.shows());
    psp.press(Key::Back);
    psp.open_library();
    CHECK(told == 2);
}

// The others come from the server only as far as the player can see them soon.
TEST(few_covers_are_asked_for) {
    Shelf psp;
    for (const auto& [path, file] : std::map(psp.files.files))
        if (path.ends_with(".covers")) psp.files.files.erase(path);
    const int before = psp.site.count("/cover/small");
    psp.start();
    psp.open_library();
    psp.settle();
    CHECK(psp.site.count("/cover/small") == before + 6);
    psp.press(Key::Down);
    CHECK(psp.site.count("/cover/small") == before + 7);
}

// A game whose cover isn't saved doesn't wait for the saved ones after it.
TEST(a_new_cover_does_not_wait_for_the_saved_ones) {
    Shelf psp;
    psp.site.games[0].changed = "2026-02-01T00:00:00+00:00";
    psp.site.coverTime = "2";  // all of them are another picture now
    const int before = psp.site.count("/cover/small");
    psp.start();
    psp.open_library();
    CHECK(psp.shows() && psp.site.count("/cover/small") > before);
}

TEST_MAIN
