// Which of a game's files on a PSP can be started, by which program and with which arguments. The facts are from ARK's own menu
// (iso.cpp, eboot.cpp), and from RetroArch's and GBAdhoc's own way of starting. All of it looks at the drive, so it is for jobs.
#pragma once
#ifdef RB_PSP
#include "rb/files.hpp"
#include "rb/places.hpp"
#include "rb/play.hpp"
#include "rb/room.hpp"

#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Whether the app can start games of this console at all.
bool can_start(std::string_view slug);
// Whether the program for this console also takes a zip with the game in it.
bool starts_zips(std::string_view slug);
// For the game's page, such as "Play opens it in GBAdhoc." Empty for a game that needs no other program.
std::string play_text(std::string_view slug);

struct GameFiles {
    std::vector<GameFile> files = {};
    std::string problem = {};  // for the player, when there are none
};
// found: where the scan has seen the game, or null.
GameFiles find_game_files(Files&, const Rom&, const Placement&, const Installed* found);

// Or the reason for the player. It isn't told that the drive is out: ask that before and after.
std::expected<GameStart, std::string> how_to_start(Files&, const Rom&, const GameFile&);

// Whether the file is as it was. Else the reason for the player.
std::string changed_text(Files&, const GameFile&);

}  // namespace rb
#endif
