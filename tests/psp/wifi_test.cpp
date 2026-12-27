#include "wifi.hpp"

#include "check.hpp"

#include <atomic>
#include <chrono>
#include <thread>

namespace {

using Do = Joiner::Do;
using Link = Radio::Link;
using Trouble = Joiner::Trouble;

// A PSP that joins after some time, or never.
struct Air {
    Joiner joiner;
    Radio radio;
    int64_t now = 5'000'000;
    bool mayStart = true, works = true;
    int64_t takes = 7000, leaves = 400;
    int joins = 0, left = 0;
    int64_t joining = -1, leaving = -1, lastJoin = 0;

    explicit Air(bool chosen = true) { joiner.chosen(chosen); }
    void step() {
        if (joining >= 0 && now - joining >= takes) {
            radio.link = works ? Link::Up : Link::None;
            joining = -1;
        }
        if (leaving >= 0 && now - leaving >= leaves) {
            radio.link = Link::None;
            leaving = -1;
        }
        const Do what = joiner.step(now, radio, mayStart);
        if (what == Do::Join) {
            CHECK(radio.link == Link::None && joining < 0);  // never two at once
            radio.link = Link::Busy;
            joining = lastJoin = now;
            ++joins;
        }
        if (what == Do::Leave) {
            joining = -1;
            if (radio.link != Link::None) leaving = now;
            ++left;
        }
        now += 100;
    }
    void run(int64_t milliseconds) {
        for (const int64_t end = now + milliseconds; now < end;) step();
    }
};

}  // namespace

TEST(joins_at_the_start_and_stays) {
    Air air;
    CHECK(!air.joiner.online() && air.joiner.shown() == layout::Wifi::Joining && !air.joiner.came_online());
    air.run(8000);
    CHECK(air.joiner.online() && air.joiner.shown() == layout::Wifi::On && air.joiner.trouble() == Trouble::None);
    CHECK(air.joiner.came_online() && !air.joiner.came_online());
    air.run(3'600'000);
    CHECK(air.joins == 1 && air.left == 0 && !air.joiner.came_online());
}

