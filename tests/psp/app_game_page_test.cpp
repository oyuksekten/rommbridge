// The buttons of a game's page in the app: the arrows, the footer, and many files.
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

TEST(many_files_scroll) {
    Player psp;
    Game& game = psp.site.games[0];
    game.files[0] = {110, "Alpha.pbp", 1000};
    for (int i = 0; i < 12; ++i) game.files.push_back({900 + i, "Extra " + std::to_string(i) + ".bin", 1000});
    psp.serve();
    psp.start();
    psp.open_library().to_game("Alpha").press(Key::Ok);
    CHECK(psp.on_page() && psp.row_at_cursor() == "Download" && label(psp.view(), Key::Next) == "Page");
    const int total = psp.view().total;
    CHECK(total > 13 && static_cast<int>(psp.view().rows.size()) < total && psp.view().first == 0);
    for (int i = 0; i < 20; ++i) psp.press(Key::Down);
    const View end = psp.view();
    CHECK(end.first + end.cursor == total - 1 && end.cursor == static_cast<int>(end.rows.size()) - 1 && psp.ok().empty());
    psp.press({Key::Previous, Key::Previous, Key::Previous});
    CHECK(psp.view().first == 0 && psp.row_at_cursor() == "Download");
}

TEST_MAIN
