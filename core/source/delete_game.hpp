// What of a game of the server is on the memory stick and may be deleted when the player says so. Only what is certainly that game: its
// name says so, and its size is that of RomM's file; or this app has put it there. A copy that has only the disc id and the size of RomM's
// can be the player's own version, so it isn't certain. Saves, states, updates and other add-ons are never among it. When one part of the game isn't certain, all of it stays, and the player is told why.
#pragma once
#ifdef RB_PSP
#include "rb/queue.hpp"
#include "rb/room.hpp"

#include <functional>
#include <string>
#include <vector>

namespace rb {

struct Removal {
    GameToDelete game = {};
    uint64_t bytes = 0;     // that it frees
    Stays stays = Stays::No;
    std::string path = {};  // of what the reason is about: a file, or an EBOOT's folder
};
struct RemovalLook {
    const Folders& folders;
    const Stick* stick;       // scanned; only for a game of a PSP or PS1
    bool whole;               // whether the scan saw all of it
    std::function<bool(const PlacedFile&)> placed;  // whether this app has put it there
    const std::vector<Item>& downloads;
    const std::vector<Deletion>& ticked;  // to make room
};
// Looks at each file on the drive again. For jobs.
Removal plan_removal(Files&, const Rom&, const std::string& origin, const RemovalLook&);

// For a game's page: "It stays, because ...". drive: of the games.
std::string stays_text(Stays, std::string_view path, std::string_view drive);
// The same in a few words, for a list.
std::string stays_note(Stays);

}  // namespace rb
#endif
