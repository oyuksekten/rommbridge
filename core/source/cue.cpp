#include "cue.hpp"

#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr std::string_view spaces = " \t";

std::string_view trim(std::string_view text) {
    text.remove_prefix(std::min(text.find_first_not_of(spaces), text.size()));
    return text.substr(0, text.find_last_not_of(spaces) + 1);
}

// The name in: FILE "name" BINARY. Without quotes, the last word is the type and the name can hold spaces.
std::string_view file_name(std::string_view rest) {
    if (rest.starts_with('"')) return rest.substr(1, rest.find('"', 1) - 1);
    const size_t type = rest.find_last_of(spaces);
    return type == rest.npos ? rest : trim(rest.substr(0, type));
}

}  // namespace

std::vector<std::string> cue_tracks(std::string_view cue) {
    if (cue.starts_with("\xef\xbb\xbf")) cue.remove_prefix(3);
    std::vector<std::string> tracks;
    while (!cue.empty()) {
        const size_t end = std::min(cue.find_first_of("\r\n"), cue.size());
        const std::string_view line = trim(cue.substr(0, end));
        cue.remove_prefix(std::min(end + 1, cue.size()));
        const size_t word = std::min(line.find_first_of(" \t\""), line.size());
        if (lower(line.substr(0, word)) != "file") continue;
        tracks.emplace_back(file_name(trim(line.substr(word))));
    }
    return tracks;
}

bool cue_matches(std::string_view cue, const std::vector<std::string>& tracks) {
    const std::vector<std::string> named = cue_tracks(cue);
    return !named.empty() && std::ranges::all_of(named, [&](const auto& name) { return std::ranges::contains(tracks, name); });
}

}  // namespace rb
