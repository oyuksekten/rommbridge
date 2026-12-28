// What was played on this PSP: which games were started, in which order, how often and when. The app is closed while a game runs, so
// nobody knows for how long. The PSP's clock can be wrong or set back, so the order is that of the starts, and never that of the times.
//
// All but the file's reading and writing needs App's lock.
#pragma once
#ifdef RB_PSP
#include "kept_file.hpp"
#include "rb/files.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

struct Played {
    std::string game;          // see game_key
    uint32_t turn = 0;         // the largest one was started last
    uint32_t times = 0;        // how often
    uint64_t when = 0;         // the last time, in seconds as the PSP's clock had it. Only to be shown
    std::string file = {};     // that was started, such as one of several discs
    std::string program = {};  // the id of the program that started it, see Program::id. Empty when it needs none
    bool operator==(const Played&) const = default;
};
// What a game is known by in the files that the app keeps: the server's mark, see server_mark, and the game's id there. So the same id of
// another server is another game.
std::string game_key(const std::string& server, int rom);

class PlayedGames {
public:
    static constexpr size_t most = 500;  // those that were started longest ago go

    // Whether it is known what the file says. Until then nothing is written, so that nothing in it gets lost.
    bool known() const { return known_; }
    // What was started before that stays, as the newest.
    void take(std::string_view content);
    // `turn` and `times` come from what is known already.
    void started(Played);
    const Played* of(std::string_view game) const;
    uint32_t turn_of(std::string_view game) const;  // 0: never
    std::map<int, uint32_t> turns(const std::string& server) const;  // the same for all games of one server, by their ids there
    // By the file that was started, as name_key gives it.
    std::map<std::string, uint32_t> turns_of_files() const;
    // What is known of `from` is about `to` from now on: they are the same game.
    void join(std::string_view from, const std::string& to);
    const std::vector<Played>& games() const { return games_; }  // the last one first

    // What is to be written when something has changed, and the version that this is. written: that one is in the file now.
    bool changed() const { return unsaved_.any(); }
    std::optional<std::string> to_write() const;
    uint32_t version() const { return unsaved_.now(); }
    void written(uint32_t version) { unsaved_.written(version); }

private:
    std::vector<Played> games_;
    bool known_ = false;
    Unsaved unsaved_;
};
// For jobs. Nothing when the file can't be read now.
std::optional<std::string> read_played(Files&);
bool write_played(Files&, std::string content);

}  // namespace rb
#endif
