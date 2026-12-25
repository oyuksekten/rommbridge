#include "power.hpp"

#include <algorithm>

PowerDecision Power::decide(const PowerState& state) {
    // should_sleep is false while App is held, which is no new end of the downloads.
    if (hold_.empty() && !state.shouldSleep) slept_ = false;

    if (state.charger || state.battery >= fineBattery || state.battery < 0) low_ = false;
    else if (state.battery < lowBattery) low_ = true;

    const auto go_to = [&](Stage stage) {
        stage_ = stage;
        since_ = state.now;
    };
    if (!quietFrom_ || state.woke || state.switched) quietFrom_ = state.now;
    const bool quiet = state.now - std::max(state.lastButton, *quietFrom_) >= quietTime;
    // Nobody is there, and no Wi-Fi either: don't use up the battery.
    const auto in_vain = [&](int64_t since) { return !state.online && !state.charger && quiet && state.now - since >= longestJoining; };
    const auto fall_asleep = [&](Why why) {
        why_ = why;
        go_to(Stage::Stopping);
    };
    if (stage_ != Stage::Awake || state.online) goneSince_.reset();
    else if (!goneSince_) goneSince_ = state.now;
    PowerDecision decision;
    if (state.woke) {
        offline_ = true;
        go_to(Stage::Joining);
    } else if (state.switched && stage_ != Stage::Falling) {
        if (stage_ == Stage::Stopping) why_ = Why::Switch;
        else fall_asleep(Why::Switch);
    } else {
        switch (stage_) {
            case Stage::Awake:
                if (state.shouldSleep && !slept_ && quiet) fall_asleep(Why::Done);
                else if (goneSince_ && in_vain(*goneSince_)) fall_asleep(Why::NoWifi);
                break;
            case Stage::Stopping:
                // Somebody is there, or there is no reason any more.
                if ((why_ != Why::Switch && state.lastButton > since_) || (why_ == Why::NoWifi && (state.online || state.charger))) {
                    go_to(offline_ ? Stage::Joining : Stage::Awake);
                    break;
                }
                if (!state.holding && state.now - since_ < longestStop) break;
                decision.sleep = slept_ = true;
                go_to(Stage::Falling);
                break;
            case Stage::Falling:
                if (state.now - since_ >= longestFalling) go_to(Stage::Joining);
                break;
            case Stage::Joining:
                if (in_vain(since_)) fall_asleep(Why::NoWifi);
                break;
        }
    }
    if (stage_ == Stage::Joining && state.online && !state.woke) {
        go_to(Stage::Awake);
        offline_ = false;
        decision.networkBack = true;
    }

    const bool tooLow = low_ && state.working;
    if (stage_ == Stage::Stopping || stage_ == Stage::Falling) decision.hold = "Going to sleep.";
    else if (tooLow) decision.hold = "Battery is low. Connect the charger.";
    else if (stage_ == Stage::Joining) decision.hold = "Joining Wi-Fi.";
    decision.join = stage_ == Stage::Joining;
    decision.stayAwake = state.working && !tooLow && stage_ != Stage::Falling;
    hold_ = decision.hold;
    return decision;
}
