// What the app says to the player: numbers, reasons and the rows of a list. None of it keeps anything.
#pragma once
#include "job_time.hpp"
#include "rb/app.hpp"
#include "rb/batch.hpp"
#include "rb/queue.hpp"
#include "rb/romm.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// "4.7 GB". A GB is 1024 MB, as in the PS3's own menu.
std::string size_text(uint64_t bytes);

// For texts with decimals, in place of printf's: on the PSP all threads share the memory that printf and strtod use for a double,
// and the main thread can come in between.
// value * times / 2^shift, rounded as printf does. times: at most 100, shift: at most 40.
uint64_t rounded(uint64_t value, uint64_t times, size_t shift);
// 1234 with 2 places is "12.34".
std::string decimals(uint64_t number, size_t places);

std::string number_text(size_t number);   // "1,241"
std::string games_text(size_t count);     // "1 game", "1,241 games"
std::string consoles_text(size_t count);  // "1 console"
// "12 games, 38 GB, 120 GB free", without the parts that aren't there.
std::string selection_text(size_t count, uint64_t bytes, std::optional<uint64_t> freeBytes);

std::string sort_text(Sort);  // "Name A-Z"

// The address without a default port, which browsers don't show.
std::string shown_address(std::string_view url);
// The same without its "https://", to name a server.
std::string shown_server(std::string_view origin);

inline constexpr char outOfMemory[] = "The " RB_DEVICE " ran out of memory. Try again.";
inline constexpr char noConsolesYet[] = "Your consoles aren't loaded yet. Open Home first.";  // on a PSP
std::string certificate_text(std::string_view origin);
// What to tell the player when the server at `origin` didn't give what was asked. Not for Ok, SignedOut and TooOld.
std::string problem_text(Api, std::string_view origin);
// The same for a server that the player has just typed, after Romm::version. noName: Romm::name_missing. version: what it has.
std::string new_server_problem(Api, bool noName, std::string_view origin, const std::string& version);

int percent(uint64_t done, uint64_t total);  // 0 to 100
// "2.9 GB", or "1.1 of 2.9 GB" when a part is there or on its way. Empty when the total isn't known.
std::string progress_size(const Item&);

bool unfinished(const Item&);
size_t to_go(const std::vector<Item>&);  // those that are waiting or on their way, so without the paused ones
// The game's name, with "(licence)" for a download of only that: it can stand beside the game itself.
std::string item_name(const Item&);
// "less than a minute", "about 14 min" or "about 1 h 5 min".
std::string duration_text(uint64_t seconds);
#ifndef RB_PSP
// "About 18 min: 16 to download, 2 to check". The parts always make the whole.
std::string expected_text(const JobSeconds&);
#endif
// "10 ready, 2 need attention" when all is finished.
std::string queue_text(const std::vector<Item>&);
// bytesPerSecond: of the download or the check, 0 when it isn't known. stalled: no byte has come for a while.
Row item_row(const Item&, uint64_t bytesPerSecond, bool stalled = false);
#ifndef RB_PSP
// The same on the PS3, with the time: a game on its way has two bars, for all of it and for its step.
Row timed_row(const Item&, WholeJob&, const Speeds&, uint64_t bytesPerSecond, bool stalled);
#endif
// The same in two or three words, such as "Downloading, 45%". For an item that isn't finished.
std::string item_state(const Item&);
// The files of an unfinished item that has several: at most 4 lines, around the file that is on its way.
std::vector<FileLine> file_lines(const Item&);

// The part of the summary below its choices. queued: names of games that were left out because they are in the queue.
std::vector<Row> summary_rows(const BatchPlan&, const std::vector<std::string>& queued);

}  // namespace rb
