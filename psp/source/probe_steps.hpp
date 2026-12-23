// The parts of the PSP download test that also run on a PC (tests/psp_probe_test.cpp). The plan's file and the resume records are
// the PS3 test's (ps3/source/probe_plan.hpp).
#pragma once
#include "probe_plan.hpp"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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

// The name or number in an address, without its port. Empty when the address is not valid.
inline std::string host_of(std::string_view url) {
    const std::string origin = rb::origin_of(url);
    if (origin.empty()) return {};
    const size_t start = origin.find("://") + 3;
    return origin.substr(start, origin.rfind(':') - start);
}

// The times in which nothing came for 20 seconds or more, in microseconds.
class Silences {
public:
    static constexpr int64_t least = 20000000;
    struct Silence {
        int64_t from, length;
        bool joined;  // Wi-Fi was joined again meanwhile
    };
    void begin(int64_t now) {
        last_ = now;
        joined_ = false;
    }
    void joining() { joined_ = true; }
    // Something came, or the test ends. Gives the silence that this ended, if it was one.
    std::optional<Silence> data(int64_t now) {
        const Silence silence = {last_, now - last_, std::exchange(joined_, false)};
        last_ = now;
        if (silence.length < least) return {};
        ++count_;
        joinedCount_ += silence.joined ? 1 : 0;
        total_ += silence.length;
        longest_ = std::max(longest_, silence.length);
        return silence;
    }
    int count() const { return count_; }
    int joined_count() const { return joinedCount_; }
    int64_t total() const { return total_; }
    int64_t longest() const { return longest_; }

private:
    int64_t last_ = 0, total_ = 0, longest_ = 0;
    int count_ = 0, joinedCount_ = 0;
    bool joined_ = false;
};

// Looks up a kernel function in the list of exports of a loaded module. Nothing in the list is trusted: a wrong address would
// crash the PSP. `read(address, into, size)` copies kernel memory. `numbers`: the function's NID in each firmware that is known.
template <typename Read>
std::expected<uint32_t, std::string> find_export(const Read& read, uint32_t top, uint32_t size, std::string_view library,
                                                 std::span<const uint32_t> numbers, uint32_t text, uint32_t textSize) {
    struct Entry {
        uint32_t name;
        uint8_t version[2];
        uint16_t attribute;
        uint8_t words, variables;
        uint16_t functions;
        uint32_t table;  // all NIDs, then all addresses, functions before variables
    };
    static_assert(sizeof(Entry) == 16);
    // The first 8 MB of memory belong to the kernel on every model.
    const auto in_kernel = [](uint32_t address, uint32_t bytes) {
        constexpr uint32_t low = 0x88000000, length = 8 << 20;
        return address >= low && bytes <= length && address - low <= length - bytes;
    };
    const auto wrong = [](const char* why) { return std::unexpected(std::string(why)); };
    if (size == 0 || size > 4096 || top % 4 != 0 || !in_kernel(top, size)) return wrong("the list of exports has a wrong place or size");

    for (uint32_t at = 0; at < size;) {
        Entry entry = {};
        if (size - at < sizeof entry || !read(top + at, &entry, sizeof entry)) return wrong("the list of exports ends too early");
        const uint32_t length = entry.words * uint32_t{4};
        if (length < sizeof entry || length > size - at) return wrong("an entry in the list of exports has a wrong size");
        at += length;
        if (entry.name == 0) continue;  // the module's own functions

        std::string name(library.size() + 1, '\0');
        const auto nameSize = static_cast<uint32_t>(name.size());
        if (!in_kernel(entry.name, nameSize) || !read(entry.name, name.data(), nameSize)) return wrong("a library has a wrong name");
        if (name.back() != '\0' || name.compare(0, library.size(), library) != 0) continue;

        const uint32_t total = uint32_t{entry.functions} + entry.variables;
        if (total > 1024) return wrong("the library has too many functions");
        std::vector<uint32_t> table(size_t{total} * 2);
        const uint32_t tableSize = total * 8;
        if (entry.table % 4 != 0 || !in_kernel(entry.table, tableSize) || !read(entry.table, table.data(), tableSize))
            return wrong("the library's table has a wrong place");
        for (uint32_t i = 0; i < entry.functions; ++i) {
            if (std::ranges::find(numbers, table[i]) == numbers.end()) continue;
            const uint32_t address = table[total + i];
            if (address % 4 != 0 || !in_kernel(address, 4) || address < text || address - text >= textSize)
                return wrong("the function is outside the module");
            return address;
        }
        return wrong("the library does not have the function");
    }
    return wrong("the module does not have the library");
}

enum class Work { Memory, Stick, Speed, Full, Cover, Screen, Announce };
constexpr bool uses_network(Work work) {
    return work == Work::Speed || work == Work::Full || work == Work::Screen || work == Work::Announce;
}

constexpr int announceMinutes = 20;

struct Step {
    Work work = Work::Memory;
    size_t run = 0;         // for those that use the network
    int clock = 333;        // MHz
    bool write = false;     // Speed: to the stick too, or only receive
    int receiveBuffer = 0;  // Speed: bytes, 0 for the PSP's own
    int minutes = 0;        // Screen and Announce
    bool announce = false;  // Announce: send something now and then, or only download
};
struct Item {
    std::string name;
    std::vector<Step> steps;
};

// What the menu offers. The first item does everything except what takes longest: Screen off and Announce.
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
    if (plan.cover) items.push_back({"Cover", {{.work = Work::Cover}}});
    for (size_t i = 1; i < items.size(); ++i)
        items[0].steps.insert(items[0].steps.end(), items[i].steps.begin(), items[i].steps.end());

    const auto first = std::ranges::find(plan.runs, Kind::Download, &Run::kind);
    if (first == plan.runs.end()) return items;
    const auto run = static_cast<size_t>(first - plan.runs.begin());
    if (plan.screenMinutes > 0)
        items.push_back({"Screen off", {{.work = Work::Screen, .run = run, .receiveBuffer = larger, .minutes = plan.screenMinutes}}});
    if (plan.announce) {
        Step step = {.work = Work::Announce, .run = run, .receiveBuffer = larger, .minutes = announceMinutes};
        items.push_back({"No announce", {step}});
        step.announce = true;
        items.push_back({"Announce", {step}});
    }
    return items;
}

}  // namespace probe
