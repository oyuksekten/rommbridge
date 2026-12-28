// Finds what OwnGames has: from the last scan of the memory stick, which knows all of ISO and PSP/GAME, and from the folders of the
// consoles that need an emulator. In small steps, because the player can want the Jobs thread for something else. A file is only read when
// it is new, so mostly nothing is.
#pragma once
#ifdef RB_PSP
#include "own_games.hpp"
#include "rb/updates.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace rb {

class OwnFinder {
public:
    explicit OwnFinder(Files& files) : files_(&files) {}

    bool running() const { return stage_ != Stage::None; }
    // stick: after a scan. whole: that saw all. consoles: each one that needs an emulator, with its folder on the stick.
    // app: the app's own folder and the one of its older version, which can have any name. Empty when they aren't known.
    void begin(const Stick&, bool whole, std::vector<OwnGames::Console> consoles, const UpdatePlace& app = {});
    void stop() { *this = OwnFinder(*files_); }

    // What a step has found out, for OwnGames.
    struct Change {
        std::vector<std::string> gone = {};               // for OwnGames::drop
        std::vector<std::pair<OwnGame, int>> fresh = {};  // for OwnGames::put
    };
    // The two are as they are now: between two steps they can change, but for the games that learn is told of.
    Change step(const OwnGames&, const MyGames&, const Folders&);
    void learn(const Game& game, const Folders& folders) {
        if (running()) romms_.add(game, folders);
    }

private:
    enum class Stage { None, Folders, Sizes, Compare, Romms, Read };
    struct Candidate {
        OwnGame::Kind kind;
        std::string path;
        uint64_t bytes;  // of an Eboot that the scan doesn't know: 0 until Sizes
        std::string slug = {}, id = {};
    };
    void list(const OwnGames::Console&);
    void cut();  // to as many as are looked at
    Change compare(const OwnGames&);
    std::optional<OwnGame> read(const Candidate&);

    Files* files_;
    Stage stage_ = Stage::None;
    bool whole_ = true;
    size_t at_ = 0;  // in what the stage goes through
    int lastRomm_ = 0;  // the game of MyGames that Romms has added last
    std::vector<OwnGames::Console> consoles_ = {};
    std::vector<Candidate> found_ = {};  // then only the new ones
    RommFiles romms_ = {};
};

}  // namespace rb
#endif
