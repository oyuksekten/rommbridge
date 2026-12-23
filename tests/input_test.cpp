#include "check.hpp"
#include "input.hpp"

using rb::Key;
using Keys = std::vector<Key>;

TEST(each_button_once) {
    Buttons buttons(false);
    CHECK(buttons.press(PadCross, 0, true) == Keys{Key::Ok});
    CHECK(buttons.press(PadCross, 5000, true).empty());
    CHECK(buttons.press(PadCross | PadCircle, 5010, true) == Keys{Key::Back});
    CHECK(buttons.press(0, 5020, true).empty());
    CHECK((buttons.press(PadSquare | PadTriangle | PadStart, 5030, true) == Keys{Key::Select, Key::Search, Key::Downloads}));
}

TEST(circle_can_mean_ok) {
    Buttons buttons(true);
    CHECK(buttons.press(PadCircle, 0, true) == Keys{Key::Ok});
    CHECK(buttons.press(PadCross, 10, true) == Keys{Key::Back});
}

TEST(arrows_repeat) {
    Buttons buttons(false);
    int down = 0;
    for (int ms = 1000; ms <= 2000; ms += 10)
        for (const Key key : buttons.press(PadDown, ms, true)) down += key == Key::Down;
    CHECK(down == 1 + 7);  // at once, after 400 ms and then each 90 ms
    CHECK(buttons.press(PadUp, 2010, true) == Keys{Key::Up});
    CHECK(buttons.press(PadUp, 2300, true).empty());
    CHECK(buttons.press(PadUp, 2420, true) == Keys{Key::Up});
}

TEST(a_long_frame_gives_one_repeat) {
    Buttons buttons(false);
    buttons.press(PadDown, 0, true);
    CHECK(buttons.press(PadDown, 5000, true).size() == 1);
}

TEST(not_listening) {
    Buttons buttons(false);
    CHECK(buttons.press(PadCross | PadDown, 0, false).empty());
    CHECK(buttons.press(PadCross | PadDown, 10, true).empty());    // it closed the menu
    CHECK(buttons.press(PadCross | PadDown, 2000, true).empty());  // and doesn't repeat
    CHECK(buttons.press(0, 2010, true).empty());
    CHECK((buttons.press(PadCross | PadDown, 2020, true) == Keys{Key::Down, Key::Ok}));
}

TEST(stick) {
    CHECK(stick_arrow(128, 128) == 0 && stick_arrow(90, 160) == 0);
    CHECK(stick_arrow(0, 100) == PadLeft && stick_arrow(255, 160) == PadRight);
    CHECK(stick_arrow(60, 0) == PadUp && stick_arrow(190, 255) == PadDown);
}

TEST(network_back_only_after_it_was_away) {
    NetworkWatch watch;
    CHECK(!watch.is_back(true) && !watch.is_back(true));
    CHECK(!watch.is_back(false) && !watch.is_back(false));
    CHECK(watch.is_back(true) && !watch.is_back(true));
}

// App finishes a disconnect in the first call after stop, even when that comes right after a call without work.
TEST(threads_work_once_more_after_stop) {
    bool stop = false;
    int calls = 0, waits = 0, afterStop = 0;
    work_until_stopped(
        [&] {
            ++calls;
            afterStop += stop;
            return calls <= 3;
        },
        [&] { return stop; },
        [&] {
            if (++waits == 2) stop = true;
        });
    CHECK(waits == 2 && afterStop == 1);

    int left = 3;
    work_until_stopped([&] { return --left > 0; }, [] { return true; }, [] { CHECK(false); });
    CHECK(left == 0);
}

TEST_MAIN
