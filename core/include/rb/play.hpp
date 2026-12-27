// How the PSP starts a game in place of this app. Which program and which arguments is decided in core/source/play.hpp.
#pragma once
#include <cstdint>
#include <string>

namespace rb {

// The log has these numbers.
enum class StartKind { Disc = 1, DiscUpdate = 2, PsOne = 3, Homebrew = 4, StoreGame = 5, StoreUpdate = 6, GbAdhoc = 7, RetroArch = 8, PicoDrive = 9,
                       Self = 10 };  // this app again, after an update

struct GameFile {
    std::string path;
    uint64_t bytes = 0;
    std::string name = {};  // to show, when the player has to choose
};

// Which reader of discs ARK starts, and what kind of disc it says there is.
inline constexpr int noDriver = 0, infernoDriver = 3, gameDisc = 0x10;

struct GameStart {
    StartKind kind = StartKind::Disc;
    int apitype = 0;
    std::string file = {};       // the program, or the disc
    std::string key = {};
    std::string arguments = {};  // with a zero between two of them. The one after the last is c_str's, and counts too
    int driver = noDriver;
    std::string disc = {};       // for ARK, empty without one
    int discType = 0;            // 0: isn't told
    std::string game = {};       // its name, only for the screen
    GameFile from = {};          // the game's own file. It has to be the same right before the start
    std::string program = {};    // Program::id, when the player or a setting has chosen one. Only for the app's own notes
};

}  // namespace rb
