#include "continue_game.hpp"

#ifdef RB_PSP
#include "place_names.hpp"
#include "text.hpp"

#include <algorithm>
#include <map>

namespace rb {

std::vector<Started> started_games(const PlayedGames& played, const MyGames& romms, const OwnGames& own) {
    std::vector<Started> found;
    std::map<std::string, size_t> files;  // of those that aren't a known game of this server, with their places in found
    for (const Played& one : played.games()) {
        int id = 0;
        if (!is_own_key(one.game)) {
            const auto [server, rom] = split(one.game, ':');
            const auto known = number<int>(rom.value_or(""));
            if (known && *known > 0 && server == romms.server() && romms.has(*known)) id = *known;
        }
        if (id == 0 && (one.file.empty() || !files.try_emplace(name_key(one.file), found.size()).second)) continue;
        found.push_back({id, one.turn});
    }
    // One file on the stick is one game, whatever it was when it was started: of another server, or not RomM's.
    if (!files.empty())
        own.each_shown([&](const MoreGames::More& game) {
            if (const auto file = files.find(name_key(own.file(game.id))); file != files.end()) found[file->second].id = game.id;
        });
    std::erase_if(found, [](const Started& one) { return one.id == 0; });
    if (found.size() > mostStarted) found = {found.begin(), found.begin() + mostStarted};
    return found;
}

const Played* played_at(const PlayedGames& played, uint32_t turn) {
    const auto found = std::ranges::find(played.games(), turn, &Played::turn);
    return found == played.games().end() ? nullptr : &*found;
}

const GameFile* same_file(bool onlyOne, const std::vector<GameFile>& files, const std::string& last) {
    if (onlyOne && files.size() == 1) return &files[0];
    const auto same = std::ranges::find_if(files, [&](const GameFile& file) { return same_name(file.path, last); });
    if (same != files.end()) return &*same;
    const auto stem = [](std::string_view path) {
        constexpr std::string_view eboot = "/EBOOT.PBP";  // all of them have this name, so theirs is the folder's
        if (path.size() > eboot.size() && same_name(path.substr(path.size() - eboot.size()), eboot)) path.remove_suffix(eboot.size());
        return std::string(stem_of(path.substr(path.rfind('/') + 1)));
    };
    const auto alike = [&](const GameFile& file) { return same_name(stem(file.path), stem(last)); };
    return std::ranges::count_if(files, alike) == 1 ? &*std::ranges::find_if(files, alike) : nullptr;
}

std::string with_name(const std::string& problem, const std::string& name) {
    constexpr std::string_view start = "This game";
    constexpr size_t longest = 48;  // bytes, so that the reason is never cut off
    if (!problem.starts_with(start)) return problem;
    std::string shown = name;
    if (shown.size() > longest) {
        size_t end = longest;
        while (end > 0 && (static_cast<uint8_t>(shown[end]) & 0xC0) == 0x80) --end;  // not in the middle of a letter
        shown.resize(end);
        while (shown.ends_with(' ')) shown.pop_back();
        shown += "\u2026";
    }
    return shown + problem.substr(start.size());
}

}  // namespace rb
#endif
