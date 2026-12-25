#include "check.hpp"
#include "overlay.hpp"

#include <deque>
#include <map>
#include <string>
#include <utility>

namespace {

// The PS3 with the app's main loop: a flip happens at the next refresh of the TV, a drawing takes six of them, and the system
// spoils the picture that is on the screen at every refresh while it draws.
struct Console {
    static constexpr int64_t refresh = 17;

    struct Buffer {
        int picture = -1;
        bool spoiled = false;
    };
    std::array<Buffer, 2> buffers;
    int back = 0, screen = 1;
    std::deque<int> queue;     // the flips that the RSX was told to make. It makes one at a refresh, in this order,
    int64_t heldUntil = 0;     // but none before this time
    bool flipCame = true;      // the console's flip status. It doesn't say which flip came
    int64_t time = 1000;

    Overlay overlay;
    Pictures pictures;
    OverlayWatch watch;
    bool menu = false, systemDraws = false;  // spoil the screen, whatever the app was told
    bool keyboard = false, changed = true, giveUp = false;
    int canvas = 0;
    std::optional<Look> look;

    int waits = 0, flipped = 0, drawn = 0, copies = 0, readBack = 0, lost = 0, ontoScreen = 0;
    size_t mostQueued = 0;
    int64_t lastSpoiled = 0;  // when a spoiled picture was last on the screen
    std::vector<std::pair<std::string, long long>> log;

    void next_refresh() {
        if (!queue.empty() && time >= heldUntil) {
            screen = queue.front();
            queue.pop_front();
            flipCame = true;
        }
        if (menu || systemDraws) buffers[static_cast<size_t>(screen)].spoiled = true;
        if (buffers[static_cast<size_t>(screen)].spoiled) lastSpoiled = time;
        time += refresh;
    }

    // What Pictures needs
    bool wait() {
        ++waits;
        for (int i = 0; !flipCame && i * refresh < flipMilliseconds; ++i) next_refresh();
        return std::exchange(flipCame, false);
    }
    void copy(Copy what) {
        Buffer& to = buffers[static_cast<size_t>(back)];
        look = Look{to.spoiled ? 64 : 0, 0, 0};
        if (what == Copy::None) return;
        if (back == screen) ++ontoScreen;
        if (what == Copy::Canvas) to = {canvas, false};
        if (what == Copy::Shown) to = buffers[static_cast<size_t>(back ^ 1)];
        ++(what == Copy::Canvas ? copies : readBack);
    }
    void flip() {
        ++flipped;
        queue.push_back(back);
        mostQueued = std::max(mostQueued, queue.size());
        back ^= 1;
    }

    void set_menu(bool open) {
        menu = open;
        overlay.menu(open, time);
    }
    void set_draws(bool draws) {
        systemDraws = draws;
        overlay.system_draws(draws, time);
    }

    void frame() {
        const bool renews = overlay.renews(time) || pictures.owes();
        const bool draws = changed && overlay.may_draw(time, keyboard);
        if (draws) {
            pictures.drawing();
            canvas = -2;  // half a picture
            for (int i = 0; i < 6; ++i) next_refresh();
            if (!giveUp) {
                canvas = ++drawn;
                pictures.drawn();
                changed = false;
            }
        }
        const bool isNew = pictures.fresh();
        if (!pictures.flip(renews, *this)) {
            ++lost;
            return;
        }
        watch.flipped({time, isNew, renews ? look : std::nullopt, 900}, overlay, renews,
                      [this](const char* what, long long value) { log.emplace_back(what, value); });
    }
    void run(int64_t milliseconds) {
        for (const int64_t end = time + milliseconds; time < end;) frame();
    }
    void start() {
        run(2000);
        copies = ontoScreen = waits = flipped = 0;
    }
    int count(const std::string& what) const {
        return static_cast<int>(std::ranges::count_if(log, [&](const auto& line) { return line.first == what; }));
    }
    long long value(const std::string& what) const {  // the last one
        long long found = -99;
        for (const auto& [name, number] : log)
            if (name == what) found = number;
        return found;
    }
};

const std::string changedLine = "overlay, changed pixels of 64:";
const std::string lastLine = "overlay closed, last changed pixels after ms, -1 is none:";
const std::string newLine = "overlay closed, first new picture after ms:";

}  // namespace

TEST(idle_app_copies_a_new_picture_twice_and_no_more) {
    Console console;
    console.run(5000);
    CHECK(console.drawn == 1 && console.copies == 2 && console.readBack == 0);
    console.changed = true;
    console.run(5000);
    CHECK(console.drawn == 2 && console.copies == 4);
    CHECK(console.log.empty());
}

