// Making room: the player ticks the games or files that may be deleted, before the queue starts. What the page says is in
// room_page.cpp for the PSP and in room_page_ps3.cpp for the PS3.
#pragma once
#include "own_page.hpp"
#include "rb/queue.hpp"
#include "rb/romm.hpp"
#include "rb/room.hpp"

namespace rb {

// In the order in which the queue takes games that are added together.
std::vector<Item> in_queue_order(std::vector<Item>);
// Those that fit, in this order. taken: what has to stay free and what the queue still needs.
std::vector<Item> that_fit(const std::vector<Item>&, uint64_t taken, uint64_t free);

// What is to be downloaded and doesn't fit.
struct RoomWish {
    std::vector<Item> items;     // in the queue's order
    std::string goesOn = {};     // the id of a failed download among them that goes on. The others are new. Empty without one
    size_t skipped = 0;          // chosen games that aren't among them, because they are here or can't be downloaded
    std::string drive = {};      // that they go to
    std::string leftOut = {};    // about chosen games that the server didn't give, see left_out_text
};
struct RoomNow {
    RoomPlan plan;
    uint64_t taken;  // of plan.needed, without the wish
#ifndef RB_PSP
    bool whole = true;     // all that may be deleted could be read
    bool known = false;    // the server's games are known
    bool guessed = false;  // the size of what is in a zip isn't known yet
#endif
};
// games: on the drive that the wish is for. queued: the whole queue. freed: what the queue frees when it takes the new ones.
RoomNow plan_for(const RoomWish&, const std::vector<Installed>& games, const ServerGames&, const std::vector<Item>& queued,
                 const std::vector<Deletion>& ticked, uint64_t free, std::string_view drive);
uint64_t taken_by(const std::vector<Item>& queued, const std::string& goesOn, std::string_view drive);
// What the queue frees when it takes new ones in place of failed ones.
uint64_t freed_by(const RoomWish&, const std::vector<Item>& queued);

#ifndef RB_PSP
// Adds to each total what the games in its zips take, because the queue needs that too: as a zip's own list says when the zip
// is here, else twice the zip's size. True when one was only guessed. Reads files, so only for jobs.
bool add_unpacked(Files&, std::vector<Item>&);
#endif

// Whether all of it fits with the ticked games that the unfinished downloads of the queue still need, in the order in which
// they go. The others were ticked for downloads that have ended, so only the player can say that they may go for a new one.
// free: without what the wish frees.
bool fits_with_confirmed(const RoomNow&, uint64_t free);

// The one question before games are deleted.
struct DeleteQuestion {
    std::string title, detail, message;
    // On a PS3 the files that would or may be gone for good, one in each row. On a PSP the games by name, first those that
    // RomM has. When all that would be gone for good don't fit one page, each of these has a row that takes the cursor, so
    // that the player can look through them.
    std::vector<Row> rows;
};
#ifdef RB_PSP
DeleteQuestion question_about(const RoomPlan&);
#else
DeleteQuestion question_about(const RoomPlan&, bool guessed);  // guessed: as in RoomNow
#endif

class RoomPage final : public OwnPage {
public:
    // items: those of the wish that are to start now. ticked: the games that may be deleted for them; the player has agreed.
    using Go = std::function<void(std::vector<Item> items, std::vector<Deletion> ticked)>;
    using Ask = std::function<void(DeleteQuestion, std::function<void()> yes)>;
    // Both are called when this page may be gone.
    RoomPage(RoomWish, RoomNow, Ask, Go);

    const RoomWish& wish() const { return wish_; }
    std::vector<Deletion> ticked() const { return plan_.deletions(); }
    // Its plan is too old, so the player can only go back until update has given it a new one. On a PS3 also while there is none.
    void plan_again();
    bool outdated() const { return outdated_; }
    void fail(std::string message) override;
    // The drive or the queue has changed. The cursor stays on its game.
    void update(RoomNow);
#ifdef RB_PSP
    // What is known about the server's games now, each with its path.
    void update(const std::vector<std::pair<std::string, OnServer>>&);

    Kind kind() const override { return Kind::Room; }
    std::string bar() const override { return "Saves are kept"; }
#else
    Kind kind() const override { return Kind::Room; }
    std::optional<SpaceBar> space() const override;
#endif
    Keys keys() const override;
    Action press(Key) override;

private:
#ifdef RB_PSP
    void list();
#else
    static std::string note_for(const RoomNow&);
    bool guessed_ = false;  // as in RoomNow
#endif

    RoomWish wish_;
    RoomPlan plan_;
    uint64_t taken_;
    std::string note_;  // stands over the games
    bool outdated_ = false;
    Ask ask_;
    Go go_;
};

// Fills ServerGames with the games that a server has of some consoles, 100 at a time. For the Jobs thread.
class ServerCheck {
public:
    // Goes on where it was. platforms: the ids of those consoles there. Another server begins from nothing, and so does what
    // is older than an hour. now: in seconds.
    void begin(const std::string& origin, std::vector<int> platforms, uint64_t now);
    // For when those ids aren't known.
    void forget_old(const std::string& origin, uint64_t now);
    bool complete() const { return complete_; }
    const ServerGames& games() const { return games_; }
#ifdef RB_PSP
    void ask_placed(std::function<bool(int rom, const Installed&)> placed) { games_.ask_placed(std::move(placed)); }  // until the next begin
#endif
    // Asks for the next ones. False when the server doesn't give them now: try again later.
    bool load(Romm&);

private:
    static constexpr int most = 100;
    ServerGames games_;
    std::string origin_;
    std::vector<int> platforms_;
    int at_ = 0, limit_ = most;
    int skipped_ = 0;         // how many games before this place couldn't be read, in a row
    int memoryShortAt_ = -1;  // the last place whose game alone was too large for the memory
    bool complete_ = false;
    uint64_t now_ = 0, completed_ = 0;  // the seconds of the last begin and of the one before the end
};

}  // namespace rb
