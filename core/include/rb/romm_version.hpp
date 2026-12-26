#pragma once
#include <charconv>
#include <optional>
#include <string_view>
#include <tuple>

namespace rb {

// "5.5.2", with an optional "v" in front, last part left out, "-beta.1" or "+build" behind.
inline std::optional<bool> supported_romm(std::string_view version) {
    if (version.starts_with('v')) version.remove_prefix(1);
    unsigned parts[3] = {};
    int count = 0;
    do {
        if (count > 0) version.remove_prefix(1);
        const auto [end, error] = std::from_chars(version.data(), version.data() + version.size(), parts[count]);
        if (error != std::errc()) return {};
        version.remove_prefix(end - version.data());
        ++count;
    } while (count < 3 && version.starts_with('.'));

    const bool preRelease = version.starts_with('-');
    if (count < 2 || (!version.empty() && (version.size() == 1 || (!preRelease && version[0] != '+')))) return {};
    const auto found = std::tie(parts[0], parts[1], parts[2]);
    const auto least = std::tuple(5u, 5u, 2u);
    return found > least || (found == least && !preRelease);
}

}  // namespace rb
