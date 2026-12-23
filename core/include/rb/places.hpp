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
};
struct Placement {
    std::vector<std::pair<RomFile, Place>> files;  // in the order to finish them: .cue files last
    std::vector<std::pair<RomFile, std::string>> refused;  // with the reason, to show the player
    std::string whenReady;  // what the player does next; empty when files is
};
struct Folders {
    std::map<std::string, std::string> retro;  // slug -> folder chosen in Settings
};

// Two of the reasons in refused. Every other one says more about the game.
inline constexpr char badType[] = "This file type can't be downloaded";
inline constexpr char extraFile[] = "Only the game itself can be downloaded, not extras";
// A PS1 game in a format that only emulators read.
inline constexpr char ps1Chd[] = "The PS3 can't play CHD files. This game needs to be .bin and .cue.";

// why is the reason to show when the answer is false.
bool supported(std::string_view slug, std::string& why);
Placement place(const Rom&, const Folders&);

}  // namespace rb
