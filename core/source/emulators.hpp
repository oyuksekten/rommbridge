// The emulators of a PS3: which consoles they play, where they are installed and which BIOS files they look for. All of that is in a
// list, see emulators.cpp. The player can add to it with a file of the same form, emulators.txt in the app's data folder.
#pragma once
#ifndef RB_PSP
#include "rb/files.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace rb {

struct Emulator {
    std::string name = {};  // to show, such as "RetroArch: Gambatte"
    std::string id = {};    // for the setting
    // Its folders in /dev_hdd0/game, the best first. One that ends with * stands for all that start so.
    std::vector<std::string> folders = {};
    std::string core = {};  // when it is one of RetroArch's: its file is in the folder cores
    std::vector<std::string> consoles = {}, endings = {};  // as RomM's slugs; in small letters
    // Paths in its folder for them. Without the ones in needs, no game starts. The others make games better, or only some need them.
    std::vector<std::string> needs = {}, bios = {};
    std::string biosFolder = {};  // empty: of RetroArch
    bool opensGames = false;      // it can be given a game to start with; else the player chooses the game there
};
// Skips what it doesn't understand. problems: how many of the parts with a name in [ ] were skipped.
std::vector<Emulator> read_emulators(std::string_view text, int* problems = nullptr);
// The app's own list, with the player's: there, an emulator with the same id takes the place of the app's.
struct Emulators {
    std::vector<Emulator> all = {};
    std::string problem = {};  // for the player, about their file
};
Emulators load_emulators(Files&);
// The app's own list alone.
const std::vector<Emulator>& own_emulators();

// One that is installed.
struct Program {
    std::string id = {}, name = {};
    std::string file = {};    // that is started
    std::string system = {};  // its folder for BIOS files, or empty
    std::vector<std::string> endings = {}, needs = {}, bios = {};
    bool opensGames = false;
    bool risky = false;  // only on a PSP
};
struct Programs {
    std::vector<Program> programs = {};  // that take the file
    std::vector<Program> others = {};    // for the same console, but not for this file
    std::string gone = {};               // the name of the program that was set, when that is neither here nor above
    std::string problem = {};            // for the player, when none takes it
};
// The installed ones for this console, in the order of the list. Looks at the drive, so only for jobs.
std::vector<Program> installed_for(Files&, const std::vector<Emulator>&, std::string_view slug);

// Whether games of this console need another program.
bool needs_program(std::string_view slug);
bool is_program_id(std::string_view id);
// Empty for an id that isn't in the list.
std::string program_name(const std::vector<Emulator>&, std::string_view id);

// A BIOS file that installed emulators look for.
struct WantedBios {
    std::string path = {};  // where it goes
    std::string name = {};  // its last part
    bool needed = false;    // one of them starts nothing without it
    bool here = false;
};
std::vector<WantedBios> bios_for(Files&, const std::vector<Program>&);
// Saves one that isn't there yet, whole or not at all. Another file is never replaced.
bool save_bios(Files&, const std::string& path, const std::string& data);

}  // namespace rb
#endif
