// Follows what is changed in a console's games on the server, page by page, so that a copy of them ends up with all of it.
//
// The server gives the games that were changed after some time, the last changed one last, and those with one time by their ids. While
// it is read that list moves: a game that is changed once more goes from its place to the end, and all behind it come one place
// forward. So a place in it says nothing, and what counts is the last game that was read:
//   - A changed game gets the server's time of now. So once a time is over, no game comes to it any more, they only leave. Whatever is
//     in front of the last game that was read, by time and id, was there before and was read too.
//   - A page has no gaps. So when it begins with that game, or with one in front of it, nothing between the two was missed.
// That is why each page begins with the last game of the one before. When there is another one behind it in that place, games in front of
// it have moved to the end or were deleted. One question for all ids says where it is now, and the reading goes on from there. When it
// has changed itself, or is gone, the reading starts over with the time that the server is asked with. So it doesn't matter how many
// games have the same time, and after each page all up to its last game are surely in the copy: that is what since() says.
//
// A game that can't be read, also not alone, has no time here, only an id. It can change and be in the same place again, with others that
// have changed behind it. So the last game before such ones is looked at once more, with its time, and the page behind them has to begin
// with the game that was behind them when they were passed. When the time of that one was over at the start, nothing in front of it has
// changed since. When it wasn't, since() stays in front of them, and they are looked at again the next time.
//
// Only a time that isn't over is different, because the server's times have whole seconds, and it writes them a moment later. A time is
// over when it was the newest one an earlier time that this was read, or when it is a second before what is the newest one at the
// start. since() never goes beyond that, so what is read behind it is read once more the next time.
//
// It comes to an end: each page either has games that weren't read, or it is the end, or something was changed on the server just now.
#pragma once
#include "rb/romm.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Without lock and drive.
class Changes {
public:
    static constexpr int perPage = 25;

    // since: what since() gave, or a time as Romm::newest_change gives it. Empty: all games are read. rested: some seconds have gone by
    // since the server gave that.
    explicit Changes(std::string_view since, bool rested = true);

    // Asks for the next page. roms: its games; some of them can have been given before. unread: those that are there and can't be read,
    // also not alone. Both can be empty although it isn't done. After anything but Ok nothing has changed, and it can be called again.
    Api next(Romm&, int platform, std::vector<Rom>& roms, std::vector<int>& unread);
    // All that the server had with the last page was given.
    bool done() const { return done_; }
    // How many there are behind what was read, as of the last page. -1: not known yet.
    int left() const { return left_; }
    // The last step only found out that the place was another one. There can be many games to read again.
    bool went_back() const { return wentBack_; }
    // What to begin with the next time, once all games that were given are saved. Not for people.
    std::string since() const;

private:
    // The last game that was read, or the start.
    struct Place {
        std::string from = {};  // the time that the server is asked with, empty for all games
        int at = 0;             // how many games it had for that up to this one, when it was read
        std::string time = {};  // the game's, empty before the first one
        int id = 0;
    };
    Api look_at_newest(Romm&, int platform);
    Api pass_one(Romm&, int platform, std::vector<Rom>& roms, std::vector<int>& unread);
    void go_back(const std::vector<int>& ids);
    Api go_back(Romm&, int platform);
    void start_over(int games);

    Place now_, sure_;         // sure_: the last one whose time is over
    std::string over_;         // all times up to this one are
    std::string newest_;       // of those that were seen
    std::vector<int> passed_;  // the ids of those behind now_ that were read alone, or not at all: their times aren't known
    int behind_ = 0;           // the id of the game behind those. 0: there was none
    int limit_ = perPage, left_ = -1;
    bool looked_ = false, done_ = false, wentBack_ = false;
};

}  // namespace rb
