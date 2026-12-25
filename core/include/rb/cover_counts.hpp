#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace rb {

// What became of the covers, for the log: numbers only. For any thread.
class CoverCounts {
public:
    // The first three: asked of the server. Offline: no answer came. The others: when it was to be drawn. Damaged: also when the
    // memory was too short. The last two: on the drive.
    enum What { Fetched, Failed, Offline, Opened, NotPng, TooLarge, Damaged, Saved, NotSaved };

    void add(What what) { ++counts_[what]; }
    // Of one saved cover: from the drive, and then until it can be drawn. One with a sleep in it doesn't count.
    void add_reading(int64_t microseconds) { reading_.add(microseconds); }
    void add_unpacking(int64_t microseconds) { unpacking_.add(microseconds); }
    // One line about what came since the last call, or nothing.
    std::string take() {
        std::array<int, 9> now;
        int all = 0;
        for (size_t i = 0; i < now.size(); ++i) all += now[i] = counts_[i].exchange(0);
        const Time read = reading_.take(), unpacked = unpacking_.take();
        if (all + read.count + unpacked.count == 0) return {};
        char line[320];
        int length = std::snprintf(line, sizeof line, "covers: %d fetched, %d failed, %d offline; %d opened, %d not a PNG, %d too large, "
                                   "%d damaged or no memory; %d saved, %d not saved",
                                   now[Fetched], now[Failed], now[Offline], now[Opened], now[NotPng], now[TooLarge], now[Damaged], now[Saved],
                                   now[NotSaved]);
        for (const auto& [name, time] : {std::pair("read", read), std::pair("unpacked", unpacked)})
            if (time.count > 0)
                length += std::snprintf(line + length, sizeof line - static_cast<size_t>(length), "; %d %s, average %d ms, longest %d", time.count,
                                        name, (time.all / time.count + 500) / 1000, (time.longest + 500) / 1000);
        return line;
    }

private:
    static constexpr int64_t longestTime = 5'000'000;

    struct Time {
        int count = 0, all = 0, longest = 0;  // microseconds
    };
    struct Times {
        std::atomic<int> count = 0, all = 0, longest = 0;
        void add(int64_t took) {
            if (took < 0 || took > longestTime) return;
            const int time = static_cast<int>(took);
            ++count;
            all += time;
            for (int before = longest; before < time && !longest.compare_exchange_weak(before, time);) {}
        }
        Time take() { return {count.exchange(0), all.exchange(0), longest.exchange(0)}; }
    };

    std::array<std::atomic<int>, 9> counts_{};
    Times reading_, unpacking_;
};

}  // namespace rb
