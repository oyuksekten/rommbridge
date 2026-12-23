// The parts of the PSP download test that also run on a PC (tests/psp_probe_test.cpp). The plan's file and the resume records are
// the PS3 test's (ps3/source/probe_plan.hpp).
#pragma once
#include "probe_plan.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace probe {

// A run with this bearer gets the token from the file of that name, so that probe.json never holds it.
constexpr std::string_view tokenFile = "token.txt";

// The token as someone typed it, without the spaces, line ends and byte-order mark that editors add. Nothing when it can't be one.
inline std::optional<std::string> token_from(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    constexpr std::string_view blank = " \t\r\n";
    const size_t first = text.find_first_not_of(blank);
    if (first == text.npos) return {};
    text = text.substr(first, text.find_last_not_of(blank) - first + 1);
    if (text.size() > 512 || std::ranges::any_of(text, [](unsigned char c) { return c <= 0x20 || c >= 0x7f; })) return {};
    return std::string(text);
}

// The memory stick is FAT32.
constexpr uint64_t largestFile = 0xFFFFFFFF;

// How long each write took, in microseconds.
class WriteTimes {
public:
    static constexpr int64_t slow = 200000;
    void add(uint64_t bytes, int64_t time) {
        shortest_ = count_ == 0 ? time : std::min(shortest_, time);
        longest_ = std::max(longest_, time);
        total_ += time;
        bytes_ += bytes;
        slow_ += time >= slow ? 1 : 0;
        ++count_;
    }
    int count() const { return count_; }
    int slow_count() const { return slow_; }
    int64_t shortest() const { return shortest_; }
    int64_t longest() const { return longest_; }
    int64_t total() const { return total_; }
    int64_t average() const { return count_ ? total_ / count_ : 0; }
    uint64_t speed() const { return total_ > 0 ? bytes_ * 1000000 / static_cast<uint64_t>(total_) : 0; }

private:
    int count_ = 0, slow_ = 0;
    int64_t shortest_ = 0, longest_ = 0, total_ = 0;
    uint64_t bytes_ = 0;
};

enum class Work { Memory, Stick, Speed, Full };

struct Step {
    Work work = Work::Memory;
    size_t run = 0;         // for Speed and Full
    int clock = 333;        // MHz
    bool write = false;     // Speed: to the stick too, or only receive
    int receiveBuffer = 0;  // Speed: bytes, 0 for the PSP's own
};
struct Item {
    std::string name;
    std::vector<Step> steps;
};

// What the menu offers. The first item does everything.
inline std::vector<Item> items_for(const Plan& plan) {
    constexpr int larger = 64 * 1024;
    std::vector<Item> items = {{"Everything", {}},
                               {"Memory", {{.work = Work::Memory, .clock = 222}, {.work = Work::Memory}}},
                               {"Stick", {{.work = Work::Stick, .clock = 222}, {.work = Work::Stick}}}};
    std::vector<Item> full;
    for (size_t i = 0; i < plan.runs.size(); ++i) {
        const Run& run = plan.runs[i];
        if (run.kind != Kind::Download) continue;
        items.push_back({"Speed " + run.name,
                         {{.work = Work::Speed, .run = i},
                          {.work = Work::Speed, .run = i, .receiveBuffer = larger},
                          {.work = Work::Speed, .run = i, .write = true, .receiveBuffer = larger},
                          {.work = Work::Speed, .run = i, .clock = 222, .receiveBuffer = larger},
                          {.work = Work::Speed, .run = i, .clock = 222, .write = true, .receiveBuffer = larger}}});
        full.push_back({"Whole file " + run.name, {{.work = Work::Full, .run = i, .write = true, .receiveBuffer = larger}}});
    }
    items.insert(items.end(), full.begin(), full.end());
    for (size_t i = 1; i < items.size(); ++i)
        items[0].steps.insert(items[0].steps.end(), items[i].steps.begin(), items[i].steps.end());
    return items;
}

}  // namespace probe
