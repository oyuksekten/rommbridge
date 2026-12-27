// The last steps of the app, and a game's start in its place. The console's calls come from main and start_psp.cpp, so that the PC
// tests cover it.
#pragma once
#include "rb/play.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>

inline constexpr char didNotStart[] = "The game didn't start. Start it from the PSP's menu.";
// For a start that never answers. The end can then wait for the same thing inside the PSP, so this is said before it is tried.
inline constexpr char startHangs[] = "The game didn't start. If the PSP doesn't go back to its menu, hold the power switch until it turns off.";

// After an update.
inline constexpr char appDidNotStart[] = "RomMBridge didn't start again. Start it from the PSP's menu.";

// Asks the custom firmware to start a game. What it sets is only in ARK's memory.
class GameStarter {
public:
    static constexpr int longest = 30'000;  // milliseconds for an answer. A start that works never gives one

    struct Run {
        int error;   // 0, or the number of the PSP's error
        bool ended;  // the thread has: nothing of it is in the stick's driver any more
    };
    struct Console {
        std::function<void(int)> discType, driver;
        std::function<void(const char*)> disc;                // the file of ARK's drive for discs, "" for none
        std::function<int(const rb::GameStart&)> load;        // only returns when it fails
        // Runs this on a thread of its own, because the PSP ends the thread of a start that fails late. Waits until that has ended, but no
        // longer than so many milliseconds.
        std::function<Run(const std::function<void()>& run, int milliseconds)> run;
        std::function<void(const char* line)> log;
    };
    explicit GameStarter(Console console) : console_(std::move(console)) {}

    // For the log, before the start. Never with a name.
    static std::string line(const rb::GameStart& game) {
        char text[120];
        std::snprintf(text, sizeof text, "starting a game: kind %d, apitype 0x%03x, driver %d, bytes of arguments %u", static_cast<int>(game.kind),
                      static_cast<unsigned>(game.apitype), game.driver, static_cast<unsigned>(game.arguments.size() + 1));
        return text;
    }
    // Only returns when it failed. The PSP reads all of `game` after this program was stopped, so it has to stay.
    // False when its thread still runs. It can be in the stick's driver, and whoever asks for the stick then may wait for good.
    bool start(const rb::GameStart& game) {
        run_ = [this, &game] {
            if (game.discType != 0) console_.discType(game.discType);
            console_.driver(game.driver);
            console_.disc(game.disc.c_str());
            answer_ = console_.load(game);
            answered_ = true;
        };
        const Run run = console_.run(run_, longest);
        // What the PSP's menu would use for the next start. This is only memory too.
        console_.driver(rb::noDriver);
        console_.disc("");
        char text[120];
        std::snprintf(text, sizeof text, "FAIL the game didn't start: %s 0x%08x", answered_ ? "the PSP refused it," : "no answer, its thread:",
                      static_cast<unsigned>(answered_ ? answer_.load() : run.error));
        console_.log(text);
        return run.ended;
    }

private:
    const Console console_;
    std::function<void()> run_;  // the thread can still be in it after start
    std::atomic<int> answer_{0};
    std::atomic<bool> answered_{false};
};

struct LastSteps {
    std::function<void()> letGo;       // what the app's threads had: App, the network and the screen's windows
    std::function<void()> screenOn;
    std::function<void()> closeFiles;  // the app's Files keeps one open, and that is the game's own
    std::function<void()> unlock;      // the power switch
    std::function<void()> writeLog;    // only when nothing can hang in it
    std::function<void()> sync;        // all that was written is on the stick
    std::function<bool(const rb::GameStart&)> start;  // see GameStarter
    std::function<void(const char* text)> sayFailed;  // for a while
    std::function<void()> exit;
};
// Once the app was stopped. ended: all of its threads have ended. A thread that still runs has App, the network and perhaps the stick, so
// those are left to the PSP then, and no game is started over it. game: null when the player only leaves.
inline void end_app(const LastSteps& steps, bool ended, const rb::GameStart* game) {
    if (ended) steps.letGo();
    steps.screenOn();
    if (!game) {
        steps.unlock();
        steps.writeLog();
        return steps.exit();
    }
    if (ended) {
        steps.closeFiles();
        steps.writeLog();
        steps.sync();
        steps.unlock();
        if (!steps.start(*game)) {
            steps.sayFailed(startHangs);
            return steps.exit();
        }
    } else {
        steps.unlock();
    }
    steps.writeLog();
    steps.sayFailed(game->kind == rb::StartKind::Self ? appDidNotStart : didNotStart);
    steps.exit();
}
