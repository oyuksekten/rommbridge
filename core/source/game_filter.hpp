// Which games of a console's list a PSP shows. RomM looks after what it knows itself, see RomFilter. What only this PSP knows, whether a
// game is here and whether it fits, is found out game by game. Which ones are the player's favourites it knows without a look.
#pragma once
#ifdef RB_PSP
#include "rb/romm.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rb {

struct GameFilter {
    enum class Here { Any, Yes, No };
    Here here = Here::Any;
    bool fits = false;
    bool favourites = false;  // of the player on this PSP; RomM's own are in server
    RomFilter server = {};

    bool local() const { return here != Here::Any || fits || favourites; }
    bool any() const { return local() || server.any(); }
    int count() const {
        return (here != Here::Any) + fits + favourites + !server.genre.empty() + !server.players.empty() + !server.region.empty() + server.favourites;
    }
    bool operator==(const GameFilter&) const = default;
};
// What is on, such as "Not on this PSP, Puzzle". Empty without a filter.
std::string filter_text(const GameFilter&);

// The part that only this PSP can answer, for one console. It keeps what was found out about each game while the order, the search and the
// filter change. Without lock, network or drive.
class LocalFilter {
public:
    static constexpr size_t mostHere = 1000;  // so many of the games that are here are kept, to look for them again
    static constexpr uint64_t never = UINT64_MAX;

    // What a look at the drive has found. need: the bytes that a download takes, or `never` when it can't be downloaded.
    struct Found {
        Rom rom;
        bool here = false;
        uint64_t need = never;
    };

    // Forgets everything, unless it is about this console already. 0: about none.
    void open(int console);
    int console() const { return console_; }
    // favourites: only these games, sorted by their ids.
    void choose(GameFilter::Here here, bool fits, std::optional<std::vector<int>> favourites = {});
    bool on() const { return here_ != GameFilter::Here::Any || fits_ || favourites_; }
    // The games that it chooses from. An order can come again and again.
    void list(RomOrder all) {
        all_ = std::move(all);
        looked_.reset();
    }
    const RomOrder& list() const { return all_; }
    void close_list() { list({}); }

    // The next games of the list that have to be looked at, in its order and at most so many. from: only those for which it says yes.
    std::vector<int> next(size_t most, const std::function<bool(int id)>& from = {}) const;
    size_t looked() const;  // how many games of the list it knows
    size_t total() const { return all_.ids.size(); }
    bool done() const { return looked() == total(); }
    bool used() const { return on() || !facts_.empty(); }  // else there is nothing to keep up to date

    // sure: false when not all of the drive could be read. Then a game that wasn't found can still be here.
    void found(const std::vector<Found>&, bool sure);
    // These can't be shown or aren't on the server any more, so they never match.
    void leave_out(const std::vector<int>& ids);
    // Look at these again. Until then they stay where they are.
    void look_again(const std::vector<int>& ids);
    void look_again_at_all();
    void look_again_at_unsure();  // once all of the drive could be read
    // What has to be looked for after something on the drive has changed. Those that weren't kept come with next().
    std::vector<Rom> games_here();
    // bytes: for new games. queued: of the games in the queue, whether what is still missing of them has room. False when both are the same
    // as before.
    bool room(uint64_t bytes, std::map<int, bool> queued = {}) {
        const bool same = room_ == bytes && queued_ == queued;
        room_ = bytes;
        queued_ = std::move(queued);
        return !same;
    }

    // Those of a list that match, in its order, with its letters.
    RomOrder matching(const RomOrder&) const;
    RomOrder matching() const { return matching(all_); }

private:
    struct Fact {
        int id;
        uint32_t need;  // KB; the largest one: never
        bool here, unsure, again, out;
    };
    const Fact* fact(int id) const;
    Fact* fact(int id) { return const_cast<Fact*>(std::as_const(*this).fact(id)); }
    bool looks() const { return here_ != GameFilter::Here::Any || fits_; }  // whether the drive has a say
    bool knows(int id) const;
    bool matches(int id) const;
    void add(std::vector<Fact>);

    int console_ = 0;
    GameFilter::Here here_ = GameFilter::Here::Any;
    bool fits_ = false;
    std::optional<std::vector<int>> favourites_;
    std::optional<uint64_t> room_;
    std::map<int, bool> queued_;
    RomOrder all_;
    std::vector<Fact> facts_;     // by their ids
    mutable std::optional<size_t> looked_;  // counted when it is asked for the first time after a change: a view asks each time
    std::map<int, Rom> romsHere_;  // only what a look needs
};

}  // namespace rb
#endif