TEST(waits_once_for_each_flip_and_never_copies_onto_the_screen) {
    Console console;
    console.start();
    for (int i = 0; i < 20; ++i) {
        console.changed = true;
        console.run(300);
    }
    console.set_menu(true);
    console.run(3000);
    console.set_menu(false);
    console.run(3000);
    CHECK(console.waits == console.flipped);
    CHECK(console.ontoScreen == 0);
    CHECK(console.lost == 0 && console.mostQueued == 1);
}

TEST(a_late_flip_leaves_the_shown_picture_alone) {
    for (const int64_t late : {300, 900}) {
        for (const bool changes : {false, true}) {
            Console console;
            console.start();
            console.set_menu(true);
            console.run(1000);
            const auto hold = [&] {
                console.heldUntil = console.time + late;
                console.changed = changes;
                console.run(2000);
                CHECK(console.ontoScreen == 0 && console.mostQueued == 1);
            };
            hold();
            CHECK(console.lost == late / flipMilliseconds);
            CHECK(console.log.empty());  // nothing while covered
            console.set_menu(false);  // and once more, over the 500 ms after it
            hold();
            CHECK(console.lost > late / flipMilliseconds && console.lost <= 2 * (late / flipMilliseconds));
            console.run(1000);
            CHECK(console.count(lastLine) == 1 && console.count(changedLine) == 1);
            CHECK(console.value("overlay, longest time between flips in ms:") >= late);
            if (late > renewMilliseconds) {  // the log has what the late flip left behind
                CHECK(console.value(changedLine) == 64 && console.value(lastLine) >= late);
            }
            CHECK(console.count(newLine) == (changes ? 1 : 0));
            CHECK(console.drawn == (changes ? 2 : 1));
            CHECK(!console.buffers[0].spoiled && !console.buffers[1].spoiled);
            CHECK(console.buffers[0].picture == console.drawn && console.buffers[1].picture == console.drawn);
            const int copies = console.copies;
            console.run(1000);
            CHECK(console.copies == copies);
        }
    }
}

TEST(a_new_picture_that_had_to_wait_for_a_late_flip) {
    Console console;
    console.start();
    console.set_menu(true);
    console.run(200);
    console.set_menu(false);
    const int64_t closed = console.time;
    console.run(renewMilliseconds + 50);
    console.heldUntil = console.time + 700;
    console.changed = true;
    console.run(400);
    CHECK(console.drawn == 2 && console.lost > 0 && console.count(newLine) == 0);
    console.run(1000);
    CHECK(console.count(newLine) == 1 && console.value(newLine) >= renewMilliseconds + 750);
    CHECK(console.value(newLine) <= console.time - closed);
    CHECK(console.buffers[0].picture == 2 && console.buffers[1].picture == 2);

    // Another drawing begins before it was shown, and is given up: the one before both of them stays.
    console.heldUntil = console.time + 700;
    console.changed = true;
    console.run(400);
    CHECK(console.drawn == 3);
    console.changed = console.giveUp = true;
    console.run(2000);
    CHECK(console.buffers[0].picture == 2 && console.buffers[1].picture == 2 && console.ontoScreen == 0);
}

TEST(the_picture_is_whole_again_soon_after_any_overlay) {
    for (const int64_t length : {50, 500, 7000, 20000}) {
        for (const bool changes : {false, true}) {
            Console console;
            console.start();
            console.set_menu(true);
            console.set_draws(true);
            console.changed = changes;
            console.run(length);
            CHECK(console.drawn == 1);
            console.set_draws(false);
            console.set_menu(false);
            const int64_t closed = console.time;
            console.run(renewMilliseconds - 50);
            CHECK(console.drawn == 1);
            console.run(1000);
            CHECK(console.lastSpoiled <= closed + 3 * Console::refresh);
            CHECK(console.drawn == (changes ? 2 : 1));
            CHECK(!console.buffers[0].spoiled && !console.buffers[1].spoiled);
        }
    }
}

TEST(each_flip_is_renewed_until_500_ms_after_the_overlay) {
    Console console;
    console.start();
    console.set_menu(true);
    console.run(2000);
    CHECK(console.copies == console.flipped);
    console.set_menu(false);
    console.run(renewMilliseconds);
    CHECK(console.copies == console.flipped);
    const int copies = console.copies;
    console.run(3000);
    CHECK(console.copies == copies);
}

TEST(a_second_overlay_within_the_500_ms) {
    Overlay overlay;
    overlay.menu(true, 1000);
    overlay.menu(false, 2000);
    CHECK(overlay.renews(2499) && !overlay.renews(2500));
    overlay.menu(true, 2300);
    CHECK(overlay.renews(9000) && !overlay.may_draw(9000, false));
    overlay.menu(false, 9000);
    CHECK(overlay.renews(9499) && !overlay.may_draw(9499, false));
    CHECK(!overlay.renews(9500) && overlay.may_draw(9500, false));
}

