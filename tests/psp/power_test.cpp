#include "power.hpp"

#include "app_tools_psp.hpp"

namespace {

constexpr char low[] = "Battery is low. Connect the charger.", sleeping[] = "Going to sleep.", joining[] = "Joining Wi-Fi.";

PowerState working(int battery = 80) { return {.battery = battery, .online = true, .working = true}; }
// Calls it each 100 ms up to `to`, and counts how often the PSP was to sleep.
int sleeps(Power& power, PowerState& state, int64_t to) {
    int count = 0;
    for (; state.now < to; state.now += 100) count += power.decide(state).sleep;
    return count;
}

}  // namespace

TEST(a_low_battery_stops_the_downloads) {
    Power power;
    PowerState state = working(15);
    CHECK(power.decide(state) == PowerDecision{.stayAwake = true});
    state.battery = 14;
    CHECK(power.decide(state) == PowerDecision{.hold = low});
    state.battery = 16;  // it says a little more for a moment
    CHECK(power.decide(state).hold == low);
    state.battery = 14;
    state.charger = true;
    CHECK(power.decide(state) == PowerDecision{.stayAwake = true});
    state.charger = false;
    CHECK(power.decide(state).hold == low);
    state.battery = 60;  // another battery
    CHECK(power.decide(state).hold.empty());
}

TEST(an_unknown_battery_stops_nothing) {
    Power power;
    CHECK(power.decide(working(-1)).hold.empty());
}

// Without work there is nothing to stop, and a hold would keep the PSP from sleeping when the queue is done.
TEST(a_low_battery_without_work) {
    Power power;
    PowerState state = {.now = 1, .battery = 5, .online = true};
    CHECK(power.decide(state) == PowerDecision{});
    state.working = true;
    CHECK(power.decide(state).hold == low);
}

TEST(awake_only_while_the_queue_works) {
    Power power;
    PowerState state = working();
    CHECK(power.decide(state).stayAwake);
    state.working = false;
    CHECK(!power.decide(state).stayAwake);
}

TEST(the_power_switch_stops_first_and_joins_afterwards) {
    Power power;
    PowerState state = working();
    state.switched = true;
    CHECK(power.decide(state) == (PowerDecision{.hold = sleeping, .stayAwake = true}));
    state.switched = false;
    state.now = 1000;
    CHECK(power.decide(state) == (PowerDecision{.hold = sleeping, .stayAwake = true}));
    state.holding = true;
    CHECK(power.decide(state) == (PowerDecision{.hold = sleeping, .sleep = true}));
    CHECK(power.decide(state) == (PowerDecision{.hold = sleeping}));  // once
    state.woke = true;
    state.online = false;
    CHECK(power.decide(state) == (PowerDecision{.hold = joining, .join = true, .stayAwake = true}));
    state.woke = false;
    state.now = 60'000;
    CHECK(power.decide(state) == (PowerDecision{.hold = joining, .join = true, .stayAwake = true}));
    state.online = true;
    CHECK(power.decide(state) == (PowerDecision{.networkBack = true, .stayAwake = true}));
    state.holding = false;
    CHECK(power.decide(state) == PowerDecision{.stayAwake = true});
}

TEST(the_wait_for_the_queue_ends) {
    Power power;
    PowerState state = working();
    state.switched = true;
    power.decide(state);
    state.switched = false;
    state.now = longestStop - 1;
    CHECK(!power.decide(state).sleep);
    state.now = longestStop;
    CHECK(power.decide(state).sleep);
}

// Such as when another program of the PSP refuses it.
TEST(a_psp_that_does_not_fall_asleep_goes_on) {
    Power power;
    PowerState state = working();
    state.switched = state.holding = true;
    power.decide(state);
    state.switched = false;
    CHECK(power.decide(state).sleep);
    state.now = longestFalling;
    CHECK(power.decide(state).networkBack && power.decide(state).hold.empty());
}

// The PSP slept without asking, for example by its own timer.
TEST(waking_always_joins_first) {
    Power power;
    PowerState state = working();
    power.decide(state);
    state.woke = true;
    state.online = false;
    CHECK(power.decide(state) == (PowerDecision{.hold = joining, .join = true, .stayAwake = true}));
}

