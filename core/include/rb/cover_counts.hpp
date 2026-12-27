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
    // The player went to another game. ready: its cover was here already.
    void add_visit(bool ready) {
        ++visits_;
        if (ready) ++ready_;
    }
    // One line about what came since the last call, or nothing.
    std::string take() {
        std::array<int, 9> now;
        int all = 0;
        for (size_t i = 0; i < now.size(); ++i) all += now[i] = counts_[i].exchange(0);
        const Time read = reading_.take(), unpacked = unpacking_.take();
        const int visits = visits_.exchange(0), ready = ready_.exchange(0);
        if (all + read.count + unpacked.count + visits == 0) return {};
        char line[400];
        int length = std::snprintf(line, sizeof line, "covers: %d fetched, %d failed, %d offline; %d opened, %d not a PNG, %d too large, "
                                   "%d damaged or no memory; %d saved, %d not saved",
                                   now[Fetched], now[Failed], now[Offline], now[Opened], now[NotPng], now[TooLarge], now[Damaged], now[Saved],
                                   now[NotSaved]);
        for (const auto& [name, time] : {std::pair("read", read), std::pair("unpacked", unpacked)})
            if (time.count > 0)
                length += std::snprintf(line + length, sizeof line - static_cast<size_t>(length), "; %d %s, average %d ms, longest %d", time.count,
                                        name, (time.all / time.count + 500) / 1000, (time.longest + 500) / 1000);
        if (visits > 0) std::snprintf(line + length, sizeof line - static_cast<size_t>(length), "; at %d of %d games it was there at once", ready, visits);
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
    std::atomic<int> visits_ = 0, ready_ = 0;
};

}  // namespace rb
