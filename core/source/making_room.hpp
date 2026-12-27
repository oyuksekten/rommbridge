// What the queue uses to delete the games that the player ticked. room_ps3.cpp has the PS3's rules.
#pragma once
#include "rb/queue.hpp"
#include "rb/room.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Whether the scan could list a game at this path, by the names alone.
bool may_be_deleted(OnStick kind, std::string_view path);
// Only for the PSP. Whether a folder with this name, directly in ISO or PSP/GAME, can hold games of this kind.
bool can_hold_games(OnStick kind, std::string_view folder);
// Looks for the game at this path as the scan does, and reads its id again. Nothing when the scan wouldn't list it. whole:
// false when something couldn't be read.
std::optional<Installed> find_game(Files&, const std::string& path, bool& whole);
bool same_as_ticked(const Installed&, const Deletion& ticked);
// Whether it may go at all. served: the server has it.
bool may_go(const Installed&, bool served);

#ifdef RB_PSP
// Whether the game on the stick has this name of the server's, or is an EBOOT in the folder of its id.
bool has_name(const Installed&, const std::string& stem);
#endif

// Same: it is still the ticked game, or the rest of one whose deletion was started. Other: it is gone or something else, so
// never delete it. Unread: it isn't known now.
enum class Look { Same, Other, Unread };
// files: of the Same game, what is to be deleted, in this order. The folder of an Eboot comes after them.
Look look_again(Files&, const Deletion&, std::vector<std::string>& files);
// Whether these files still have the one that makes it a game.
bool still_whole(const Deletion&, const std::vector<std::string>& files);

#ifndef RB_PSP
// For queue.tsv, which grows before a download looks at the free space. The page for making room adds it to what is needed. A
// file or a tick takes at most about 1 KB in there, mostly far less, so this is enough for a thousand of them.
inline constexpr uint64_t ownFileBytes = 1 << 20;
#endif

// Whether the place's file, or one that it is made from, is this game or in its folder. Needs no memory.
bool touches(const Place&, std::string_view gamePath);
inline bool of_psp(std::string_view platformSlug) { return platformSlug == "psp" || platformSlug == "psx"; }
// Whether queue.tsv keeps the names by which in_download knows a game of this console.
inline bool known_by_names([[maybe_unused]] const Item& item) {
#ifdef RB_PSP
    return of_psp(item.rom.platformSlug);
#else
    return !item.rom.fsName.empty();
#endif
}
// Whether the download has a file there or is of the same game. Also when it isn't known which game it is, for all of its console:
// then the names are missing in queue.tsv.
bool in_download(const Item&, std::string_view gamePath, const GameKey&);

// "ms0:" or "/dev_hdd0".
inline std::string_view drive_of(std::string_view path) {
#ifdef RB_PSP
    return path.substr(0, path.find(':') + 1);
#else
    return path.substr(0, path.find('/', 1));
#endif
}

}  // namespace rb
