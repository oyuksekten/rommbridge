// What the queue uses to delete the games that the player ticked. Only for the PSP.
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
// Whether a folder with this name, directly in ISO or PSP/GAME, can hold games of this kind.
bool can_hold_games(OnStick kind, std::string_view folder);
// Looks for the game at this path as the scan does, and reads its id again. Nothing when the scan wouldn't list it. whole:
// false when something couldn't be read.
std::optional<Installed> find_game(Files&, const std::string& path, bool& whole);

// Same: it is still the ticked game, or the rest of one whose deletion was started. Other: it is gone or something else, so
// never delete it. Unread: it isn't known now.
enum class Look { Same, Other, Unread };
// files: of the Same game, what is to be deleted, in this order. The folder of an Eboot comes after them.
Look look_again(Files&, const Deletion&, std::vector<std::string>& files);
// Whether these files still have the one that makes it a game.
bool still_whole(const Deletion&, const std::vector<std::string>& files);

// Whether the place's file, or one that it is made from, is this game or in its folder. Needs no memory.
bool touches(const Place&, std::string_view gamePath);
inline bool of_psp(std::string_view platformSlug) { return platformSlug == "psp" || platformSlug == "psx"; }
// Whether the download has a file there, or is of the same game, or can be.
bool in_download(const Item&, std::string_view gamePath, const GameKey&);

inline std::string_view drive_of(std::string_view path) { return path.substr(0, path.find(':') + 1); }

}  // namespace rb
