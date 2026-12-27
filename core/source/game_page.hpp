// The rows of a game's own page.
#pragma once
#include "library.hpp"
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
// The page on a PSP. queued: its unfinished download, or null. offered: false when the server doesn't have it, so that nothing can be
// downloaded. plays: the app can start it, or its zip when it isn't here.
// deleting: the queue is about to delete it. Each row gets one in gameRows.
void game_page(const Game&, const Placement&, const Item* queued, const Progress&, uint64_t bytesPerSecond, bool offered, bool plays,
               bool deleting, std::vector<Row>& rows, std::vector<GameRow>& gameRows);
#endif

}  // namespace rb
