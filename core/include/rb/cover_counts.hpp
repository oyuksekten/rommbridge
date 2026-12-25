#pragma once
#include <array>
#include <atomic>
#include <cstdio>
#include <string>

namespace rb {

// What became of the covers, for the log: numbers only. For any thread.
class CoverCounts {
public:
    // Fetched and Failed: from the server. The others: when it was to be drawn. Damaged: also when the memory was too short.
    enum What { Fetched, Failed, Opened, NotPng, TooLarge, Damaged };

    void add(What what) { ++counts_[what]; }
    // One line about what came since the last call, or nothing.
    std::string take() {
        std::array<int, 6> now;
        int all = 0;
        for (size_t i = 0; i < now.size(); ++i) all += now[i] = counts_[i].exchange(0);
        if (all == 0) return {};
        char line[160];
        std::snprintf(line, sizeof line, "covers: %d fetched, %d failed; %d opened, %d not a PNG, %d too large, %d damaged or no memory",
                      now[Fetched], now[Failed], now[Opened], now[NotPng], now[TooLarge], now[Damaged]);
        return line;
    }

private:
    std::array<std::atomic<int>, 6> counts_{};
};

}  // namespace rb
