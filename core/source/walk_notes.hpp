// What "Download all" for the covers or for the game lists has to know after a restart, one small file for each server and each of
// the two. The file's name has a hash of the server's address, and nothing in it says which server it is.
#pragma once
#include "rb/files.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace rb {

struct WalkNotes {
    int percent = 0;                // the most that the player has seen since it was started: the bar never goes back
    uint32_t perHour = 0;           // how many came in an hour, the last time that it was measured. 0: never
    std::map<int, size_t> without;  // by console: how many games were found that have no cover
    std::optional<std::set<int>> chosen = {};  // the consoles that the player has ticked. Without a value all, also new ones

    bool chose(int console) const { return !chosen || chosen->contains(console); }
    bool operator==(const WalkNotes&) const = default;
};

// what: such as "covers".
std::string notes_path(std::string_view folder, std::string_view what, const std::string& origin);
std::string notes_text(const WalkNotes&);
// What can't be understood is as if it weren't there.
WalkNotes notes_from(std::string_view text);
// False when the file can't be read now. Without a file nothing is known, and that is no failure.
bool load_notes(Files&, const std::string& path, WalkNotes&);

}  // namespace rb
