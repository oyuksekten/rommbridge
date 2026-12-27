#include "pilot.hpp"

#include <utility>

void Pilot::go_to_sleep(int64_t now) {
    joiner_.slept();
    controls_.leave();
    controls_.prepare();
    unlocked_ = true;
    sleepAt_ = now + switchTime;
    controls_.lockSwitch(false);
}

void Pilot::wake_up() {
    sleepAt_.reset();
    if (std::exchange(unlocked_, false)) controls_.lockSwitch(true);
    controls_.awake();
}

void Pilot::step(const Sensors& sensors) {
    constexpr uint32_t switched = 0x80000000, sleeping = 0x00010000;  // PSP_POWER_CB_POWER_SWITCH and _SUSPENDING
    const uint32_t events = sensors.powerEvents;
    if (events & (sleeping | Waking::resuming | Waking::complete)) sleepAt_.reset();
    if (events & (Waking::resuming | Waking::complete)) wokeAt_ = sensors.now;
    const bool isSwitch = (events & switched) && !unlocked_ && !(wokeAt_ && sensors.now - *wokeAt_ < afterWaking);
    const bool woke = waking_.woke(events, sensors.now);
    if (woke) {
        joiner_.slept();
        wake_up();
    } else if (waking_.pending()) {
        joiner_.slept();
        return;
    }

    switch (joiner_.step(sensors.now, sensors.radio, !hurry())) {
        case Joiner::Do::Join:
            if (!controls_.join()) joiner_.refused();
            break;
        case Joiner::Do::Leave: controls_.leave(); break;
        case Joiner::Do::Nothing: break;
    }
    if (closing_ || !app_) {
        (void)joiner_.came_online();  // App asks the server by itself when it starts
        return;
    }

    const PowerDecision decision = power_.decide({.now = sensors.now,
                                                  .lastButton = sensors.lastButton,
                                                  .battery = sensors.battery,
                                                  .charger = sensors.charger,
                                                  .switched = isSwitch,
                                                  .woke = woke,
                                                  .online = joiner_.online(),
                                                  .working = sensors.working,
                                                  .holding = app_->holding(),
                                                  .shouldSleep = app_->should_sleep()});
    if (decision.hold != hold_) {
        app_->hold(decision.hold);  // without memory it throws, and the next step says it again
        hold_ = decision.hold;
    }
    joiner_.let_go(!hold_.empty());
    const bool cameOnline = joiner_.came_online();
    if (decision.networkBack || cameOnline) app_->network_back();
    if (decision.stayAwake) controls_.stayAwake();
    if (decision.sleep) go_to_sleep(sensors.now);
    else if (unlocked_ && hold_ != goingToSleep) wake_up();  // it didn't fall asleep
    if (sleepAt_ && sensors.now >= *sleepAt_) {
        sleepAt_.reset();
        controls_.sleep();
    }
}

void Pilot::close() {
    closing_ = true;
    joiner_.let_go(true);
    if (unlocked_) wake_up();
}
