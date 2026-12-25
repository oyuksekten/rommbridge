#pragma once
#include <array>
#include <atomic>
#include <cstdio>
#include <string>

namespace rb {

// What became of the covers, for the log: numbers only. For any thread.
class CoverCounts {
public:
    // The first three: asked of the server. Offline: no answer came. The others: when it was to be drawn. Damaged: also when the
    // memory was too short. The last three: on the drive.
    enum What { Fetched, Failed, Offline, Opened, NotPng, TooLarge, Damaged, Saved, NotSaved, Read };

    void add(What what) { ++counts_[what]; }
    void add_reading(int milliseconds) { readingTime_ += milliseconds; }  // of a saved cover
    // One line about what came since the last call, or nothing.
    std::string take() {
        std::array<int, 10> now;
        int all = 0;
        for (size_t i = 0; i < now.size(); ++i) all += now[i] = counts_[i].exchange(0);
        if (all == 0) return {};
        char line[240];
        std::snprintf(line, sizeof line, "covers: %d fetched, %d failed, %d offline; %d opened, %d not a PNG, %d too large, %d damaged or no memory; "
                      "%d saved, %d not saved, %d read in %d ms",
                      now[Fetched], now[Failed], now[Offline], now[Opened], now[NotPng], now[TooLarge], now[Damaged],
                      now[Saved], now[NotSaved], now[Read], readingTime_.exchange(0));
        return line;
    }

private:
    std::array<std::atomic<int>, 10> counts_{};
    std::atomic<int> readingTime_ = 0;
};

}  // namespace rb