TEST(joins_nothing_without_a_connection_or_with_the_switch_off) {
    Air air(false);
    air.run(60'000);
    CHECK(air.joins == 0 && air.joiner.trouble() == Trouble::NothingChosen && air.joiner.shown() == layout::Wifi::Off);
    air.joiner.chosen(true);
    air.radio.switchOn = false;
    air.run(60'000);
    CHECK(air.joins == 0 && air.joiner.trouble() == Trouble::SwitchOff && air.joiner.shown() == layout::Wifi::Off);
    air.radio.switchOn = true;
    air.run(8000);
    CHECK(air.joiner.online());
}

TEST(tries_for_ever_with_longer_pauses) {
    Air air;
    air.works = false;
    air.run(1000);
    CHECK(air.joiner.trouble() == Trouble::None);
    air.run(7000);
    CHECK(air.joiner.trouble() == Trouble::Failed && air.joiner.shown() == layout::Wifi::Joining);
    air.run(3'600'000);
    CHECK(air.joins > 45 && air.joins < 65);  // about once a minute in the end
    air.works = true;
    air.run(80'000);
    CHECK(air.joiner.online() && air.joiner.came_online() && air.joiner.trouble() == Trouble::None);
}

TEST(an_attempt_that_never_ends_is_given_up) {
    Air air;
    air.takes = INT64_MAX;
    air.run(longestAttempt);
    CHECK(air.left == 0);
    air.run(500);
    CHECK(air.left == 1 && air.joiner.trouble() == Trouble::Failed);
    air.run(5000);
    CHECK(air.joins == 2);
}

TEST(an_attempt_that_the_psp_refuses) {
    Joiner joiner;
    joiner.chosen(true);
    CHECK(joiner.step(0, {}, true) == Do::Join);
    joiner.refused();
    CHECK(joiner.step(100, {}, true) == Do::Leave && joiner.trouble() == Trouble::Failed);
    CHECK(joiner.step(200, {}, true) == Do::Nothing && joiner.step(3000, {}, true) == Do::Join);
}

TEST(joins_again_at_once_when_it_is_lost) {
    Air air;
    air.run(10'000);
    air.joiner.came_online();
    air.radio.link = Link::None;
    air.step();
    CHECK(!air.joiner.online() && air.joiner.shown() == layout::Wifi::Joining);
    air.run(8000);
    CHECK(air.joins == 2 && air.joiner.online() && air.joiner.came_online());
}

TEST(starts_nothing_while_it_may_not) {
    Air air;
    air.run(2000);
    air.mayStart = false;
    air.run(8000);  // what has begun goes on, because Wi-Fi in the last moment still counts
    CHECK(air.joins == 1 && air.joiner.online());
    air.joiner.slept();
    CHECK(!air.joiner.online());
    air.run(60'000);
    CHECK(air.joins == 1 && air.radio.link == Link::None && !air.joiner.online());
    air.mayStart = true;
    air.run(8000);
    CHECK(air.joins == 2 && air.joiner.online());
}

// The PSP can say for a moment that it is still joined.
TEST(after_sleep_it_joins_anew) {
    for (const int64_t when : {2000, 7500, 20'000}) {
        Air air;
        air.run(when);
        air.radio.link = Link::Up;
        air.joining = -1;
        const int before = air.joins;
        air.joiner.slept();
        CHECK(!air.joiner.online() && !air.joiner.came_online());
        air.step();
        CHECK(!air.joiner.online());
        air.run(9000);
        CHECK(air.joins == before + 1 && air.joiner.online() && air.joiner.came_online());
    }
}

TEST(makes_way_for_the_psps_window) {
    for (const int64_t before : {0, 3000, 20'000}) {
        Air air;
        air.run(before);
        const int joins = air.joins;
        air.joiner.make_way();
        CHECK(!air.joiner.way_is_clear() && !air.joiner.online());
        air.step();
        CHECK(air.left == 1);
        air.run(4000);
        CHECK(air.joiner.way_is_clear() && air.radio.link == Link::None);
        air.run(300'000);
        CHECK(air.joins == joins && air.left == 1);
        air.joiner.came_online();
        air.radio.link = Link::Up;  // by the window
        air.joiner.window_closed(true);
        CHECK(air.joiner.online() && air.joiner.came_online());
        air.run(10'000);
        CHECK(air.joins == joins && air.joiner.online());

        air.joiner.make_way();
        air.run(4000);
        CHECK(air.joiner.way_is_clear());
        air.joiner.window_closed(false);  // the player has chosen nothing: the one from before
        air.run(8000);
        CHECK(air.joins == joins + 1 && air.joiner.online());
    }
}

TEST(sleep_does_not_end_the_window) {
    Air air;
    air.run(10'000);
    air.joiner.make_way();
    air.run(1000);
    air.joiner.slept();
    air.run(10'000);
    CHECK(air.joiner.way_is_clear() && air.joins == 1);
}

namespace {

// The Downloads thread asks: `during` is called for each 100 ms that it waits. Returns how long it waited.
int64_t rejoin(Air& air, const std::function<void(int64_t)>& during = [](int64_t) {}) {
    int64_t waited = 0;
    air.joiner.rejoin([&] {
        during(waited);
        air.step();
        waited += 100;
    });
    return waited;
}

}  // namespace

TEST(leaves_and_joins_again_when_it_is_asked) {
    Air air;
    air.run(10'000);
    const int64_t waited = rejoin(air);
    CHECK(air.joins == 2 && air.left == 1 && air.joiner.online() && waited > 7000 && waited < 9000);
    air.works = false;
    CHECK(rejoin(air) < 9000 && air.joins == 3 && !air.joiner.online());  // one attempt is enough
}

TEST(an_attempt_on_its_way_is_as_good_as_another) {
    Air air;
    air.run(3000);
    CHECK(rejoin(air) <= 4500 && air.joins == 1 && air.left == 0 && air.joiner.online());
}

TEST(asked_during_a_long_pause) {
    Air air;
    air.works = false;
    air.run(600'000);
    while (air.joining >= 0) air.step();
    air.run(2000);
    air.works = true;
    CHECK(rejoin(air) < 9000 && air.joiner.online());
}

TEST(waits_for_nothing_when_there_is_nothing_to_join) {
    Air none(false);
    CHECK(rejoin(none) < 1000);
    Air off;
    off.radio.switchOn = false;
    CHECK(rejoin(off) < 1000);
}

TEST(the_wait_ends_early_and_the_next_one_does_not) {
    Air air;
    air.run(10'000);
    CHECK(rejoin(air, [&](int64_t waited) { air.joiner.let_go(waited >= 1000); }) == 1100);
    CHECK(rejoin(air) == 0);
    air.joiner.let_go(false);
    air.run(20'000);
    CHECK(rejoin(air) > 7000 && air.joiner.online());
}

TEST(the_wait_has_a_limit) {
    Air air;
    air.run(10'000);
    air.joiner.make_way();  // the player leaves the window open
    CHECK(rejoin(air) == longestRejoin);
    air.joiner.window_closed(true);
    air.radio.link = Link::Up;
    air.run(1000);
    CHECK(air.joins == 1);  // no longer needed
}

TEST(asked_from_another_thread) {
    Air air;
    air.takes = 300;
    std::atomic<bool> ended = false;
    std::thread downloads([&] {
        for (int i = 0; i < 20; ++i) air.joiner.rejoin([] { std::this_thread::sleep_for(std::chrono::microseconds(50)); });
        ended = true;
    });
    for (int i = 0; !ended && i < 10'000'000; ++i) {
        air.joiner.let_go(i % 50 == 49);
        air.step();
    }
    downloads.join();
    air.joiner.let_go(false);
    air.run(10'000);
    CHECK(air.joiner.online());
}

TEST(finds_the_connection_that_was_joined) {
    const std::vector<Connection> saved = {{1, "Home", "one"}, {3, "Home", "two"}, {4, "Phone", "three"}};
    CHECK(find_connection(saved, "Home", "two") == 3 && find_connection(saved, "Phone", "three") == 4);
    CHECK(find_connection(saved, "Phone", "") == 4);
    CHECK(find_connection(saved, "Home", "") == 0 && find_connection(saved, "Other", "one") == 0 && find_connection({}, "", "") == 0);
}

TEST(the_file_with_the_choice) {
    for (int id = 1; id <= 10; ++id) CHECK(connection_in(connection_file(id)) == id);
    for (const char* bad : {"", "\n", "0", "11", "1 ", "x", "-1", "1\n2", "100"}) CHECK(connection_in(bad) == 0);
    CHECK(connection_in("3\r\n") == 3);
}

TEST_MAIN
