#include "start_logo.hpp"

#include "check.hpp"
#include "input.hpp"
#include "short_memory.hpp"

#include <atomic>
#include <chrono>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
constexpr Pixel ground = solid(0x11151B), mark = solid(0x7FE3D4);
constexpr int side = 112, left = (screenWidth - side) / 2, top = (screenHeight - side) / 2;
using Shown = std::vector<Pixel>;

void nap(int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }

// A PSP that shows a picture each 5 ms, with a thread of the PC.
struct Rig {
    Shown picture = Shown(screenLine * screenHeight, 7);
    std::vector<Shown> all;  // no lock: the logo's thread and this one must never show at the same time
    std::atomic<int> shown = 0, ends = 0, lateBy = 0;
    std::atomic<bool> leaves = false;
    bool noThread = false, noMark = false;
    std::map<std::string, long long> log;
    std::thread thread;
    StartLogo logo;

    explicit Rig(Fade::Allocate allocate = {})
        : logo({.show =
                    [this] {
                        const ShortMemory::Enough enough;
                        nap(5 + lateBy.exchange(0));
                        all.push_back(picture);
                        ++shown;
                    },
                .spawn =
                    [this](const std::function<void()>& run) {
                        if (noThread) return false;
                        thread = std::thread([this, &run] {
                            if (!noMark) return run();
                            const ShortMemory none(3);  // it breaks off in the middle of the mark
                            run();
                        });
                        return true;
                    },
                .join = [this] { thread.join(); },
                .quits = [this] { return leaves.load(); },
                .end = [this] { ++ends; },
                .longestQuit = 300000,
                .microseconds = [] { return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count(); },
                .sleep = nap,
                .log = [this](const char* what, long long value) { log[what] = value; }},
               std::move(allocate)) {}
    ~Rig() { logo.stop(); }
    void start() { logo.start(picture.data()); }
    void wait_for_picture() {
        for (int i = 0; shown == 0 && i < 2000; ++i) nap(1);
    }
    void show_page() {
        if (!logo.fade_in()) all.push_back(picture), ++shown;
    }
    // As the app does it: only where the screen is, and mostly on the logo's ground.
    void draw_page() {
        Canvas canvas(picture.data());
        canvas.fill({0, 0, screenWidth, screenHeight}, solid(0x11151B));
        canvas.fill({0, 0, screenWidth, 30}, solid(0x405060));
        canvas.fill({100, 90, 60, 60}, solid(0xFFFFFF));
        canvas.fill({479, 200, 1, 1}, solid(0xFF0000));
        canvas.fill({0, 271, 1, 1}, solid(0x00FF00));
    }
};
Pixel at(const Shown& picture, double x, double y) {  // of the mark's 28 x 28
    return picture[static_cast<size_t>((top + static_cast<int>(y * 4)) * screenLine + left + static_cast<int>(x * 4))];
}
bool only_the_mark_differs(const Shown& picture) {
    for (int y = 0; y < screenHeight; ++y)
        for (int x = 0; x < screenLine; ++x) {
            const bool inside = x >= left && x < left + side && y >= top && y < top + side;
            if (!inside && picture[static_cast<size_t>(y * screenLine + x)] != ground) return false;
        }
    return true;
}
int milliseconds_of(const auto& work) {
    const auto start = Clock::now();
    work();
    return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
}

}  // namespace

TEST(the_logo_plays_in_the_psps_own_colours_and_fades_into_the_page) {
    Rig rig;
    rig.start();
    CHECK(rig.logo.plays());
    rig.wait_for_picture();
    const int took = milliseconds_of([&] { rig.logo.ready(); });
    CHECK(took > 900 && took < 1700 && !rig.logo.plays() && rig.logo.fades());
    const size_t logos = rig.all.size();
    CHECK(logos > 10 && rig.log["logo, pictures:"] == static_cast<long long>(logos));
    CHECK(std::ranges::all_of(rig.all.front(), [](Pixel pixel) { return pixel == ground || pixel >> 24 == 255; }));
    CHECK(std::ranges::all_of(rig.all, only_the_mark_differs));
    const Shown whole = rig.all.back();
    for (const auto& [x, y] : {std::pair{14.0, 1.0}, {6.5, 10.5}, {21.5, 10.5}, {14.0, 6.0}, {14.0, 14.0}, {7.0, 19.0}, {21.0, 19.0}})
        CHECK(at(whole, x, y) == mark);

    rig.draw_page();
    const Shown page = rig.picture;
    rig.show_page();
    CHECK(rig.all.size() > logos + 5 && rig.all[logos] == whole && rig.all.back() == page && rig.picture == page);
    CHECK(rig.log["logo, pictures of the fade:"] == static_cast<long long>(rig.all.size() - logos));
    // Each pixel is on its way from the logo to the page, and none is forgotten.
    const Shown& between = rig.all[(logos + rig.all.size()) / 2];
    bool onTheWay = true;
    for (size_t i = 0; i < page.size(); ++i) {
        const auto [low, high] = std::minmax({whole[i] >> 8 & 255, page[i] >> 8 & 255});
        const Pixel green = between[i] >> 8 & 255;
        onTheWay &= high - low < 8 ? green >= low && green <= high : green > low && green < high;
    }
    CHECK(onTheWay && between.front() != ground);
    CHECK(!rig.logo.fades());
    const size_t before = rig.all.size();
    rig.show_page();  // the second one
    CHECK(rig.all.size() == before + 1);
}

