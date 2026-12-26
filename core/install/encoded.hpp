#pragma once
#include <charconv>
#include <cstddef>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

namespace rb {

// The character at a place of a text, which can be percent-encoded or be written with one of JSON's backslashes, and how many bytes
// it takes there.
inline std::pair<char, size_t> character_at(std::string_view text, size_t at) {
    const auto hex = [&](size_t from, size_t digits) -> std::optional<unsigned> {
        if (text.size() < from + digits) return {};
        unsigned value = 0;
        const char* const first = text.data() + from;
        const auto [end, error] = std::from_chars(first, first + digits, value, 16);
        if (error != std::errc() || end != first + digits) return {};
        return value;
    };
    if (text[at] == '%') {
        if (const auto value = hex(at + 1, 2)) return {static_cast<char>(*value), 3};
    }
    if (text[at] == '\\' && at + 1 < text.size()) {
        const char next = text[at + 1];
        if (next == '/' || next == '\\' || next == '"') return {next, 2};
        if (next == 'u') {
            if (const auto value = hex(at + 2, 4); value && *value < 0x80) return {static_cast<char>(*value), 6};
        }
    }
    return {text[at], 1};
}

}  // namespace rb