TEST(waking_with_a_low_battery) {
    Power power;
    PowerState state = working(10);
    power.decide(state);
    state.woke = true;
    state.online = false;
    CHECK(power.decide(state) == (PowerDecision{.hold = low, .join = true}));
    state.woke = false;
    state.online = true;
    CHECK(power.decide(state) == (PowerDecision{.hold = low, .networkBack = true}));
}

TEST(sleeps_once_and_only_after_two_quiet_minutes) {
    Power power;
    PowerState state = {.lastButton = 50'000, .battery = 80, .online = true, .shouldSleep = true};
    CHECK(sleeps(power, state, 50'000 + quietTime) == 0);
    CHECK(power.decide(state).hold == sleeping);
    state.shouldSleep = false;  // App says that while it is held
    state.holding = true;
    CHECK(power.decide(state).sleep);
    state.woke = true;
    state.online = false;
    power.decide(state);
    state.woke = false;
    state.online = true;
    CHECK(power.decide(state).networkBack);
    state.holding = false;
    state.shouldSleep = true;  // as before
    CHECK(sleeps(power, state, 3'600'000) == 0 && power.decide(state) == PowerDecision{});

    state.shouldSleep = false;  // something new was downloaded
    power.decide(state);
    state.shouldSleep = true;
    state.holding = true;
    CHECK(sleeps(power, state, 3'700'000) == 1);
}

TEST(a_button_stops_only_the_psps_own_sleep) {
    Power power;
    PowerState state = {.battery = 80, .online = true, .shouldSleep = true};
    power.decide(state);
    state.now = quietTime;
    CHECK(power.decide(state).hold == sleeping);
    state.shouldSleep = false;
    state.now = state.lastButton = quietTime + 100;
    CHECK(power.decide(state) == PowerDecision{});
    state.shouldSleep = true;
    CHECK(sleeps(power, state, 2 * quietTime) == 0);
    state.holding = true;
    CHECK(sleeps(power, state, 3 * quietTime) == 1);  // it hadn't slept, so it does so later

    Power other;
    state = working();
    state.switched = true;
    other.decide(state);
    state.switched = false;
    state.now = state.lastButton = 100;
    CHECK(other.decide(state).hold == sleeping);
}

TEST(a_battery_warning_at_the_end_is_no_new_end) {
    Power power;
    PowerState state = {.battery = 80, .online = true, .holding = true, .shouldSleep = true};
    power.decide(state);
    state.now = quietTime;
    power.decide(state);
    CHECK(power.decide(state).sleep);
    state.woke = true;
    power.decide(state);
    state.woke = false;
    power.decide(state);
    state.working = true;  // for example a game that needed attention is tried again, and held
    state.battery = 10;
    CHECK(power.decide(state).hold == low);
    state.shouldSleep = false;
    power.decide(state);
    state.working = false;
    CHECK(power.decide(state).hold.empty());
    state.shouldSleep = true;
    CHECK(sleeps(power, state, 10 * quietTime) == 0);
}

namespace {

// The PSP sleeps by the switch and is woken: `state` is as after the first call with `woke`.
void sleep_and_wake(Power& power, PowerState& state) {
    state.switched = state.holding = true;
    power.decide(state);
    state.switched = false;
    CHECK(power.decide(state).sleep);
    state.now += 100;
    state.woke = true;
    state.online = state.holding = false;
    CHECK(power.decide(state).join);
    state.woke = false;
}

}  // namespace

TEST(waking_starts_the_quiet_time_again) {
    Power power;
    PowerState state = working();
    state.now = 3'600'000;  // the last button was an hour ago
    CHECK(power.decide(state).stayAwake);
    sleep_and_wake(power, state);
    const int64_t woke = state.now;
    state.online = true;
    CHECK(power.decide(state).networkBack);
    CHECK(sleeps(power, state, woke + 10'000) == 0);
    state.working = false;
    state.shouldSleep = state.holding = true;
    CHECK(sleeps(power, state, woke + quietTime) == 0 && power.decide(state).hold == sleeping);
    CHECK(sleeps(power, state, woke + 5'000'000) == 1);
}

// Somebody has just moved it, also when the PSP then doesn't sleep.
TEST(the_switch_starts_the_quiet_time_again) {
    Power power;
    PowerState state = working();
    state.now = 3'600'000;
    state.switched = state.holding = true;
    power.decide(state);
    state.switched = false;
    CHECK(sleeps(power, state, 3'600'000 + longestFalling + 1000) == 1);
    state.holding = state.working = false;
    power.decide(state);
    state.shouldSleep = state.holding = true;
    CHECK(sleeps(power, state, 3'600'000 + quietTime) == 0);
}

TEST(the_switch_while_it_joins) {
    Power power;
    PowerState state = working();
    state.now = 3'600'000;
    sleep_and_wake(power, state);
    state.now += 3000;
    CHECK(power.decide(state).hold == joining);
    state.switched = true;
    CHECK(power.decide(state) == (PowerDecision{.hold = sleeping, .stayAwake = true}));
    state.switched = false;
    state.holding = true;
    CHECK(power.decide(state).sleep && !power.decide(state).sleep);
    state.now += 100;
    const int64_t woke = state.now;
    state.woke = true;
    CHECK(power.decide(state).join);
    state.woke = state.holding = false;
    state.online = true;
    CHECK(power.decide(state).networkBack && power.decide(state).stayAwake);
    state.working = false;
    state.shouldSleep = state.holding = true;
    CHECK(sleeps(power, state, woke + quietTime) == 0 && sleeps(power, state, woke + 5'000'000) == 1);
}

TEST(sleeps_again_where_there_is_no_wifi) {
    Power power;
    PowerState state = working();
    sleep_and_wake(power, state);
    const int64_t woke = state.now;
    CHECK(sleeps(power, state, woke + longestJoining) == 0);
    CHECK(power.decide(state) == (PowerDecision{.hold = sleeping, .stayAwake = true}));
    state.lastButton = state.now + 100;  // somebody is there: it joins again, for as long
    state.now += 200;
    const int64_t again = state.now;
    CHECK(power.decide(state) == (PowerDecision{.hold = joining, .join = true, .stayAwake = true}));
    CHECK(sleeps(power, state, again + longestJoining) == 0);
    state.holding = true;
    CHECK(sleeps(power, state, again + longestJoining + 5000) == 1);
    // Woken there it joins again, and so it goes on where there is Wi-Fi.
    state.woke = true;
    CHECK(power.decide(state).join);
    state.woke = false;
    state.online = true;
    CHECK(power.decide(state).networkBack && power.decide(state).hold.empty());
}

TEST(joins_as_long_as_somebody_is_there_or_on_the_charger) {
    Power power;
    PowerState state = working();
    state.holding = true;
    sleep_and_wake(power, state);
    state.holding = true;
    for (const int64_t end = state.now + 2 * longestJoining; state.now < end; state.now += 100) {
        if (state.now % 60'000 == 0) state.lastButton = state.now;
        CHECK(!power.decide(state).sleep);
    }
    state.charger = true;
    CHECK(sleeps(power, state, state.now + 20 * longestJoining) == 0 && power.decide(state).join);
    state.charger = false;
    CHECK(sleeps(power, state, state.now + 1000) == 1);
}

// Main's clock can count from the PSP's start.
TEST(the_quiet_time_starts_with_the_app) {
    Power power;
    constexpr int64_t start = 90'000'000;
    PowerState state = {.now = start, .battery = 80, .online = true, .holding = true, .shouldSleep = true};
    CHECK(sleeps(power, state, start + quietTime) == 0);
    CHECK(sleeps(power, state, start + quietTime + 1000) == 1);
}

namespace {

// Woken where there is no Wi-Fi, until it gives up. The queue hasn't stopped yet.
PowerState about_to_sleep_without_wifi(Power& power) {
    PowerState state = working();
    sleep_and_wake(power, state);
    CHECK(sleeps(power, state, state.now + longestJoining) == 0);
    CHECK(power.decide(state).hold == sleeping);
    state.now += 100;
    return state;
}

}  // namespace

TEST(wifi_in_the_last_moment_ends_the_sleep_for_want_of_it) {
    Power power;
    PowerState state = about_to_sleep_without_wifi(power);
    state.online = state.holding = true;
    CHECK(power.decide(state) == (PowerDecision{.networkBack = true, .stayAwake = true}));
    CHECK(sleeps(power, state, state.now + longestJoining) == 0);
}

TEST(the_charger_in_the_last_moment_ends_the_sleep_for_want_of_wifi) {
    Power power;
    PowerState state = about_to_sleep_without_wifi(power);
    state.charger = state.holding = true;
    CHECK(power.decide(state) == (PowerDecision{.hold = joining, .join = true, .stayAwake = true}));
    CHECK(sleeps(power, state, state.now + 2 * longestJoining) == 0);
}

TEST(neither_ends_a_sleep_by_the_switch) {
    for (const bool charger : {false, true}) {
        Power power;
        PowerState state = about_to_sleep_without_wifi(power);
        state.switched = true;
        power.decide(state);
        state.switched = false;
        state.charger = charger;
        state.online = !charger;
        CHECK(power.decide(state).hold == sleeping);
        state.holding = true;
        CHECK(power.decide(state).sleep);
    }
}

TEST(the_charger_does_not_end_the_sleep_after_the_last_game) {
    Power power;
    PowerState state = {.battery = 80, .online = true, .shouldSleep = true};
    power.decide(state);
    state.now = quietTime;
    CHECK(power.decide(state).hold == sleeping);
    state.charger = state.holding = true;
    CHECK(power.decide(state).sleep);
}

// Also with nothing to do, and when Settings says that it stays on.
TEST(sleeps_when_wifi_is_gone_for_long_without_having_slept) {
    for (const bool works : {true, false}) {
        Power power;
        PowerState state = working();
        state.working = works;
        CHECK(sleeps(power, state, 1'000'000) == 0);
        state.online = false;
        state.holding = true;
        CHECK(sleeps(power, state, 1'000'000 + longestJoining) == 0);
        CHECK(sleeps(power, state, 1'000'000 + longestJoining + 1000) == 1);
    }
    // Not when it comes back, on the charger or with somebody there.
    for (int why = 0; why < 3; ++why) {
        Power power;
        PowerState state = working();
        state.holding = true;
        for (; state.now < 5 * longestJoining; state.now += 100) {
            state.online = why == 0 && state.now % 300'000 == 0;
            state.charger = why == 1;
            if (why == 2 && state.now % 60'000 == 0) state.lastButton = state.now;
            CHECK(!power.decide(state).sleep);
        }
    }
}

TEST(wifi_or_a_button_ends_that_sleep_too) {
    for (const bool button : {false, true}) {
        Power power;
        PowerState state = working();
        state.online = false;
        CHECK(sleeps(power, state, longestJoining) == 0 && power.decide(state).hold == sleeping);
        state.now += 100;
        if (button) state.lastButton = state.now;
        else state.online = true;
        CHECK(power.decide(state) == PowerDecision{.stayAwake = true});  // main says that the network is back
        CHECK(sleeps(power, state, 2 * longestJoining) == 0);
    }
}

// All of it with the real App, whose should_sleep is false while it is held.
TEST(a_night_with_the_app) {
    Psp psp;
    psp.start();
    psp.open_library().select({"Alpha", "Beta"}).press({Key::Downloads, Key::Ok});
    CHECK(psp.view().working);
    Power power;
    PowerState state = {.battery = 80, .online = true};
    std::string held;
    int slept = 0, returns = 0;
    for (int i = 0; i < 20'000; ++i, state.now += 100) {  // about half an hour
        if (i % 10 == 0) psp.download();
        state.working = psp.view().working;
        state.holding = psp.app->holding();
        state.shouldSleep = psp.app->should_sleep();
        const PowerDecision now = power.decide(state);
        if (now.hold != held) psp.app->hold(held = now.hold);
        if (now.networkBack) psp.app->network_back();
        returns += now.networkBack;
        slept += now.sleep;
        state.woke = now.sleep;
        state.online = !now.sleep;
    }
    CHECK(slept == 1 && returns == 1 && held.empty() && !psp.view().working);
}

TEST(working_means_that_the_queue_has_something_to_do) {
    Psp psp;
    psp.start();
    CHECK(!psp.view().working);
    psp.download_one("Alpha");
    CHECK(psp.view().working);
    psp.press(Key::Select);
    CHECK(!psp.view().working);  // paused
    psp.press(Key::Select);
    psp.app->hold("Battery is low");
    CHECK(psp.view().working);
    psp.app->hold("");
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Alpha" && psp.view().working);  // on any page
    psp.download();
    CHECK(!psp.view().working);
}

TEST_MAIN
