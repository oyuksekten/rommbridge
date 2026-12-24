#include "place_names.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr char noGame[] = "This zip has no game for this console.";
constexpr char manyTracks[] = "This zip has more than 99 tracks. Unpack it on a PC.";
constexpr size_t mostTracks = 99;  // of a CD
constexpr char severalGames[] = "This zip has several games. Unpack it on a PC.";

}  // namespace

bool has_word(std::string_view words, std::string_view word) {
    std::optional<std::string_view> rest = words;
    while (rest) {
        const auto [first, others] = split(*rest, ' ');
        if (!word.empty() && first == word) return true;
        rest = others;
    }
    return false;
}

// Without the dot, in the name's own case; empty without one.
std::string_view ending_of(std::string_view name) {
    const size_t dot = name.rfind('.');
    return dot == name.npos ? std::string_view() : name.substr(dot + 1);
}

std::string_view stem_of(std::string_view name) { return name.substr(0, name.rfind('.')); }

// Cuts so that the result with `tail` after it fits in a name, without splitting a UTF-8 letter.
std::string fit(std::string_view stem, const std::string& tail) {
    size_t length = maxNameBytes - tail.size();  // tail is a number and an accepted ending, so it is short
    if (stem.size() <= length) return std::string(stem) + tail;
    while (length > 0 && (static_cast<unsigned char>(stem[length]) & 0xc0) == 0x80) --length;
    return std::string(stem.substr(0, length)) + tail;
}

// A name that can only be a file in the folder it is put in, before it is cut to length.
std::string clean_name(std::string_view text) {
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = text[i];
        const unsigned char next = i + 1 < text.size() ? text[i + 1] : 0;
        if (c == 0xc2 && next >= 0x80 && next < 0xa0) {  // a C1 control character
            result += '_';
            ++i;
        } else if (c < 0x20 || c == 0x7f || std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos) {
            result += '_';
        } else {
            result += static_cast<char>(c);
        }
    }
    result.erase(0, result.find_first_not_of(' '));
    result.erase(result.find_last_not_of(" .") + 1);
    if (!ending_of(result).empty() && result.rfind('.') == 0) result.insert(0, "game");
    return result;
}

// The name, cut to length, with " (number)" before its ending when number is over 1.
std::string numbered(const std::string& name, int number) {
    const size_t dot = name.rfind('.');
    const std::string suffix = number > 1 ? " (" + std::to_string(number) + ")" : "";
    return fit(std::string_view(name).substr(0, dot), suffix + name.substr(dot));
}

std::string folder_below(std::string_view root, std::string_view chosen) {
    if (!chosen.starts_with(root)) return {};
    while (chosen.ends_with('/')) chosen.remove_suffix(1);
    std::optional<std::string_view> rest = chosen;
    while (rest) {
        const auto [part, others] = split(*rest, '/');
        if (part == "." || part == "..") return {};
        rest = others;
    }
    return chosen.size() > root.size() ? std::string(chosen) : std::string();
}

bool same_file(const Place& a, const Place& b) {
    if (same_name(a.folder, b.folder) && same_name(a.name, b.name)) return true;
    if (!is_unpacked(a) && !is_unpacked(b)) return false;
    const auto folder = [](const Place& place) -> const std::string& {
        return is_unpacked(place) ? place.gameFolder : place.folder;
    };
    return same_name(folder(a), folder(b)) && same_name(stem_of(a.name), stem_of(b.name));
}

std::string with_small_ending(const std::string& name) {
    const std::string_view ending = ending_of(name);
    return name.substr(0, name.size() - ending.size()) + lower(ending);
}

std::vector<std::string> game_paths(std::string_view slug, const Place& zip) {
    std::vector<std::string> paths;
    std::optional<std::string_view> rest = zip_endings(slug);
    while (rest) {
        const auto [ending, others] = split(*rest, ' ');
        if (!ending.empty()) paths.push_back(zip.gameFolder + "/" + std::string(stem_of(zip.name)) + "." + std::string(ending));
        rest = others;
    }
    return paths;
}

std::string choose_games(std::string_view slug, const Place& zip, const std::vector<std::string>& names, std::vector<Unpacked>& games) {
    games.clear();
    const std::string_view endings = zip_endings(slug);
    std::optional<Unpacked> cue;
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string_view whole = names[i], name = whole.substr(whole.find_last_of("/\\") + 1);
        // What a Mac adds for each file has the same ending as the file.
        if (whole.starts_with("__MACOSX/") || name.starts_with("._")) continue;
        if (!has_word(endings, lower(ending_of(name)))) continue;
        if (lower(ending_of(name)) != "cue") {
            games.push_back({i, std::string(name)});
            continue;
        }
        if (cue) return severalGames;
        cue = {i, ""};
    }
    if (games.empty() && !cue) return noGame;
    const auto named = [&](std::string_view ending) { return std::string(stem_of(zip.name)) + "." + std::string(ending); };
    if (!cue) {
        if (games.size() > 1) return severalGames;
        games[0].name = named(lower(ending_of(games[0].name)));
        return {};
    }
    if (games.size() > mostTracks) return manyTracks;
    // The .cue names its tracks, so they keep their own names.
    std::set<std::string_view> tracks;
    for (const Unpacked& game : games) {
        const std::string ending = lower(ending_of(game.name));
        if ((ending != "bin" && ending != "iso") || !tracks.insert(game.name).second) return severalGames;
        if (game.name.size() > maxNameBytes || clean_name(game.name) != game.name || game.name.contains("\uFFFD")) return keepsNoNames;
    }
    cue->name = named("cue");
    games.push_back(std::move(*cue));
    return {};
}

std::vector<std::string> ps3gba_covers(const std::string& game) {
    const std::string ending = lower(ending_of(game)), stem(stem_of(game));
    if (ending == "gba") return {stem + ".png"};
    if (ending == "gb" || ending == "gbc") return {game + ".png", stem + ".png"};
    return {};
}

bool is_licence(const Place& place) { return place.folder == licenceFolder && lower(ending_of(place.name)) == "rap"; }

bool only_licences(const Placement& placed) {
    return !placed.files.empty() &&
           std::ranges::all_of(placed.files, [](const auto& file) { return is_licence(file.second); });
}

}  // namespace rb
