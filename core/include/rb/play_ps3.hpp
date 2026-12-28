// How a PS3 starts a game in place of this app. What is started is decided in core/source/play_ps3.hpp.
#pragma once
#ifndef RB_PSP
#include <string>

namespace rb {

struct Ps3Start {
    std::string program = {};   // started as the app's last step. Empty: webMAN starts the game once the app has ended
    std::string argument = {};  // its only one, the game's file
    std::string game = {};      // its name, only for the screen
};

}  // namespace rb
#endif
