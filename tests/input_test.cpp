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

TEST(pages_repeat_and_letters_do_not) {
    Buttons buttons(false);
    CHECK(buttons.press(PadL1, 0, true) == Keys{Key::Previous});
    CHECK(buttons.press(PadL1 | PadR1, 10, true) == Keys{Key::Next});
    CHECK(buttons.press(PadL2, 20, true) == Keys{Key::PreviousLetter});
    CHECK(buttons.press(PadL2 | PadR2, 30, true) == Keys{Key::NextLetter});
    for (int ms = 40; ms <= 1000; ms += 10) CHECK(buttons.press(PadL2 | PadR2, ms, true).empty());
    int pages = 0;
    for (int ms = 1010; ms <= 2010; ms += 10)
        for (const Key key : buttons.press(PadR1 | PadR2, ms, true)) pages += key == Key::Next;
    CHECK(pages == 1 + 7);
}

TEST(the_select_button_changes_the_view_once) {
    Buttons buttons(false);
    CHECK(buttons.press(PadSelect, 0, true) == Keys{Key::ChangeView});
    for (int ms = 10; ms <= 1500; ms += 10) CHECK(buttons.press(PadSelect, ms, true).empty());
    CHECK(PadSelect > PadR2 && (PadSelect & (PadR2 | PadL2 | PadStart | PadSquare)) == 0);
}

TEST(r3_sorts_once) {
    Buttons buttons(false);
    CHECK(buttons.press(PadR3, 0, true) == Keys{Key::Sort});
    for (int ms = 10; ms <= 1500; ms += 10) CHECK(buttons.press(PadR3, ms, true).empty());
    CHECK(PadR3 > PadSelect && (PadR3 & (PadSelect | PadR1 | PadR2)) == 0);
}

TEST(skipped_frames_are_told_once_a_minute) {
    SkippedFrames skipped;
    std::vector<int> told;
    bool room = true;
    const auto tell = [&](int count) {
        if (room) told.push_back(count);
        return room;
    };
    skipped.tell(1000, tell);
    CHECK(told.empty());
    for (int ms = 1000; ms < 61'000; ms += 1000) {
        skipped.add();
        skipped.tell(ms, tell);
    }
    CHECK(told == std::vector{1});
    // The log had no memory for it either: the next time then.
    room = false;
    skipped.tell(61'000, tell);
    room = true;
    skipped.tell(61'020, tell);
    CHECK((told == std::vector{1, 59}));
    skipped.tell(200'000, tell);
    CHECK(told.size() == 2);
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

// So that a question knows that nobody pressed it again.
TEST(a_repeat_is_told_from_a_press) {
    Buttons buttons(false);
    CHECK(buttons.press(PadDown, 0, true) == Keys{Key::Down} && !buttons.repeated(Key::Down));
    int repeats = 0;
    for (int ms = 10; ms <= 1000; ms += 10)
        for (const Key key : buttons.press(PadDown, ms, true)) {
            CHECK(buttons.repeated(key));
            ++repeats;
        }
    CHECK(repeats == 7);
    // A real press beside a held one.
    std::vector<Key> keys;
    for (int ms = 1010; keys.size() < 2 && ms < 1200; ms += 90) keys = buttons.press(ms > 1010 ? PadDown | PadCross : 0u + PadDown, ms, true);
    CHECK((keys == Keys{Key::Down, Key::Ok}) && buttons.repeated(Key::Down) && !buttons.repeated(Key::Ok));
    CHECK(buttons.press(0, 1300, true).empty() && !buttons.repeated(Key::Down));
    CHECK(buttons.press(PadDown, 1310, true) == Keys{Key::Down} && !buttons.repeated(Key::Down));
    for (const auto& [button, key] : {std::pair{PadUp, Key::Up}, {PadLeft, Key::Left}, {PadRight, Key::Right}, {PadL1, Key::Previous}, {PadR1, Key::Next}}) {
        Buttons one(false);
        CHECK(one.press(button, 0, true) == Keys{key} && !one.repeated(key));
        CHECK(one.press(button, 500, true) == Keys{key} && one.repeated(key));
    }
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

// After the PS3's keyboard or menu, the pad may report the button that closed it only later.
TEST(first_report_after_not_listening) {
    Buttons buttons(false);
    CHECK(buttons.press(0, 0, false, false).empty());
    CHECK(buttons.press(0, 20, true, false).empty());
    CHECK(buttons.press(PadCross, 40, true, true).empty());
    CHECK(buttons.press(PadCross, 60, true, false).empty() && buttons.press(PadCross | PadDown, 80, true, true) == Keys{Key::Down});
    CHECK(buttons.press(0, 100, true, true).empty());
    CHECK(buttons.press(PadCross, 120, true, true) == Keys{Key::Ok});
}

// A pad that nobody touches reports nothing, so a press long after the menu closed is a real one.
TEST(first_press_long_after_not_listening_counts) {
    Buttons buttons(false);
    buttons.press(0, 0, false, false);
    buttons.press(0, 20, true, false);
    CHECK(buttons.press(PadCross, 900, true, true) == Keys{Key::Ok});
}

// As the logo ends: what is held then was pressed before anybody saw the page.
TEST(a_button_held_as_the_page_appears_does_nothing) {
    Buttons buttons(false);
    for (int ms = 0; ms <= 40; ms += 20) {  // before the page, and once after it
        buttons.ignore_held();
        CHECK(buttons.press(PadCross | PadDown, ms, true).empty());
    }
    for (int ms = 60; ms <= 3000; ms += 20) CHECK(buttons.press(PadCross | PadDown, ms, true, ms % 100 == 0).empty());  // no repeat either
    // Each one counts again as soon as it was let go.
    CHECK(buttons.press(PadDown, 3020, true).empty());
    CHECK(buttons.press(PadCross | PadDown, 3040, true) == Keys{Key::Ok});
    CHECK(buttons.press(PadCross, 3060, true).empty());
    CHECK(buttons.press(PadCross | PadDown, 3080, true) == Keys{Key::Down});
    CHECK(buttons.press(PadCross | PadDown, 3500, true) == Keys{Key::Down});
}

TEST(the_first_real_press_on_the_page_counts_at_once) {
    Buttons buttons(false);
    buttons.ignore_held();
    CHECK(buttons.press(0, 0, true, false).empty());
    CHECK(buttons.press(PadCross, 20, true, true) == Keys{Key::Ok});
    Buttons other(false);  // also beside one that is still held
    other.ignore_held();
    CHECK(other.press(PadUp, 0, true).empty());
    CHECK(other.press(PadUp | PadCross, 20, true) == Keys{Key::Ok});
}

TEST(keyboard_belongs_to_one_request) {
    const std::optional<rb::Keyboard> search = rb::Keyboard{"Search", ""}, address = rb::Keyboard{"Address", ""};
    KeyboardRequest request;
    request.opened(*search);
    CHECK(request.wanted(search) && request.wanted(search));
    CHECK(!request.wanted(address) && !request.wanted(search));  // once it is over it stays over
    request.opened(*search);
    CHECK(request.wanted(search) && !request.wanted({}) && !request.wanted(search));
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

    // It comes during a call that finds nothing.
    stop = false;
    calls = 0;
    work_until_stopped([&] { return ++calls, stop = true, false; }, [&] { return stop; }, [] {});
    CHECK(calls == 2);
}

TEST_MAIN
