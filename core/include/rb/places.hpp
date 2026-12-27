#pragma once
#include "rb/romm.hpp"

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rb {

// How a finished download is checked. RomHash: against the file's sha1, else md5.
enum class Check { Package, RomHash, SizeOnly };
// name is safe to use as a file name directly in folder.
struct Place {
    std::string folder, name;
    Check check;
    // For a zip that is unpacked after its download: the folder of the game in it. The game gets the zip's name with another
    // ending. Empty for every other file.
    std::string gameFolder = {};
};
struct Placement {
    std::vector<std::pair<RomFile, Place>> files;  // in the order to finish them: licences first, .cue files last
    std::vector<std::pair<RomFile, std::string>> refused;  // with the reason, to show the player
    std::string whenReady;  // what the player does next; empty when files is. Of the packages when there are some
};
#ifndef RB_PSP
// The program that plays this console's games from where they are put. Empty when the PS3 does it itself, and for one that isn't known.
std::string_view played_with(std::string_view slug);
#endif
// One for both consoles. The PS3 uses only retro.
struct Folders {
    std::map<std::string, std::string> retro;  // slug -> folder chosen in Settings
    // Of a PSP: the drive of the games, "ms0:" or "ef0:", and the folders of disc images, of PS1 games and of PSP EBOOTs.
    // Empty: games_drive(), <drive>/ISO and <drive>/PSP/GAME.
    std::string drive = {}, discs = {}, psOne = {}, pspEboots = {};
};
#if defined(RB_PSP) && !defined(__psp__)
// Only for the tests: places the consoles that wait for proof on a PSP too. A PSP build doesn't have it.
inline bool unprovenForTest = false;
#endif
inline bool is_unpacked(const Place& place) { return !place.gameFolder.empty(); }
// Whether both can end up with the same file. Of what is in a zip only the ending isn't known before. Needs no memory.
bool same_file(const Place&, const Place&);

// Two of the reasons in refused. Every other one says more about the game.
inline constexpr char badType[] = "This file type can't be downloaded";
inline constexpr char extraFile[] = "Only the game itself can be downloaded, not extras";
// A PS1 game in a format that only emulators read.
#ifdef RB_PSP
inline constexpr char ps1Chd[] = "PS1 games need to be EBOOT.PBP on a PSP. Converting comes later.";
#else
inline constexpr char ps1Chd[] = "The PS3 can't play CHD files. This game needs to be .bin and .cue.";
#endif

// A PS3 package from the store only starts with its licence, <content ID>.rap, in this folder. What such a file holds is a
// key: never show, log or record it. One that is already there is never replaced.
inline constexpr char licenceFolder[] = "/dev_hdd0/exdata";
bool is_licence(const Place&);
// False for an empty placement.
bool only_licences(const Placement&);

// why is the reason to show when the answer is false.
bool supported(std::string_view slug, std::string& why);
Placement place(const Rom&, const Folders&);

// The name with the letters of its ending made small. The rest of a name counts as it is.
std::string with_small_ending(const std::string& name);
// Every path that the game in this zip can get, with a small ending.
std::vector<std::string> game_paths(std::string_view slug, const Place& zip);
struct Unpacked {
    size_t entry;      // index in names
    std::string name;  // safe to use as a file name
};
// Which files of the zip are the game: one, or a .cue, which comes last, with its tracks. names: all in the zip. Returns the
// reason to show when there is no such choice.
std::string choose_games(std::string_view slug, const Place& zip, const std::vector<std::string>& names, std::vector<Unpacked>&);

// The emulator ps3gba has its games in one folder, and looks for their covers in the other.
inline constexpr std::string_view ps3gbaGames = "/dev_hdd0/ps3gba/roms", ps3gbaCovers = "/dev_hdd0/ps3gba/covers";
// The names that it looks for, for the game with this file name. A new cover gets the first one. Empty for other files.
std::vector<std::string> ps3gba_covers(const std::string& game);

}  // namespace rb
