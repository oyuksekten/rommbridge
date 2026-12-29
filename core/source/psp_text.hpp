// What the PSP's pages say. Its screen is small, so these are shorter than those of app_text.hpp. None of it keeps anything.
#pragma once
#ifdef RB_PSP
#include "rb/app.hpp"
#include "rb/batch.hpp"
#include "rb/queue.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

inline constexpr uint64_t usualSpeed = 512 << 10;  // bytes per second, until the queue has measured another one

// "less than a minute", "about 26 min" or "about 1 h 5 min".
std::string about_time(uint64_t bytes, uint64_t bytesPerSecond);
// "ISO / CAT_PSP", without the drive.
std::string folder_text(std::string_view path);
// The first sentence, without its full stop.
std::string first_sentence(std::string_view text);

// "Kid (Super Nintendo)" for a retro game, else only the name.
std::string name_with_console(const Item&);

// How the queue is doing, for the texts about its items.
struct Progress {
    uint64_t speed = 0;  // of the item that is on its way, 0 when it isn't known
    bool stalled = false, held = false;  // held: see App::hold
};
// "45%, 14 min left", "Next", or the reason for which it waits or needs attention. next: it is the first that waits.
std::string state_text(const Item&, bool next, const Progress&);
// The same in a word, for the library.
std::string short_state(const Item&);
// A row for each: the name, the size and state_text as the note.
std::vector<Row> download_rows(const std::vector<Item>&, const Progress&);
// "0.54 MB/s, about 1 h 5 min left" while one is on its way, else such as "3 left, 1 needs attention".
std::string downloads_text(const std::vector<Item>&, const Progress&);

// The page before several games go to the queue. Its first row is the button, unless nothing can start.
// Of the chosen games, by their names: the server's answer about these can't be used, and it no longer has those.
// consoles: how many more there are for consoles that this PSP can't use.
// more: see not_selected_text.
std::string left_out_text(const std::vector<std::string>& unread, const std::vector<std::string>& gone, const std::string& more = "");
// When a whole collection was selected: how many of its games weren't.
std::string not_selected_text(size_t consoles, size_t unread);
std::vector<Row> left_out_rows(const std::vector<std::string>& unread, const std::vector<std::string>& gone);
std::vector<Row> summary_rows_psp(const BatchPlan&, const std::vector<std::string>& queued, uint64_t bytesPerSecond);

// As many of the names as fit the space, and how many there are besides.
std::string names_text(const std::vector<std::string>& names, size_t longest);

}  // namespace rb
#endif
