// The buttons of a game's page in the app: the arrows, the footer, and a page whose buttons change while it is open.
#include "app_tools_psp.hpp"

namespace {

const std::string iso = "ms0:/ISO/Alpha.iso";

struct Player : Psp {
    Player() { startsGames = true; }
    // Alpha was downloaded, and its page is opened from Downloads.
    Player& on_alpha() {
        start();
        download_one("Alpha").download().press(Key::Ok);
        CHECK(on_page() && row_at_cursor() == "Play");
        pass(5);
        return *this;
    }
    bool on_page() const { return view().kind == Kind::Game && view().title == "Alpha"; }
    std::string ok() const { return label(view(), Key::Ok); }
    // Until the page shows it, and no longer.
    void downloads_end() {
        app->work(Worker::Downloads);
        pass(1);
    }
    bool has_row(const std::string& text) const { return std::ranges::contains(view().rows, text, &Row::text); }
};

}  // namespace

TEST(left_and_right_go_between_the_tiles) {
    Player psp;
    psp.on_alpha();
    CHECK(psp.ok() == "Play" && psp.press(Key::Right).view().cursor == 0);
    psp.press(Key::Down);
    CHECK(psp.row_at_cursor() == "Get again" && psp.ok() == "Download again");
    psp.press(Key::Right);
    CHECK(psp.row_at_cursor() == "Delete" && psp.ok() == "Delete from this PSP");
    psp.press({Key::Right, Key::Down});
    CHECK(psp.row_at_cursor() == "Delete");
    psp.press(Key::Left);
    CHECK(psp.row_at_cursor() == "Get again");
    psp.press({Key::Right, Key::Up});
    CHECK(psp.row_at_cursor() == "Play");
    // Up and Down alone never reach the one that deletes.
    psp.press({Key::Down, Key::Down, Key::Next, Key::Next});
    CHECK(psp.row_at_cursor() == "Get again");
    psp.app->key(Key::Right, true);
    psp.app->key(Key::Right, true);
    CHECK(psp.row_at_cursor() == "Delete");
}

// The same in the library.
TEST(the_tiles_from_the_library) {
    Player psp;
    psp.put(iso, an_iso(""));
    psp.start();
    psp.open_library().to_game("Alpha").press({Key::Ok, Key::Down, Key::Right});
    CHECK(psp.on_page() && psp.row_at_cursor() == "Delete");
    psp.press(Key::Previous);
    CHECK(psp.row_at_cursor() == "Play");
}

// The player was about to open Downloads.
TEST(a_press_just_after_a_download_has_ended_does_not_play) {
    Player psp;
    psp.start();
    psp.download_one("Alpha").press(Key::Ok).go_to("Game page").press(Key::Ok);
    CHECK(psp.on_page() && psp.ok() == "Open Downloads");
    psp.downloads_end();
    CHECK(psp.on_page() && psp.row_at_cursor() == "Play");
    psp.press(Key::Ok);
    CHECK(!psp.app->take_start() && psp.view().message.empty() && psp.row_at_cursor() == "Play");
    psp.pass(2).press(Key::Ok);
    CHECK(psp.app->take_start());
}

// It was deleted with this app, or it was gone already when the player wanted that.
TEST(a_press_just_after_the_game_is_gone_does_not_download) {
    for (const bool there : {true, false}) {
        Player psp;
        psp.on_alpha();
        if (!there) psp.files.files.erase(iso);
        psp.go_to("Delete").press(Key::Ok);
        if (there) {
            psp.press({Key::Right, Key::Ok});
            CHECK(psp.has_row("Being deleted from this PSP") && psp.ok().empty());
            psp.downloads_end();
        }
        CHECK(psp.on_page() && psp.row_at_cursor() == "Download" && !psp.app->take_start());
        const std::string message = psp.view().message;
        psp.press(Key::Ok);
        CHECK(psp.on_page() && psp.row_at_cursor() == "Download" && psp.view().message == message);
        psp.pass(2).press(Key::Ok);
        CHECK(psp.view().title == "Downloads");
    }
}

// An arrow shows that the player has seen it, but only when it goes somewhere.
TEST(after_an_arrow_a_press_counts_at_once) {
    for (const bool moves : {true, false}) {
        Player psp;
        psp.start();
        psp.download_one("Alpha").press(Key::Ok).go_to("Game page").press(Key::Ok);
        psp.downloads_end();
        if (moves) psp.press({Key::Down, Key::Up});
        else psp.press({Key::Up, Key::Left, Key::Right, Key::Previous});
        CHECK(psp.row_at_cursor() == "Play");
        psp.press(Key::Ok);
        CHECK(static_cast<bool>(psp.app->take_start()) == moves);
        if (moves) continue;
        psp.pass(2).press(Key::Ok);
        CHECK(psp.app->take_start());
    }
}

// The clock can be set while the page is open. The pause still ends after two seconds, and not before one has gone by.
TEST(a_press_after_the_clock_was_set) {
    for (const int hours : {-1, 1}) {
        Player psp;
        psp.start();
        psp.download_one("Alpha").press(Key::Ok).go_to("Game page").press(Key::Ok);
        psp.clock = 50'000;
        psp.settle();
        psp.downloads_end();
        CHECK(psp.on_page() && psp.row_at_cursor() == "Play");
        psp.clock += static_cast<uint64_t>(hours * 3600);
        psp.press(Key::Ok);
        CHECK(!psp.app->take_start());
        psp.settle().press(Key::Ok);
        CHECK(!psp.app->take_start());
        psp.pass(1).press(Key::Ok);
        CHECK(psp.app->take_start());
    }
}

// Also after a second has gone by at the end of the page, when its rows are listed again.
TEST(the_cursor_is_always_in_the_view) {
    for (const int more : {1, 12, 60})
        for (const int wait : {0, 2}) {
            Player psp;
            Game& game = psp.site.games[0];
            game.files[0] = {110, "Alpha.pbp", 1000};
            for (int i = 0; i < more; ++i) game.files.push_back({900 + i, "Extra " + std::to_string(i) + ".bin", 1000});
            psp.serve();
            psp.start();
            psp.open_library().to_game("Alpha").press(Key::Ok);
            const auto at = [&] {
                const View view = psp.view();
                CHECK(view.first >= 0 && view.cursor >= 0 && view.cursor < static_cast<int>(view.rows.size()));
                CHECK(view.first + static_cast<int>(view.rows.size()) <= view.total && view.rows.size() < 60);
                return view.first + view.cursor;
            };
            CHECK(psp.on_page() && at() == 0 && psp.ok() == "Download");
            for (int i = 0; i < more + 3; ++i) {
                const int before = at();
                psp.press(Key::Down);
                CHECK(at() > before || before == psp.view().total - 1);
            }
            CHECK(at() == psp.view().total - 1 && psp.ok().empty());
            psp.pass(wait);
            CHECK(at() == psp.view().total - 1);
            for (int i = more - 1; i > 0; --i) {
                psp.app->key(Key::Up);
                CHECK(psp.row_at_cursor() == "Extra " + std::to_string(i - 1) + ".bin");
                if (i % 5 == 0) psp.pass(wait);
                at();
            }
            for (int i = 0; i < more; ++i) psp.press(Key::Previous);
            CHECK(at() == 0 && psp.row_at_cursor() == "Download");
        }
}

TEST_MAIN
