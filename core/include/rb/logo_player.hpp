// The start-up logo on a thread of its own, so that a slow step of the start can't hold up its pictures. From SaveBridge's
// LogoPlayer (shared/ORIGIN.md). The thread, the clock and the screen are handed in, so the PC tests cover it.
#pragma once
#include "rb/startup_mark.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <new>
#include <optional>
#include <utility>

// From start until ready or stop has returned, only its thread uses the canvas, the screen and the console's events.
class LogoPlayer {
public:
    struct Screen {
        uint32_t* pixels = nullptr;  // the mark's first one in the canvas
        size_t rowPixels = 0;
        int unit = 0;  // see startup::Mark
        // After the draw the mark stays as it is until the app is ready, without the light. The thread does almost nothing then.
        bool still = false;
        // Shows the canvas. Waits for the flip before, but not for long; false when it hasn't come: nothing was shown.
        std::function<bool()> show;
        // Takes the console's events. Since when the app is to quit, on the clock below; nothing when it isn't.
        std::function<std::optional<int64_t>()> quitAsked;
        // Ends the program. Only when it is to quit and the main thread hasn't come for quitLimit microseconds: it hangs.
        std::function<void()> giveUp;
        int64_t quitLimit = 0;
        // Ends the program too. Called once, when the thread hasn't ended endLimit microseconds after ready or stop.
        std::function<void()> hangs;
        int64_t endLimit = 0;
        std::function<int64_t()> microseconds;
        std::function<void(int milliseconds)> sleep;
    };
    // Starts a thread that runs this. False, or an exception, when there is none.
    using Spawn = std::function<bool(const std::function<void()>&)>;

    explicit LogoPlayer(Screen screen) : screen_(std::move(screen)) {}
    ~LogoPlayer() { stop(); }
    LogoPlayer(const LogoPlayer&) = delete;
    LogoPlayer& operator=(const LogoPlayer&) = delete;

    // False when there is no thread, and so no logo.
    bool start(const Spawn& spawn) {
        playing_ = true;
        bool started = false;
        try {
            started = spawn(run_);
        } catch (const std::exception&) {
            // No memory for a thread.
        }
        if (!started) playing_ = false;
        return started;
    }
    // The app is ready. Returns when the draw has played out; at once when no picture was shown yet, when a flip is late and
    // when the app is to quit.
    void ready() { end(ready_); }
    // Returns after the picture that is being drawn.
    void stop() { end(stop_); }
    bool playing() const { return playing_; }
    // No memory for the mark, so no picture comes. The thread is still there until ready or stop.
    bool failed() const { return failed_; }

    // After ready or stop:
    int frames() const { return frames_; }
    // In microseconds.
    int64_t longest_gap() const { return gap_; }
    int64_t longest_drawing() const { return drawing_; }
    int64_t ready_after() const { return readyAfter_; }  // from the first picture on; 0 when it wasn't, or no picture was shown

private:
    void end(std::atomic<bool>& how) {
        how = true;
        const int64_t start = screen_.microseconds();
        bool told = false;
        while (playing_) {
            screen_.sleep(2);
            if (told || screen_.microseconds() - start < screen_.endLimit) continue;
            told = true;
            screen_.hangs();
        }
    }
    void run() {
        try {
            play();
        } catch (const std::exception&) {
            // No memory for the mark. The thread still takes the events, so that the app can be quit.
            failed_ = true;
            while (!over()) screen_.sleep(16);
        }
        playing_ = false;  // the last use of this
    }
    bool over() { return stop_ || ready_ || quits(); }
    // After Quit Game the main thread comes as soon as its step of the start is done.
    bool quits() {
        const std::optional<int64_t> asked = screen_.quitAsked();
        if (!asked) return false;
        while (!stop_ && !ready_) {
            if (screen_.microseconds() - *asked >= screen_.quitLimit) {
                screen_.giveUp();
                break;
            }
            // The PS menu, where Quit Game is, may have drawn over the picture.
            if (!screen_.show()) screen_.sleep(10);
            screen_.quitAsked();
        }
        return true;
    }
    void play() {
        startup::Mark mark(screen_.unit);
        if (mark.size() == 0) throw std::bad_alloc();
        const int64_t began = screen_.microseconds();
        int64_t last = began;
        std::optional<double> ready;
        while (!stop_ && !quits()) {
            const int64_t time = screen_.microseconds();
            const double seconds = static_cast<double>(time - began) / 1e6;
            if (!ready && ready_) {
                if (frames_ == 0) return;
                ready = seconds;
                readyAfter_ = time - began;
            }
            mark.draw(seconds, !screen_.still && startup::light_at(seconds, ready), screen_.pixels, screen_.rowPixels);
            drawing_ = std::max(drawing_, screen_.microseconds() - time);
            if (screen_.show()) {
                const int64_t shown = screen_.microseconds();
                if (frames_++ > 0) gap_ = std::max(gap_, shown - last);
                last = shown;
            } else if (ready_) {
                return;
            }
            if (ready && seconds >= startup::drawn) return;
            if (screen_.still && seconds >= startup::drawn) {
                stay();
                if (ready_) readyAfter_ = screen_.microseconds() - began;
                return;
            }
        }
    }
    // Shows the canvas again now and then: the console can have slept, and lost its picture.
    void stay() {
        for (int naps = 1; !over(); ++naps) {
            screen_.sleep(10);
            if (naps % 10 == 0) screen_.show();
        }
    }

    Screen screen_;
    const std::function<void()> run_ = [this] { run(); };
    std::atomic<bool> playing_ = false, ready_ = false, stop_ = false, failed_ = false;
    int frames_ = 0;
    int64_t gap_ = 0, drawing_ = 0, readyAfter_ = 0;
};
