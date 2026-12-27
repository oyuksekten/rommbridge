// How long something goes on that has very many parts: from how many came in the last minutes, not since the start.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

namespace rb {

class Pace {
public:
    static constexpr uint64_t window = 180;                  // seconds that count, the last ones in which it went on
    static constexpr uint64_t leastSeconds = 30;             // before that nothing is said
    static constexpr size_t leastItems = 10;                 // the same; once the window is full, one is enough
    static constexpr uint64_t longestStep = 10;              // seconds. After more than that the console has slept

    // Call it about once a second. passed: seconds since the last call. came: how many since the start of this run. going: false
    // while it waits for something; that time doesn't count. left: how many are to come.
    void second(uint64_t passed, size_t came, size_t left, bool going);
    void forget() { *this = Pace(); }
    // Seconds, or nothing until it can be told. It counts down, and goes to another value only when it is clearly wrong.
    std::optional<uint64_t> left() const { return left_; }
    // How many come in an hour; 0 until it can be told.
    uint32_t per_hour() const { return perHour_; }

private:
    struct Sample {
        uint64_t second = 0;  // of those in which it went on
        size_t came = 0;
    };
    std::deque<Sample> samples_;
    std::optional<uint64_t> left_;
    uint32_t perHour_ = 0;
};

// Seconds for so many. No value without a rate.
std::optional<uint64_t> seconds_for(uint64_t count, uint32_t perHour);

}  // namespace rb
