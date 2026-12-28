// A text in the program that says which version it is and where its updates come from. tools/update_feed.py looks for it, so that no
// build is released that could never update itself again.
#pragma once
#include <array>
#include <cstddef>
#include <string_view>

template <size_t size>
struct UpdateMark {
    char text[size + 1] = {};
    constexpr operator std::string_view() const { return {text, size}; }
};

// parts: a lambda without captures that gives the version, the address, the channel and the key.
template <auto parts>
consteval auto update_mark() {
    static constexpr std::string_view begin = "RomMBridge-update-mark\n";
    static constexpr auto all = parts();
    constexpr size_t size = [] {
        size_t sum = begin.size();
        for (const std::string_view part : all) sum += part.size() + 1;
        return sum;
    }();
    UpdateMark<size> mark;
    size_t at = 0;
    for (const char c : begin) mark.text[at++] = c;
    for (const std::string_view part : all) {
        for (const char c : part) mark.text[at++] = c;
        mark.text[at++] = '\n';
    }
    return mark;
}
