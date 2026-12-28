// Which of a game's files on a PSP can be started, by which program and with which arguments. The facts are from ARK's own menu
// (iso.cpp, eboot.cpp), and from RetroArch's and GBAdhoc's own way of starting. All of it looks at the drive, so it is for jobs.
#pragma once
#ifdef RB_PSP
#include "core_info.hpp"
#include "rb/files.hpp"
#include "rb/places.hpp"
#include "rb/play.hpp"
#include "rb/room.hpp"

#include <expected>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Whether games of this console need another program: a retro console whose games are placed.
bool needs_program(std::string_view slug);
// For a console that needs one, when RomM's own name isn't known. Else empty.
std::string_view console_name(std::string_view slug);
// Whether the app can start games of this console at all. Of those that need a program also a zip.
bool can_start(std::string_view slug);
// For the game's page, such as "Play opens it in GBAdhoc or RetroArch." Empty for a game that needs no other program.
std::string play_text(std::string_view slug, bool zip);

struct GameFiles {
    std::vector<GameFile> files = {};
    std::string problem = {};  // for the player, when there are none
};
// found: where the scan has seen the game, or null.
GameFiles find_game_files(Files&, const Rom&, const Placement&, const Installed* found);

// The same for a game that isn't RomM's, whose file is known.
GameFiles find_own_file(Files&, const std::string& path);
// The consoles that need another program, as RomM's slugs.
std::vector<std::string> retro_slugs();

// One that is on the memory stick.
struct Program {
    std::string id = {};    // for the setting: "gbadhoc", or "core gpsp" for one of RetroArch's
    std::string name = {};  // to show, such as "RetroArch: gpSP"
    StartKind kind = StartKind::RetroArch;
    std::string file = {};  // that is started
    std::string own = {};   // its first argument
    bool risky = false;     // it can turn the PSP off, so it is never started unless the player has chosen it
};
struct Programs {
    std::vector<Program> programs = {};  // that take the file. Those that are known to work first, then by name
    std::vector<Program> others = {};    // for the same console, but not for this file
    std::string gone = {};               // the name of the program that was set, when that is neither here nor above
    std::string problem = {};            // for the player, when none takes it
};
// Looks in PSP/GAME and its CAT_ folders on both drives. Only for a game that needs a program. set: the id of the setting, if any.
Programs find_programs(Files&, CoreInfos&, const Rom&, const GameFile&, std::string_view set = {});
// Those for any game of these consoles, by console.
std::map<std::string, std::vector<Program>> programs_of(Files&, CoreInfos&, const std::vector<std::string>& slugs);
// For an id whose program isn't there: "RetroArch: gpSP" while the core's info file still is, else "RetroArch: gpsp".
std::string program_name(Files&, CoreInfos&, std::string_view id);
bool is_program_id(std::string_view id);

// Or the reason for the player. program: null for a PSP's own game. It isn't told that the drive is out: ask that before and after.
std::expected<GameStart, std::string> how_to_start(Files&, const Rom&, const GameFile&, const Program* program);

// Whether the file is as it was. Else the reason for the player.
std::string changed_text(Files&, const GameFile&);

}  // namespace rb
#endif
