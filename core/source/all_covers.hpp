// "Download all covers" and "Download all game lists", one object for each: which page of the server's list comes next, for the covers
// which of them, how many are left, and when it gives up. It asks nobody and keeps one page of names. All of it needs App's lock;
// what takes time is App's to do.
#pragma once
#ifdef RB_PSP
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace rb {

class AllCovers {
public:
    // Counting: looks up how many are saved. Counted: waits for go. The last four have ended without all of them. NoOrders: this RomM
    // doesn't give whole lists.
    enum class Stage { Off, Counting, Counted, Loading, Done, NoServer, NoSaving, NoRoom, NoOrders };
    // Server: it can't be asked now. Own: it, or the memory, had a problem that can be about this cover only.
    enum class Failure { Server, Own, Saving };
    struct Console {
        int platform = 0;
        size_t games = 0;  // as RomM counts them
    };
    struct Page {
        int platform = 0, first = 0;
    };
    static constexpr int perPage = 25, rounds = 3, tries = 3;
    static constexpr uint64_t pauses[rounds] = {30, 120, 0};  // seconds after a round in which nothing came

    Stage stage() const { return stage_; }
    bool going() const { return stage_ == Stage::Counting || stage_ == Stage::Loading; }
    // Another one after each start and stop. What was asked for before that means nothing any more.
    int run() const { return run_; }
    size_t left() const;
    // Whether it waits for the next round, and what went wrong.
    bool pauses_at(uint64_t now) const { return stage_ == Stage::Loading && now < pauseUntil_; }
    Failure failure() const { return failure_; }

    void start(std::vector<Console>);
    void stop();
    void go();
    // The network came back, so what has ended for want of the server goes on, and a pause ends.
    void network_back();

    std::optional<int> to_count(uint64_t now) const;  // the platform
    void counted(size_t saved);
    void count_failed(uint64_t now);  // the drive can't be read

    std::optional<Page> wanted_page(uint64_t now) const;
    // total: how many games the console has. missing: the names of the covers to load. without: how many games are done
    // without one, for the lists all.
    void page_came(int total, std::vector<std::string> missing, size_t without);
    void step_came();  // something else that this page needs first: it gets on, so earlier failures don't count any more
    void page_failed(Failure, uint64_t now);

    // It stays the next one until one of the others is called.
    const std::string* wanted_cover(uint64_t now) const;
    void cover_came() { cover_done(); }     // it is saved now
    void cover_missing() { cover_done(); }  // the server has none, or none that can be shown
    void cover_failed(Failure, uint64_t now);
    void no_room() { end(Stage::NoRoom); }
    void no_orders() { end(Stage::NoOrders); }

private:
    struct Cover {
        std::string name;
        int tries = 0;
    };
    void cover_done();
    void next_console();
    void round_failed(Failure, uint64_t now);
    void end(Stage);

    Stage stage_ = Stage::Off;
    Failure failure_ = Failure::Server;
    int run_ = 0;
    std::vector<Console> consoles_;  // games: that are left
    size_t at_ = 0;                  // of the console now
    int first_ = 0;                  // of the page to load next
    bool lastPage_ = false;          // the console has no more
    std::deque<Cover> covers_;       // of this page
    int failedInARow_ = 0, failedRounds_ = 0;
    uint64_t pauseUntil_ = 0;
};

}  // namespace rb
#endif