TEST(a_long_start_leaves_the_whole_mark_still) {
    Rig rig;
    rig.start();
    rig.wait_for_picture();
    nap(2200);
    CHECK(rig.logo.plays());
    CHECK(milliseconds_of([&] { rig.logo.ready(); }) < 200);
    const Shown whole = rig.all.back();
    CHECK(at(whole, 7, 19) == mark && at(whole, 14, 6) == mark);  // no light on the bridge
    // It comes again now and then, for a screen that has slept, but isn't drawn or shown all the time.
    const auto still = std::ranges::count(rig.all, whole);
    CHECK(still >= 5 && still < 20 && std::ranges::all_of(rig.all.end() - 5, rig.all.end(), [&](const Shown& one) { return one == whole; }));
    CHECK(rig.log["logo, app ready after ms:"] >= 2000 && rig.logo.fades());
}

TEST(a_draw_that_was_held_up_ends_without_the_light) {
    Rig rig;
    rig.start();
    rig.wait_for_picture();
    rig.lateBy = 1700;  // the PSP slept, for example
    nap(2000);
    rig.logo.ready();
    Shown whole(screenLine * screenHeight, ground);
    startup::Mark(4).draw(startup::drawn, false, whole.data() + top * screenLine + left, screenLine);
    CHECK(rig.all.back() == whole);
}

TEST(without_a_thread_it_starts_as_before) {
    Rig rig;
    rig.noThread = true;
    rig.start();
    CHECK(!rig.logo.plays());
    rig.logo.ready();
    CHECK(rig.shown == 0 && !rig.logo.fades());
    rig.draw_page();
    rig.show_page();
    CHECK(rig.shown == 1 && rig.all.back() == rig.picture);
}

TEST(without_memory_for_the_mark_it_starts_as_before) {
    Rig rig;
    rig.noMark = true;
    rig.start();
    nap(300);
    CHECK(!rig.logo.plays());  // its thread is gone too
    CHECK(rig.shown == 0 && !rig.thread.joinable());
    rig.logo.ready();
    rig.show_page();
    CHECK(rig.shown == 1);
}

TEST(without_memory_for_the_thread_it_starts_as_before) {
    for (int good = 0;; ++good) {
        Rig rig;
        {
            const ShortMemory none(good);
            rig.start();
        }
        if (!ShortMemory::failed()) {
            CHECK(good > 0 && rig.logo.plays());
            break;
        }
        CHECK(!rig.logo.plays() && !rig.thread.joinable());
    }
}

TEST(without_memory_for_the_fade_the_page_comes_at_once) {
    for (const int good : {0, 1}) {
        int given = 0;
        Rig rig([&](size_t pixels) -> uint32_t* { return given++ < good ? new uint32_t[pixels] : nullptr; });
        rig.start();
        rig.wait_for_picture();
        rig.logo.ready();
        const int logos = rig.shown;
        rig.draw_page();
        rig.show_page();
        CHECK(rig.shown == logos + 1 && rig.all.back() == rig.picture && !rig.logo.fades());
    }
    Rig rig;  // the page itself had too little
    rig.start();
    rig.wait_for_picture();
    rig.logo.ready();
    CHECK(rig.logo.fades());
    rig.logo.no_fade();
    const int logos = rig.shown;
    rig.show_page();
    CHECK(rig.shown == logos + 1);
}

TEST(leaving_does_not_wait_for_the_logo) {
    Rig rig;
    rig.start();
    rig.wait_for_picture();
    rig.leaves = true;
    CHECK(milliseconds_of([&] { rig.logo.ready(); }) < 200 && !rig.logo.fades() && rig.ends == 0);

    Rig fading;
    fading.start();
    fading.wait_for_picture();
    fading.logo.ready();
    fading.leaves = true;
    fading.draw_page();
    const Shown page = fading.picture;
    CHECK(milliseconds_of([&] { fading.show_page(); }) < 100 && fading.picture == page);
}

TEST(leaving_while_the_start_hangs_ends_the_program) {
    Rig rig;
    rig.start();
    rig.wait_for_picture();
    rig.leaves = true;
    CHECK(milliseconds_of([&] {
              for (int i = 0; rig.ends == 0 && i < 1000; ++i) nap(1);
          }) >= 250);
    CHECK(rig.ends == 1);
    rig.logo.ready();
}

// As main does it: one look at the buttons, then the drawing.
TEST(what_was_pressed_before_the_page_does_nothing) {
    rb::View view;
    view.keys = {{rb::Key::Ok, "x"}};
    // From when to when Cross is down. The page is whole after look 0, and with the logo it fades in there.
    const auto presses = [&](int from, int to, bool logo = false) {
        Rig rig;
        if (logo) {
            rig.start();
            rig.wait_for_picture();
            rig.logo.ready();
            CHECK(rig.logo.fades());
            rig.draw_page();
        }
        Buttons buttons(false);
        int keys = 0;
        for (int look = 0; look < 12; ++look) {
            const uint32_t held = look >= from && look < to ? uint32_t{PadCross} : 0;
            keys += static_cast<int>(buttons.press(held, look * 16, view, rig.logo.buttons_count()).size());
            if (look > 0) continue;
            const int before = rig.shown;
            rig.show_page();
            CHECK(rig.shown - before > (logo ? 5 : 0));
        }
        return keys;
    };
    CHECK(presses(-5, 0) == 0);  // pressed and let go during the logo
    CHECK(presses(0, 1) == 0);
    CHECK(presses(0, 8) == 0);   // let go on the page
    CHECK(presses(1, 8) == 0);
    CHECK(presses(1, 8, true) == 0);  // pressed during the fade
    CHECK(presses(0, 8, true) == 0);
    CHECK(presses(3, 8, true) == 1);
    CHECK(presses(3, 8) == 1);   // on the page
}

TEST_MAIN
