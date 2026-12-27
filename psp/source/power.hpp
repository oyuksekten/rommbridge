// When the PSP's downloads stop for the battery or for sleep, and when they go on. Without anything of the console, so that the
// PC tests cover it.
#pragma once
#include <cstdint>
#include <optional>
#include <string>

inline constexpr int lowBattery = 15;            // percent; below it the downloads stop
inline constexpr int fineBattery = 20;           // they go on from here, or on the charger
inline constexpr int64_t quietTime = 120'000;    // milliseconds without a button or its switch before the PSP sleeps by itself
inline constexpr int64_t longestStop = 8'000;    // for the downloads to stop before it sleeps
inline constexpr int64_t longestFalling = 10'000;  // for it to fall asleep
inline constexpr int64_t longestJoining = 600'000;  // on battery without Wi-Fi, before it sleeps

inline constexpr char goingToSleep[] = "Going to sleep.";  // the hold before it sleeps

// What decide needs to know now.
struct PowerState {
    int64_t now = 0;         // milliseconds
    int64_t lastButton = 0;  // Buttons::last_used
    int battery = -1;        // percent; -1 when the PSP doesn't say
    bool charger = false;    // it is plugged in
    bool switched = false;   // the player has moved the power switch since the last call
    bool woke = false;       // the PSP has slept since the last call
    bool online = false;     // Wi-Fi is joined. After sleep false until it was joined again
    bool working = false;    // View::working
    bool holding = false;    // App::holding
    bool shouldSleep = false;  // App::should_sleep
};
struct PowerDecision {
    std::string hold = {};     // for App::hold, when it is another one than before
    bool join = false;         // Wi-Fi has to be joined again. True until PowerState::online
    bool networkBack = false;  // once, after the hold has ended: call App::network_back
    bool stayAwake = false;    // call scePowerTick, so that the PSP doesn't sleep by itself
    bool sleep = false;        // once: put the PSP to sleep now
    bool operator==(const PowerDecision&) const = default;
};

class Power {
public:
    // Call it about ten times a second. App has to be told of each decision before the next call.
    PowerDecision decide(const PowerState&);

private:
    enum class Stage { Awake, Stopping, Falling, Joining };
    enum class Why { Switch, Done, NoWifi };  // it goes to sleep

    Stage stage_ = Stage::Awake;
    int64_t since_ = 0;       // when the stage began
    Why why_ = Why::Done;     // only the player's own wish is never taken back
    bool low_ = false;
    bool slept_ = false;      // for this end of the downloads
    bool offline_ = false;    // it woke, and Wi-Fi wasn't joined again yet
    std::optional<int64_t> goneSince_;  // Wi-Fi, while awake
    std::optional<int64_t> quietFrom_;  // the start, or somebody woke it or moved the switch then; no earlier button counts
    std::string hold_;        // the last one
};
