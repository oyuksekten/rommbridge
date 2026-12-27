// The rows of a game's own page.
#pragma once
#include "library.hpp"
#include "page.hpp"
#include "psp_text.hpp"
#include "rb/app.hpp"
#include "rb/places.hpp"
#include "rb/queue.hpp"

#include <vector>

namespace rb {

// A row of a game's own page. file: its id, for the rows of files.
struct GameRow {
    enum Kind { Play, Queued, Licence, Download, Delete, Fact, File, Choice } kind;  // Choice: a file that can be left out
    int file = 0;
};

#ifdef RB_PSP
// The page on a PSP: first what can be done, one Button and up to three Tiles, then the facts and the files. queued: its unfinished download, or null. offered: false when the server doesn't have it, so that nothing can be
// downloaded. plays: the app can start it, or its zip when it isn't here.
// deleting: the queue is about to delete it. Each row gets one in gameRows.
void game_page(const Game&, const Placement&, const Item* queued, const Progress&, uint64_t bytesPerSecond, bool offered, bool plays,
               bool deleting, std::vector<Row>& rows, std::vector<GameRow>& gameRows);

// Where the cursor goes when the page's rows change, from its row before. It stays on what it was on. When that is gone, or the player
// hasn't moved it yet, it goes to the first row. other: X does something else there than it did before.
struct KeptCursor {
    size_t row = 0;
    bool other = false;
};
KeptCursor keep_cursor(const std::vector<GameRow>& before, size_t cursor, bool moved, const std::vector<GameRow>& now);

// The arrows, Previous and Next. Up and Down go from line to line, and all tiles are one line, which is entered at its first tile: the
// one that deletes isn't that when there is another.
void move_on_game_page(Page&, Key);

// The rows that fit on the screen together with the message, for this place of the cursor. The facts after the last row that can have
// the cursor come along with that row. Tiles are never torn apart.
struct RowRange {
    size_t first = 0, count = 0;
};
RowRange shown_on_game_page(const std::vector<Row>&, size_t cursor, std::string_view message);
#endif

}  // namespace rb
