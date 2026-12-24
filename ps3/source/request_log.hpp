// What the log says about the requests of App's threads. Without anything of the console, so that the PC tests cover it.
#pragma once
#include "rb/http.hpp"

#include <array>
#include <cstdint>
#include <cstdio>

// Only fixed words here: a line in the log never has an address, a name or a token.
inline const char* step_name(rb::Step step) {
    constexpr const char* names[] = {"no request", "lookup", "connect", "handshake", "first byte", "body"};
    return names[static_cast<size_t>(step)];
}
inline const char* step_name(const rb::Activity& activity) { return step_name(activity.now().step); }

// Whether each thread that hasn't ended is waiting for the network. Then the drive is free, and no thread has it.
inline bool only_the_network_holds(const std::array<rb::Activity, 3>& activities, const std::array<bool, 3>& ended) {
    for (size_t i = 0; i < activities.size(); ++i) {
        const rb::Step step = activities[i].now().step;
        // In the body the thread also writes to the drive.
        if (!ended[i] && (step == rb::Step::None || step == rb::Step::Body)) return false;
    }
    return true;
}

// Tells about the last request of each thread, when it takes longer than 5 seconds: each step it is in from then on, and how
// it ended. The main thread looks, so a thread that hangs is told about too.
class RequestLog {
public:
    static constexpr std::array<const char*, 3> threads = {"jobs", "covers", "downloads"};  // in the order of rb::Worker

    explicit RequestLog(const std::array<rb::Activity, 3>& activities) : activities_(activities) {}

    // Calls tell(const char* what, long long value) for each line. Call it for each frame.
    template <typename Tell>
    void look(int64_t milliseconds, Tell tell) {
        for (size_t i = 0; i < activities_.size(); ++i) {
            look_at(i, milliseconds, tell);
            const int error = activities_[i].socketError;
            if (error == seen_[i].socketError) continue;
            seen_[i].socketError = error;
            if (error == 0 && toldGood_) continue;
            toldGood_ |= error == 0;
            tell("SO_NBIO error, 0 is good:", error);
        }
    }

private:
    static constexpr int64_t slowMilliseconds = 5000;
    struct Seen {
        uint16_t number = 0;
        int64_t since = 0;
        rb::Step told = rb::Step::None;  // the last step in the log; None when the request isn't in it
        int socketError = rb::Activity::unknown;
    };

    template <typename Tell>
    void look_at(size_t thread, int64_t time, Tell& tell) {
        Seen& seen = seen_[thread];
        // In this order: once now() says that a request has ended, ended() has it.
        const rb::Activity::Request now = activities_[thread].now(), ended = activities_[thread].ended();
        char what[80];
        if (seen.told != rb::Step::None && (now.number != seen.number || now.step == rb::Step::None)) {
            const bool known = ended.number == seen.number;
            std::snprintf(what, sizeof what, "%s request ended%s%s, after ms:", threads[thread], known ? ", " : "",
                          known ? step_name(ended.step) : "");
            tell(what, time - seen.since);
            std::snprintf(what, sizeof what, "%s request ended, curl code:", threads[thread]);
            if (known) tell(what, ended.code);
            seen.told = rb::Step::None;
        }
        if (now.number != seen.number) {
            seen.number = now.number;
            seen.since = time;
        }
        if (now.step == rb::Step::None || now.step == seen.told || time - seen.since <= slowMilliseconds) return;
        seen.told = now.step;
        std::snprintf(what, sizeof what, "%s request, %s, after ms:", threads[thread], step_name(now.step));
        tell(what, time - seen.since);
    }

    const std::array<rb::Activity, 3>& activities_;
    std::array<Seen, 3> seen_;
    bool toldGood_ = false;
};
