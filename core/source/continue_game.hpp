// "Continue" on Home: what was started last and is still here. It comes only from what the app keeps, so it is there without Wi-Fi and
// before anybody has looked at the memory stick. Whether the file is really there is looked up once the player wants it.
//
// The order is that of the starts, see played.hpp: the PSP's clock can be wrong. All of it needs App's lock.
#pragma once
#ifdef RB_PSP
#include "my_games.hpp"
#include "own_games.hpp"
#include "played.hpp"
#include "rb/play.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace rb {

struct Started {
    int id;         // in My games: of RomM, or below 0 of one that isn't RomM's
    uint32_t turn;  // see Played
    bool operator==(const Started&) const = default;
};
// The last one first, each game once. More than these don't matter: another look finds the next ones.
inline constexpr size_t mostStarted = 50;
std::vector<Started> started_games(const PlayedGames&, const MyGames&, const OwnGames&);

// Null when it isn't known any more.
const Played* played_at(const PlayedGames&, uint32_t turn);

// The one that was started the last time, also when it is in another folder or unpacked since. Null: the player says which.
// onlyOne: the game never had another one.
const GameFile* same_file(bool onlyOne, const std::vector<GameFile>&, const std::string& last);

// What Home says when this game can't be started. problem: what its page would say, such as "This game isn't on the memory stick any
// more." On Home there is another game by then, so it needs the name.
std::string with_name(const std::string& problem, const std::string& name);

}  // namespace rb
#endif