TEST(drawing_without_the_menu_and_the_other_way_round) {
    Overlay draws;
    CHECK(!draws.renews(0) && draws.may_draw(0, false));
    draws.system_draws(true, 1000);
    CHECK(draws.open() && draws.renews(5000) && !draws.may_draw(5000, false));
    draws.system_draws(false, 6000);
    CHECK(!draws.open() && draws.renews(6499) && !draws.renews(6500));

    Overlay menu;
    menu.menu(true, 1000);
    CHECK(menu.open() && menu.renews(5000));
    menu.menu(false, 6000);
    CHECK(!menu.open() && menu.renews(6499) && !menu.renews(6500));

    // The time counts from the end of the last of the two.
    Overlay both;
    both.menu(true, 1000);
    both.system_draws(true, 1100);
    both.menu(false, 2000);
    CHECK(both.open() && both.renews(8000));
    both.system_draws(false, 9000);
    CHECK(both.closed() == 9000 && both.renews(9499) && !both.renews(9500));

    // An end without a beginning
    Overlay end;
    end.menu(false, 1000);
    end.system_draws(false, 1000);
    CHECK(!end.renews(1001) && end.may_draw(1001, false));
}

TEST(the_keyboard_alone_changes_nothing_but_the_drawing) {
    Console console;
    console.start();
    console.keyboard = true;
    console.changed = true;
    console.run(5000);
    CHECK(console.drawn == 1 && console.copies == 0);
    console.keyboard = false;
    console.frame();
    CHECK(console.drawn == 2);
    CHECK(console.log.empty());

    Overlay overlay;
    overlay.system_draws(true, 1000);
    overlay.system_draws(false, 2000);
    CHECK(!overlay.may_draw(3000, true) && overlay.may_draw(3000, false));
}

TEST(quit_during_the_overlay) {
    // The quit loop only shows the last picture again. It has to stay whole, with the menu open as well as after it.
    Console console;
    console.start();
    console.set_menu(true);
    console.run(1000);
    console.changed = false;
    console.run(1000);
    CHECK(console.copies == console.flipped && console.drawn == 1);
    console.set_menu(false);
    const int64_t closed = console.time;
    console.run(300);
    CHECK(console.lastSpoiled <= closed + 3 * Console::refresh);
}

TEST(a_drawing_that_was_given_up_is_never_shown) {
    Console console;
    console.start();
    console.changed = true;
    console.frame();  // the other buffer is old now
    console.changed = console.giveUp = true;
    console.run(1000);
    CHECK(console.readBack == 1);
    const int copies = console.copies;
    console.set_menu(true);
    console.run(1000);
    CHECK(console.copies == copies && console.readBack == 1);
    CHECK(console.buffers[0].picture == 2 && console.buffers[1].picture == 2);
    console.set_menu(false);
    console.giveUp = false;
    console.run(1000);
    CHECK(console.buffers[0].picture == 3 && console.buffers[1].picture == 3);
    CHECK(!console.buffers[0].spoiled && !console.buffers[1].spoiled);
}

TEST(a_flip_that_never_comes_does_not_hang) {
    Console console;
    console.start();
    console.heldUntil = INT64_MAX;
    const int flipped = console.flipped, copies = console.copies;
    const int64_t start = console.time;
    for (int i = 0; i < 5; ++i) console.frame();
    CHECK(console.lost == 5);
    CHECK(console.time - start <= 5 * (flipMilliseconds + 2 * Console::refresh));
    CHECK(console.flipped == flipped && console.copies == copies && console.mostQueued == 1);
    console.changed = true;  // drawing goes on as well
    console.run(1000);
    console.set_menu(true);
    console.run(1000);
    CHECK(console.drawn == 2 && console.flipped == flipped && console.queue.size() == 1);

    LateFlips lost;
    std::vector<long long> told;
    const auto tell = [&](const char*, long long count) { told.push_back(count); };
    lost.tell(1000, tell);
    CHECK(told.empty());
    lost.add();
    lost.tell(1200, tell);
    lost.add();
    lost.tell(1400, tell);
    lost.add();
    lost.tell(2199, tell);
    CHECK(told == std::vector<long long>{1});
    lost.tell(2200, tell);
    lost.tell(9000, tell);
    CHECK(told == std::vector<long long>{1, 3});
}

TEST(pixels_are_compared_without_their_upper_byte) {
    Pixels put, now;
    put.fill(0xFF204060);  // brightness 64
    now.fill(0x00204060);
    CHECK(look_at(now, put).changed == 0 && look_at(now, put).brightness == 0);
    now[3] = 0;
    now[63] = 0xFF1E1E1E;  // 30
    const Look look = look_at(now, put);
    CHECK(look.changed == 2 && look.brightness == 15 && look.before == 64);
    now.fill(0xFFFFFFFF);
    CHECK(look_at(now, put).changed == 64 && look_at(now, put).brightness == 255);
}

