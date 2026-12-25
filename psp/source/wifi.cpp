#include "wifi.hpp"

#include <algorithm>
#include <iterator>

int64_t pause_after(int failures) {
    constexpr int64_t pauses[] = {0, 2000, 5000, 10'000, 20'000, 30'000, 60'000};
    return pauses[std::clamp(failures, 0, static_cast<int>(std::size(pauses)) - 1)];
}

void Joiner::go_to(Stage stage, int64_t now) {
    stage_ = stage;
    since_ = now;
    wasBusy_ = false;
}

Joiner::Do Joiner::leave(int64_t now, int64_t pause) {
    pause_ = pause;
    go_to(Stage::Leaving, now);
    return Do::Leave;
}

Joiner::Do Joiner::failed(int64_t now) {
    trouble_ = Trouble::Failed;
    answered_ = taken_;
    return leave(now, pause_after(++failures_));
}

Joiner::Do Joiner::step(int64_t now, const Radio& radio, bool mayStart) {
    using Link = Radio::Link;
    const bool refused = std::exchange(refused_, false);
    if (const uint32_t asked = asked_; asked != taken_) {
        taken_ = asked;
        // An attempt that is on its way is as good.
        if (stage_ == Stage::Online || stage_ == Stage::Idle) again_ = true;
        if (stage_ == Stage::Leaving) pause_ = 0;
    }
    if (again_ && stage_ != Stage::Window && stage_ != Stage::Leaving) {
        again_ = false;
        return leave(now, 0);
    }
    switch (stage_) {
        case Stage::Window:
            if (way_ == Way::Blocked) {
                way_ = Way::Leaving;
                since_ = now;
                return Do::Leave;
            }
            if (radio.link == Link::None || now - since_ >= longestLeaving) way_ = Way::Clear;
            return Do::Nothing;
        case Stage::Leaving:
            if (radio.link != Link::None && now - since_ < longestLeaving) return Do::Nothing;
            next_ = now + pause_;
            go_to(Stage::Idle, now);
            [[fallthrough]];
        case Stage::Idle:
            if (!chosen_ || !radio.switchOn) {
                trouble_ = chosen_ ? Trouble::SwitchOff : Trouble::NothingChosen;
                answered_ = taken_;
                failures_ = 0;
                next_ = now;
                return Do::Nothing;
            }
            if (trouble_ != Trouble::Failed) trouble_ = Trouble::None;
            if (!mayStart || now < next_) return Do::Nothing;
            go_to(Stage::Joining, now);
            return Do::Join;
        case Stage::Joining:
            if (radio.link == Link::Up && !refused) {
                go_to(Stage::Online, now);
                failures_ = 0;
                trouble_ = Trouble::None;
                cameOnline_ = true;
                answered_ = taken_;
                return Do::Nothing;
            }
            if (radio.link == Link::Busy) wasBusy_ = true;
            if (refused || !radio.switchOn || now - since_ >= longestAttempt || (wasBusy_ && radio.link == Link::None)) return failed(now);
            return Do::Nothing;
        case Stage::Online:
            return radio.link == Link::Up ? Do::Nothing : leave(now, 0);
    }
    return Do::Nothing;
}

void Joiner::refused() { refused_ = true; }

void Joiner::chosen(bool one) {
    chosen_ = one;
    failures_ = 0;
}

void Joiner::slept() {
    again_ = true;
    failures_ = 0;
    cameOnline_ = false;
    if (stage_ == Stage::Online || stage_ == Stage::Leaving) stage_ = Stage::Idle;  // not online from now on
}

void Joiner::make_way() {
    stage_ = Stage::Window;
    way_ = Way::Blocked;
}

void Joiner::window_closed(bool joined) {
    again_ = false;
    failures_ = 0;
    next_ = pause_ = 0;
    stage_ = joined ? Stage::Online : Stage::Idle;
    if (!joined) return;
    trouble_ = Trouble::None;
    cameOnline_ = true;
    answered_ = taken_ = asked_;
}

layout::Wifi Joiner::shown() const {
    if (online()) return layout::Wifi::On;
    return trouble_ == Trouble::SwitchOff || trouble_ == Trouble::NothingChosen ? layout::Wifi::Off : layout::Wifi::Joining;
}

void Joiner::rejoin(const std::function<void()>& wait) {
    if (letGo_) return;
    const uint32_t mine = ++asked_;
    for (int64_t waited = 0; waited < longestRejoin && !letGo_ && static_cast<int32_t>(answered_ - mine) < 0; waited += 100) wait();
}

int find_connection(const std::vector<Connection>& saved, std::string_view name, std::string_view network) {
    const auto both = std::ranges::find_if(saved, [&](const Connection& one) { return one.name == name && one.network == network; });
    if (both != saved.end()) return both->id;
    const auto same = [&](const Connection& one) { return one.name == name; };
    if (std::ranges::count_if(saved, same) != 1) return 0;
    return std::ranges::find_if(saved, same)->id;
}

std::string connection_file(int id) { return std::to_string(id) + "\n"; }

int connection_in(std::string_view file) {
    while (!file.empty() && (file.back() == '\n' || file.back() == '\r')) file.remove_suffix(1);
    if (file == "10") return 10;
    return file.size() == 1 && file[0] >= '1' && file[0] <= '9' ? file[0] - '0' : 0;
}
