// The app's own tiles on Home come and go, and the cursor stays on its tile.
#include "../../core/source/home_row.hpp"
#include "../check.hpp"

using rb::HomeCursor;
using rb::HomeRow;
using rb::HomeTile;

TEST(my_games_is_always_there) {
    const HomeRow row;
    CHECK(row.size() == 1 && row.has(0) && !row.has(1) && !row.has(-1) && row.at(0) == HomeTile::MyGames);
    CHECK(row.place_of(HomeTile::MyGames) == 0 && row.place_of(HomeTile::Continue) == -1);
}

TEST(the_first_tile_until_the_player_moves) {
    HomeRow row;
    CHECK(row.show({HomeTile::Continue, HomeTile::MyGames}, {0, 0}, 3, false) == HomeCursor(0, 0));
    HomeRow other;
    CHECK(other.show({HomeTile::Continue, HomeTile::MyGames}, {0, 0}, 3, true) == HomeCursor(1, 0));
    CHECK(other.at(1) == HomeTile::MyGames && other.place_of(HomeTile::MyGames) == 1);
    // Nothing new.
    CHECK(other.show({HomeTile::Continue, HomeTile::MyGames}, {0, 0}, 3, true) == HomeCursor(0, 0));
    // The tile under the cursor goes.
    CHECK(other.show({HomeTile::MyGames}, {0, 0}, 3, true) == HomeCursor(0, 0));
}

// Four tiles in a row, and two rows on the screen.
TEST(a_console_stays_under_the_cursor_and_in_its_line) {
    for (int consoles = 1; consoles < 20; ++consoles)
        for (int place = 1; place <= consoles; ++place)
            for (int first = 0; first <= place / 4 * 4; first += 4) {
                if (place - first >= 8 || (first > 0 && first + 4 > consoles)) continue;
                HomeRow row;
                const HomeCursor more = row.show({HomeTile::Continue, HomeTile::MyGames}, {place, first}, consoles, true);
                CHECK(more.place == place + 1 && more.first % 4 == 0 && more.place >= more.first && more.place < more.first + 8);
                if (more.place / 4 >= (place - first) / 4) CHECK((more.place - more.first) / 4 == (place - first) / 4 || more.first == 0 || more.first + 8 > consoles + 2 - 4);
                const HomeCursor back = row.show({HomeTile::MyGames}, more, consoles, true);
                CHECK(back.place == place && back.place >= back.first && back.place < back.first + 8);
            }
}

TEST(all_of_them) {
    HomeRow row;
    row.show({HomeTile::Continue, HomeTile::MyGames, HomeTile::Favourites, HomeTile::Collections}, {0, 0}, 3, true);
    CHECK(row.size() == 4 && row.at(3) == HomeTile::Collections && row.place_of(HomeTile::Collections) == 3 && !row.has(4));
}

TEST_MAIN
