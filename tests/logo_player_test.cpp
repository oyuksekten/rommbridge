#include "check.hpp"
#include "rb/logo_player.hpp"

#include <chrono>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;
constexpr size_t rowPixels = 60;

void nap(int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }

// A screen that takes 5 ms for a picture, with a thread of the PC.
struct Rig {
    std::vector<uint32_t> canvas = std::vector<uint32_t>(rowPixels * 56);  // no atomics: the thread sanitizer sees who uses it
    const Clock::time_point made = Clock::now();
    std::atomic<int> shown = 0, waits = 0;
    std::atomic<bool> late = false;
    std::atomic<int64_t> quitAt = -1;
    std::atomic<int> gaveUp = 0, hung = 0;
    std::atomic<bool> stuck = false;  // the console holds the thread
    int events = 0;  // no atomic, as the console's own
    std::thread thread;
    std::function<void()> body;
    LogoPlayer player{{.pixels = canvas.data(),
                       .rowPixels = rowPixels,
                       .unit = 2,
                       .show =
                           [this] {
                               ++waits;
                               nap(late ? 200 : 5);
                               while (stuck) nap(1);
                               if (!late) ++shown;
                               return !late;
                           },
                       .quitAsked =
                           [this] {
                               ++events;
                               return quitAt < 0 ? std::nullopt : std::optional<int64_t>(quitAt);
                           },
                       .giveUp = [this] { ++gaveUp; },
                       .quitLimit = 300000,
                       .hangs = [this] { ++hung; },
                       .endLimit = 2000000,
                       .microseconds = [this] { return now(); },
                       .sleep = nap}};

    int64_t now() const { return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - made).count(); }
    bool start(int delay = 0) {
        return player.start([this, delay](const std::function<void()>& run) {
            body = run;
            thread = std::thread([this, delay] {
                nap(delay);
                body();
            });
            return true;
        });
    }
    void wait_for_picture() {
        for (int i = 0; shown == 0 && i < 2000; ++i) nap(1);
    }
    ~Rig() {
        player.stop();
        if (thread.joinable()) thread.join();
    }
};

}  // namespace

TEST(pictures_go_on_while_the_app_is_busy) {
    Rig rig;
    CHECK(rig.start());
    rig.wait_for_picture();
    const int before = rig.shown;
    nap(300);  // one slow step of the start
    CHECK(rig.shown - before >= 5);
}

TEST(the_draw_plays_out_and_the_canvas_is_the_apps_again) {
    Rig rig;
    CHECK(rig.start());
    rig.wait_for_picture();
    const int64_t readyAt = rig.now();
    rig.player.ready();
    const int64_t ended = rig.now();
    CHECK(!rig.player.playing() && ended >= 1200000 && ended < 1700000);
    CHECK(rig.player.frames() == rig.shown && rig.player.frames() > 10);
    CHECK(rig.player.longest_gap() >= 5000 && rig.player.longest_gap() < 1000000);
    CHECK(rig.player.longest_drawing() > 0 && rig.player.longest_drawing() < rig.player.longest_gap());
    CHECK(rig.player.ready_after() > 0 && rig.player.ready_after() < readyAt + 100000);
    std::vector<uint32_t> whole(rowPixels * 56);
    startup::Mark(2).draw(1.2, false, whole.data(), rowPixels);
    CHECK(rig.canvas == whole);
    std::ranges::fill(rig.canvas, 1u);
    CHECK(++rig.events > 10);
    const int after = rig.shown;
    nap(30);
    CHECK(rig.shown == after);
}

TEST(an_app_that_is_late_is_not_held_up_any_more) {
    Rig rig;
    CHECK(rig.start());
    rig.wait_for_picture();
    nap(1300);
    CHECK(rig.player.playing());
    const int64_t from = rig.now();
    rig.player.ready();
    CHECK(!rig.player.playing() && rig.now() - from < 200000);
}

