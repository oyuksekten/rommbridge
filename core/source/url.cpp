#include "rb/url.hpp"

#include "rb/http.hpp"

#include <algorithm>

namespace rb {
namespace {

bool is_letter_or_digit(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

template <typename Keep>
std::string encode(std::string_view text, Keep keep) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result;
    for (const unsigned char c : text) {
        if (keep(c))
            result += static_cast<char>(c);
        else
            result.append({'%', digits[c >> 4], digits[c & 15]});
    }
    return result;
}

bool is_origin(std::string_view origin) { return !origin.empty() && origin_of(origin) == origin; }

}  // namespace

std::string percent_encode(std::string_view text) {
    return encode(text, [](unsigned char c) {
        return is_letter_or_digit(c) || c == '-' || c == '.' || c == '_' || c == '~';
    });
}

std::string address_on(std::string_view origin, std::string_view address) {
    // Browsers and libraries read a backslash or a control character in different ways.
    const bool unclear = std::ranges::any_of(address, [](unsigned char c) { return c < 0x20 || c == 0x7f || c == '\\'; });
    if (!is_origin(origin) || address.empty() || unclear) return {};

    const std::string encoded = encode(address, [](unsigned char c) { return c > ' ' && c < 0x7f; });
    std::string_view path = encoded;
    path = path.substr(0, path.find('#'));
    const size_t mark = path.find_first_of(":/?");
    if (mark != path.npos && path[mark] == ':') {
        if (origin_of(path) != origin) return {};
        path.remove_prefix(mark + 3);
        const size_t end = std::min(path.find_first_of("/?"), path.size());
        if (path.substr(0, end).find('@') != path.npos) return {};
        path.remove_prefix(end);
    } else if (path.starts_with("//")) {
        return {};
    }
    return std::string(origin) + (path.starts_with('/') ? "" : "/") + std::string(path);
}

std::string file_address(std::string_view origin, int romId, int fileId, std::string_view fileName) {
    if (!is_origin(origin)) return {};
    return std::string(origin) + "/api/roms/" + std::to_string(romId) + "/content/" + percent_encode(fileName) +
           "?file_ids=" + std::to_string(fileId);
}

}  // namespace rb
