// Joins Wi-Fi, keeps it joined, and joins it again when somebody asks: one attempt at a time, whoever wants it. Without anything
// of the console, so that the PC tests cover it.
#pragma once
#include "layout.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// What the PSP says about its Wi-Fi now.
struct Radio {
    enum class Link : uint8_t { None, Busy, Up };  // Up: it has an address
    bool switchOn = true;
    Link link = Link::None;
};

inline constexpr int64_t longestAttempt = 30'000;  // milliseconds. It usually takes 6 to 10 seconds
inline constexpr int64_t longestLeaving = 3000;
inline constexpr int64_t longestRejoin = 40'000;   // that the Downloads thread waits for one attempt

// Main's thread calls all of it but rejoin and let_go.
class Joiner {
public:
    enum class Do : uint8_t { Nothing, Join, Leave };

    // About ten times a second. Do what it says before the next call. mayStart: false when the PSP is about to sleep, or the app
    // ends. An attempt that has begun goes on meanwhile.
    Do step(int64_t now, const Radio& radio, bool mayStart);
    // The PSP refused to do that.
    void refused();

    // Whether the player has chosen a connection that is still saved on the PSP. False at first.
    void chosen(bool one);
    // The PSP is about to sleep, or has slept: the connection from before is no good any more, whatever the PSP says.
    void slept();

    // For the PSP's own window, where the player chooses a connection: leaves Wi-Fi, and joins nothing until window_closed.
    void make_way();
    bool way_is_clear() const { return stage_ == Stage::Window && way_ == Way::Clear; }
    // joined: by the window.
    void window_closed(bool joined);

    bool online() const { return stage_ == Stage::Online; }
    // True once after each time that it was joined.
    bool came_online() { return std::exchange(cameOnline_, false); }
    layout::Wifi shown() const;
    // Why there is no Wi-Fi, for the player.
    enum class Trouble : uint8_t { None, SwitchOff, NothingChosen, Failed };
    Trouble trouble() const { return trouble_; }

    // For the Downloads thread, see App::rejoin_with: leaves Wi-Fi and joins it again. Returns after the attempt, good or bad,
    // and at once while let_go is on. wait: sleeps 100 ms.
    void rejoin(const std::function<void()>& wait);
    // The queue has to stop, so that thread may not wait. Say it anew each time: false lets the next one wait again.
    void let_go(bool on) { letGo_ = on; }

private:
    enum class Stage : uint8_t { Idle, Leaving, Joining, Online, Window };

    void go_to(Stage, int64_t now);
    Do leave(int64_t now, int64_t pause);
    Do failed(int64_t now);

    Stage stage_ = Stage::Idle;
    int64_t since_ = 0;   // when the stage began
    int64_t next_ = 0;    // no attempt before that
    int64_t pause_ = 0;   // after leaving
    int failures_ = 0;    // in a row
    bool wasBusy_ = false;
    bool chosen_ = false;
    bool again_ = false;  // leave first, then join at once
    enum class Way : uint8_t { Blocked, Leaving, Clear } way_ = Way::Blocked;  // for the window
    bool refused_ = false;
    bool cameOnline_ = false;
    Trouble trouble_ = Trouble::None;

    std::atomic<uint32_t> asked_{0}, answered_{0};  // the number of the last rejoin
    std::atomic<bool> letGo_{false};
    uint32_t taken_ = 0;
};

// The pause after this many failed attempts in a row, in milliseconds.
int64_t pause_after(int failures);

// ---- The connections that are saved on the PSP

struct Connection {
    int id = 0;  // from 1
    std::string name, network;
};
// The one that the PSP's window has just joined, by what the PSP says about it. 0 when it can't be told.
int find_connection(const std::vector<Connection>& saved, std::string_view name, std::string_view network);

// The file that keeps the choice has only its number.
std::string connection_file(int id);
int connection_in(std::string_view file);  // 0 when it isn't a number that the PSP can have
