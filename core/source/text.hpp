// Small text helpers shared by the sources in this folder.
#pragma once
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace rb {

inline char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
inline std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) c = lower(c);
    return result;
}

// Valid UTF-8, with a space for each control character.
std::string clean(std::string_view text);

// For a text out of a file: up to its zero byte or the end, clean, and cut to longestText without splitting a UTF-8 letter.
inline constexpr size_t longestText = 128;
std::string cut_text(std::string_view data);

template <typename Number>
std::optional<Number> number(std::string_view text) {
    Number value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || text[0] == '-' || error != std::errc() || end != text.data() + text.size()) return {};
    return value;
}

inline std::string hex(const uint8_t* bytes, size_t size) {
    std::string text;
    text.reserve(size * 2);
    for (size_t i = 0; i < size; ++i) {
        text += "0123456789abcdef"[bytes[i] >> 4];
        text += "0123456789abcdef"[bytes[i] & 15];
    }
    return text;
}

// Equal when the case of the letters doesn't count. Needs no memory.
inline bool same_text(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return lower(x) == lower(y); });
}

// Splits text at the first separator. Without one, the second part has no value.
inline std::pair<std::string_view, std::optional<std::string_view>> split(std::string_view text, char separator) {
    const size_t at = text.find(separator);
    if (at == text.npos) return {text, {}};
    return {text.substr(0, at), text.substr(at + 1)};
}

inline bool safe_in_header(std::string_view text) {
    return std::ranges::none_of(text, [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}

}  // namespace rb