TEST(pixels_are_all_over_the_screen) {
    CHECK(pixel_x(0, 1280) == 80 && pixel_y(0, 720) == 45);
    CHECK(pixel_x(7, 1280) == 1200 && pixel_y(7, 720) == 45);
    CHECK(pixel_x(63, 1280) == 1200 && pixel_y(63, 720) == 675);
}

TEST(log_has_one_group_after_the_overlay) {
    Console console;
    console.start();
    CHECK(console.log.empty());
    console.set_menu(true);
    console.changed = true;
    console.run(5200);
    CHECK(console.log.empty());
    console.set_menu(false);
    console.run(5000);
    CHECK(console.count(changedLine) == 1 && console.value(changedLine) == 64);
    CHECK(console.value("overlay, longest copy in us:") == 900);
    CHECK(console.value("overlay, longest time between flips in ms:") == Console::refresh);
    CHECK(console.count(lastLine) == 1 && console.value(lastLine) >= 0 && console.value(lastLine) <= 3 * Console::refresh);
    CHECK(console.count(newLine) == 1 && console.value(newLine) >= 600 && console.value(newLine) < 700);
    const size_t lines = console.log.size();
    console.changed = true;
    console.run(5000);
    CHECK(console.log.size() == lines);
}

TEST(log_of_a_short_overlay_that_leaves_the_picture_alone) {
    Console console;
    console.start();
    console.overlay.menu(true, console.time);
    console.run(100);
    console.overlay.menu(false, console.time);
    console.run(200);
    console.overlay.menu(true, console.time);  // again, within the 500 ms
    console.run(100);
    console.overlay.menu(false, console.time);
    console.run(3000);
    CHECK(console.count(changedLine) == 1 && console.value(changedLine) == 0);
    CHECK(console.count("overlay, their brightness of 255:") == 0);
    CHECK(console.count(lastLine) == 1 && console.value(lastLine) == -1);
    CHECK(console.count(newLine) == 0);
}

TEST(log_tells_the_worst_flip_and_the_longest_gap) {
    Overlay overlay;
    overlay.menu(true, 1000);
    OverlayWatch watch;
    std::map<std::string, long long> log;
    const auto tell = [&](const char* what, long long value) { log[what] = value; };
    watch.flipped({1000, false, Look{0, 0, 0}, 800}, overlay, true, tell);
    watch.flipped({1700, false, Look{40, 9, 30}, 2500}, overlay, true, tell);
    watch.flipped({1717, false, Look{5, 90, 31}, 900}, overlay, true, tell);
    CHECK(log.empty());
    watch.flipped({9000, false, std::nullopt, 0}, overlay, true, tell);
    CHECK(log.empty());
    overlay.menu(false, 9000);
    watch.flipped({9500, false, std::nullopt, 0}, overlay, false, tell);
    CHECK(log.at(changedLine) == 40);
    CHECK(log.at("overlay, their brightness of 255:") == 9 && log.at("overlay, their brightness before:") == 30);
    CHECK(log.at("overlay, longest time between flips in ms:") == 7283);
    CHECK(log.at("overlay, longest copy in us:") == 2500);
    CHECK(log.at(lastLine) == -1);
}

// One that opened and closed between two flips.
TEST(log_does_not_repeat_what_an_overlay_before_left) {
    Overlay overlay;
    OverlayWatch watch;
    std::vector<std::pair<std::string, long long>> log;
    const auto tell = [&](const char* what, long long value) { log.emplace_back(what, value); };
    overlay.menu(true, 1000);
    overlay.menu(false, 1010);
    watch.flipped({1020, false, Look{64, 0, 0}, 900}, overlay, true, tell);
    watch.flipped({1050, true, Look{0, 0, 0}, 900}, overlay, true, tell);  // after a late flip
    watch.flipped({1600, false, std::nullopt, 0}, overlay, false, tell);
    CHECK(std::ranges::count(log, std::pair<std::string, long long>(lastLine, 10)) == 1);
    CHECK(std::ranges::count(log, std::pair<std::string, long long>(newLine, 40)) == 1);
    log.clear();
    overlay.menu(true, 5000);
    overlay.menu(false, 5010);
    watch.flipped({5020, false, Look{0, 0, 0}, 900}, overlay, true, tell);
    watch.flipped({5600, false, std::nullopt, 0}, overlay, false, tell);
    CHECK(std::ranges::count(log, std::pair<std::string, long long>(lastLine, -1)) == 1);
    CHECK(std::ranges::none_of(log, [](const auto& line) { return line.first == newLine; }));
    watch.flipped({5620, true, std::nullopt, 0}, overlay, false, tell);
    CHECK(log.back() == std::pair<std::string, long long>(newLine, 610));
}

TEST_MAIN
