// What turning the screen off and on needs, without a call to the console, so that the PC tests cover it (tests/psp_probe_test.cpp).
// screen_psp.cpp makes the calls.
#pragma once
#include <algorithm>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace dark {

// What a kernel call gave: the result of kuKernelCall itself, and what the function answered.
struct ScreenAnswer {
    int call = -1;
    int32_t result = 0;
    bool ok() const { return call == 0 && result >= 0; }
};

// Decides when the screen's two calls are made, so that a screen that is off is never taken for one that is on.
// `call(true)` turns it on, `call(false)` off.
class ScreenSwitch {
public:
    enum class State { On, Off, Stuck };  // Stuck: it did not come on when it should

    // False when it was refused. Then the screen is turned on, to be sure.
    template <typename Call>
    bool turn_off(const Call& call, int64_t now) {
        if (state_ != State::On) return state_ == State::Off;
        state_ = State::Off;
        if (call(false).ok()) return true;
        turn_on(call, now);
        return false;
    }
    template <typename Call>
    bool turn_on(const Call& call, int64_t now) {
        if (state_ == State::On) return true;
        for (int tries = 0; tries < 3; ++tries) {
            if (!call(true).ok()) continue;
            state_ = State::On;
            failures_ = 0;
            return true;
        }
        state_ = State::Stuck;
        ++failures_;
        next_ = now + 2000000;
        return false;
    }
    State state() const { return state_; }
    int failures() const { return failures_; }
    // When stuck: time to try again.
    bool due(int64_t now) const { return state_ == State::Stuck && now >= next_; }

private:
    State state_ = State::On;
    int failures_ = 0;
    int64_t next_ = 0;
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

}  // namespace dark