TEST(ready_before_a_picture_means_no_logo) {
    Rig rig;
    CHECK(rig.start(50));
    rig.player.ready();
    CHECK(!rig.player.playing() && rig.player.frames() == 0 && rig.shown == 0);
}

TEST(stop_ends_at_once) {
    Rig rig;
    CHECK(rig.start());
    rig.wait_for_picture();
    const int64_t from = rig.now();
    rig.player.stop();
    CHECK(!rig.player.playing() && rig.now() - from < 200000);
}

TEST(a_flip_that_never_comes_holds_nothing_up) {
    Rig rig;
    rig.late = true;
    CHECK(rig.start());
    nap(50);
    const int64_t from = rig.now();
    rig.player.ready();
    CHECK(!rig.player.playing() && rig.now() - from < 450000 && rig.player.frames() == 0 && rig.waits > 0);

    Rig later;  // some came
    CHECK(later.start());
    later.wait_for_picture();
    later.late = true;
    const int64_t then = later.now();
    later.player.ready();
    CHECK(!later.player.playing() && later.now() - then < 450000 && later.player.frames() > 0);
}

TEST(quitting_does_not_wait_for_the_draw) {
    Rig rig;
    CHECK(rig.start());
    rig.wait_for_picture();
    rig.quitAt = rig.now();
    nap(100);
    CHECK(rig.player.playing() && rig.gaveUp == 0);  // the main thread is still busy, and the events are still taken
    const int64_t from = rig.now();
    rig.player.ready();
    CHECK(!rig.player.playing() && rig.now() - from < 100000 && rig.gaveUp == 0);
    CHECK(rig.player.frames() < rig.shown);  // the last picture was shown again, for what the PS menu left in it
}

TEST(quitting_while_the_start_hangs_ends_the_program) {
    Rig rig;
    CHECK(rig.start());
    rig.wait_for_picture();
    rig.quitAt = rig.now();
    for (int i = 0; rig.gaveUp == 0 && i < 1000; ++i) nap(1);
    const int64_t took = rig.now() - rig.quitAt;
    CHECK(rig.gaveUp == 1 && took >= 300000 && took < 500000);
}

TEST(a_thread_that_never_ends_is_told_once) {
    Rig rig;
    CHECK(rig.start());
    rig.wait_for_picture();
    rig.stuck = true;
    const int64_t from = rig.now();
    std::thread later([&] {
        while (rig.hung == 0 && rig.now() - from < 4000000) nap(1);
        const int64_t took = rig.now() - from;
        CHECK(rig.hung == 1 && took >= 2000000 && took < 2500000);
        nap(50);
        rig.stuck = false;  // on the console the program has ended
    });
    rig.player.ready();
    later.join();
    CHECK(!rig.player.playing() && rig.hung == 1);

    Rig fine;
    CHECK(fine.start());
    fine.wait_for_picture();
    fine.player.ready();
    CHECK(fine.hung == 0);
}

TEST(no_thread_means_no_logo) {
    Rig rig;
    CHECK(!rig.player.start([](const std::function<void()>&) { return false; }));
    CHECK(!rig.player.start([](const std::function<void()>&) -> bool { throw std::bad_alloc(); }));
    rig.player.ready();
    CHECK(!rig.player.playing() && rig.player.frames() == 0);
}

// The mark then stays away, but the thread still takes the events and ends a program that hangs.
TEST(no_memory_for_the_mark_means_no_logo) {
    int events = 0, gaveUp = 0;
    int64_t time = 0;
    LogoPlayer player({.unit = 0,
                       .show = [] { return true; },
                       .quitAsked = [&] { return ++events > 5 ? std::optional<int64_t>(0) : std::nullopt; },
                       .giveUp = [&] { ++gaveUp; },
                       .quitLimit = 1000,
                       .hangs = [] {},
                       .microseconds = [&] { return time += 100; },
                       .sleep = [](int) {}});
    CHECK(player.start([](const std::function<void()>& run) {
        run();
        return true;
    }));
    CHECK(!player.playing() && player.frames() == 0 && gaveUp == 1);
}

TEST_MAIN
