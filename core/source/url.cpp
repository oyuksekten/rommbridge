#include "rb/url.hpp"

#include "text.hpp"

#include <algorithm>
#include <cstdint>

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

bool valid_host(std::string_view host) {
    if (host.starts_with('[')) {
        if (!host.ends_with(']')) return false;
        host = host.substr(1, host.size() - 2);
        return std::ranges::count(host, ':') >= 2 && host.find_first_not_of("0123456789abcdef:.") == host.npos;
    }
    return !host.empty() && host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-._") == host.npos;
}

bool is_origin(std::string_view origin) { return !origin.empty() && origin_of(origin) == origin; }

}  // namespace

// Stricter than curl on purpose: a URL that two parsers could read differently has no origin.
std::string origin_of(std::string_view url) {
    if (!safe_in_header(url) || url.find(' ') != url.npos) return {};
    const size_t mark = url.find("://");
    if (mark == url.npos) return {};
    const std::string scheme = lower(url.substr(0, mark));
    if (scheme != "http" && scheme != "https") return {};

    std::string_view authority = url.substr(mark + 3);
    authority = authority.substr(0, authority.find_first_of("/?#"));
    if (authority.find('\\') != authority.npos) return {};
    if (const auto [user, rest] = split(authority, '@'); rest) authority = *rest;

    const size_t bracket = authority.rfind(']');
    const size_t colon = authority.find(':', bracket == authority.npos ? 0 : bracket);
    const std::string host = lower(authority.substr(0, colon));
    if (!valid_host(host)) return {};
    unsigned port = scheme == "https" ? 443 : 80;
    if (colon != authority.npos && colon + 1 < authority.size())
        port = number<uint16_t>(authority.substr(colon + 1)).value_or(0);
    if (port == 0) return {};
    return scheme + "://" + host + ":" + std::to_string(port);
}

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

bool may_be_a_home_name(std::string_view origin) {
    const size_t mark = origin.find("://");
    if (mark == origin.npos) return false;
    std::string_view name = origin.substr(mark + 3);
    name = name.substr(0, name.rfind(':'));
    if (name.ends_with('.')) name.remove_suffix(1);
    constexpr std::string_view endings[] = {".local", ".lan", ".home", ".internal", ".home.arpa"};
    return !name.contains('.') || std::ranges::any_of(endings, [&](std::string_view ending) { return name.ends_with(ending); });
}

std::string file_address(std::string_view origin, int romId, int fileId, std::string_view fileName) {
    if (!is_origin(origin)) return {};
    return std::string(origin) + "/api/roms/" + std::to_string(romId) + "/content/" + percent_encode(fileName) +
           "?file_ids=" + std::to_string(fileId);
}

}  // namespace rb
