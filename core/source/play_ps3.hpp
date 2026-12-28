// How a game on a PS3 is started. Discs and installed games by webMAN MOD, which goes on running while the app ends; games of older
// consoles by one of the installed emulators. All of it looks at the drive or asks webMAN, so it is for jobs.
//
// Read from the sources of webMAN MOD (include/www/www_client.h, include/cmd/pad_combo_play.h) and of RetroArch. Not tried on a PS3 yet.
#pragma once
#ifndef RB_PSP
#include "emulators.hpp"
#include "rb/batch.hpp"
#include "rb/files.hpp"
#include "rb/http.hpp"
#include "rb/places.hpp"
#include "rb/play.hpp"
#include "rb/play_ps3.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Whether the app can start games of this console at all.
bool can_start(std::string_view slug);

struct GameFiles {
    std::vector<GameFile> files = {};  // of an installed game: its folder in /dev_hdd0/game
    std::string problem = {};          // for the player, when there are none
};
// other: when the game was found only by its own id.
GameFiles find_game_files(Files&, const Rom&, const Placement&, const std::optional<OtherName>& other);

// The emulators for it. set: the id of the player's setting, if any.
Programs find_programs(Files&, const std::vector<Emulator>&, const Rom&, const GameFile&, std::string_view set);

struct HowToStart {
    Ps3Start start = {};
    std::string webman = {};   // what webMAN is asked for before the app ends, or empty
    std::string hint = {};     // what the player has to do after that, or empty
    std::string problem = {};  // for the player: it can't be started
};
// program: null for a game that needs none.
HowToStart how_to_start(Files&, const Rom&, const GameFile&, const Program* program);

// webMAN reads this file whenever something connects to it, and waits up to 30 seconds for a program to end before it does what is in it.
inline constexpr char webmanRequest[] = "/dev_hdd0/tmp/wm_request";
// Gives webMAN the request. The answer is the reason for the player, or empty when webMAN has taken it: then the app has to end now.
std::string ask_webman(Files&, Http&, const std::function<uint64_t()>& seconds, const std::string& request);

}  // namespace rb
#endif
