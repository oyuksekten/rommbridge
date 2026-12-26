#include "check.hpp"
#include "hold.hpp"

#include <vector>

using probe::HeldButton;
using probe::Hold;

namespace {

constexpr int64_t tenth = 100000;

// Asks every tenth of a second from "from" up to and with "to", and returns the times at which the hold was complete.
std::vector<int64_t> keep(Hold& hold, bool down, int64_t from, int64_t to) {
    std::vector<int64_t> fired;
    for (int64_t now = from; now <= to; now += tenth)
        if (hold.update(down, now)) fired.push_back(now);
    return fired;
}

}  // namespace

TEST(three_seconds_without_a_break) {
    Hold hold;
    CHECK(!hold.update(false, 0));
    CHECK(keep(hold, true, tenth, 31 * tenth - tenth).empty());
    CHECK(hold.update(true, 31 * tenth));  // pressed at 0.1 s
}

TEST(only_once_for_each_press) {
    Hold hold;
    hold.update(false, 0);
    CHECK(keep(hold, true, tenth, 200 * tenth).size() == 1);
    CHECK(hold.phase() == Hold::Phase::LetGoFirst);
}

TEST(a_button_that_was_down_already_does_not_count) {
    Hold hold;
    CHECK(hold.phase() == Hold::Phase::LetGoFirst);
    CHECK(keep(hold, true, 0, 100 * tenth).empty());
    CHECK(hold.phase() == Hold::Phase::LetGoFirst);
    CHECK(!hold.update(false, 101 * tenth));
    CHECK(hold.phase() == Hold::Phase::Ready);
    CHECK(keep(hold, true, 102 * tenth, 131 * tenth).empty());
    CHECK(hold.update(true, 132 * tenth));
}

TEST(letting_go_starts_over) {
    Hold hold;
    hold.update(false, 0);
    CHECK(keep(hold, true, tenth, 30 * tenth).empty());
    CHECK(!hold.update(false, 31 * tenth));
    CHECK(hold.phase() == Hold::Phase::Ready);
    CHECK(hold.left() == Hold::needed);
    CHECK(keep(hold, true, 32 * tenth, 61 * tenth).empty());
    CHECK(hold.update(true, 62 * tenth));
}

// The button may have been let go while nobody asked.
TEST(a_gap_between_two_looks_starts_over) {
    Hold hold;
    hold.update(false, 0);
    CHECK(!hold.update(true, tenth));
    CHECK(!hold.update(true, 50 * tenth));
    CHECK(hold.left() == Hold::needed);
    CHECK(keep(hold, true, 51 * tenth, 79 * tenth).empty());
    CHECK(hold.update(true, 80 * tenth));
}

TEST(a_clock_that_goes_back_starts_over) {
    Hold hold;
    hold.update(false, 100 * tenth);
    CHECK(keep(hold, true, 101 * tenth, 120 * tenth).empty());
    CHECK(!hold.update(true, 10 * tenth));
    CHECK(hold.left() == Hold::needed);
}

TEST(the_count_goes_down) {
    Hold hold;
    CHECK(hold.left() == Hold::needed);
    hold.update(false, 0);
    CHECK(hold.left() == Hold::needed);
    keep(hold, true, tenth, 11 * tenth);
    CHECK(hold.phase() == Hold::Phase::Holding);
    CHECK(hold.left() == 2000000);
    keep(hold, true, 12 * tenth, 30 * tenth);
    CHECK(hold.left() == tenth);
}

TEST(a_press_counts_after_a_report_of_letting_go) {
    HeldButton button;
    CHECK(!button.down());
    button.report(0, true);  // down since before the app looked
    CHECK(!button.down());
    button.report(0, false);
    CHECK(!button.down());
    button.report(0, true);
    CHECK(button.down());
    button.report(0, true);
    CHECK(button.down());
    button.report(0, false);
    CHECK(!button.down());
}

TEST(a_press_from_before_the_menu_is_forgotten) {
    HeldButton button;
    button.report(0, false);
    button.report(0, true);
    button.forget_all();
    CHECK(!button.down());
    button.report(0, true);
    CHECK(!button.down());
    button.report(0, false);
    button.report(0, true);
    CHECK(button.down());
}

TEST(a_controller_that_went_away_is_forgotten) {
    HeldButton button;
    button.report(0, false);
    button.report(0, true);
    button.forget(0);
    CHECK(!button.down());
    button.report(0, true);
    CHECK(!button.down());
}

TEST(controllers_are_apart) {
    HeldButton button;
    button.report(1, false);
    button.report(1, true);
    button.report(0, false);
    CHECK(button.down());
    button.forget(0);
    CHECK(button.down());
    button.report(0, true);  // never let go
    button.report(1, false);
    CHECK(!button.down());
    button.forget(HeldButton::ports);  // no such controller
    button.report(HeldButton::ports, false);
    button.report(HeldButton::ports, true);
    CHECK(!button.down());
}

// A controller reports only changes, so Cross stays down here without one.
TEST(the_menu_starts_the_hold_over) {
    Hold hold;
    HeldButton button;
    button.report(0, false);
    hold.update(button.down(), 0);
    button.report(0, true);
    CHECK(keep(hold, button.down(), tenth, 25 * tenth).empty());
    button.forget_all();  // the menu opens, and Cross is let go in there without a report
    CHECK(keep(hold, button.down(), 26 * tenth, 100 * tenth).empty());
    CHECK(hold.phase() == Hold::Phase::Ready);
    button.report(0, false);
    button.report(0, true);
    CHECK(keep(hold, button.down(), 101 * tenth, 130 * tenth).empty());
    CHECK(hold.update(button.down(), 131 * tenth));
}

TEST_MAIN
