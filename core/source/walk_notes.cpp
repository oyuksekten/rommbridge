#include "walk_notes.hpp"

#include "rb/sha1.hpp"
#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr size_t mostBytes = 64 << 10;  // far more than a server with a thousand consoles needs

}  // namespace

std::string notes_path(std::string_view folder, std::string_view what, const std::string& origin) {
    Sha1 hash;
    hash.add(origin.data(), origin.size());
    return std::string(folder) + "/all-" + std::string(what) + "-" + hex(hash.done().data(), 8) + ".txt";
}

std::string notes_text(const WalkNotes& notes) {
    std::string text = "percent " + std::to_string(notes.percent) + "\n";
    if (notes.perHour > 0) text += "in an hour " + std::to_string(notes.perHour) + "\n";
    for (const auto& [console, games] : notes.without)
        if (games > 0) text += "without " + std::to_string(console) + " " + std::to_string(games) + "\n";
    if (notes.chosen)
        for (const int console : *notes.chosen) text += "chosen " + std::to_string(console) + "\n";
    return text;
}

WalkNotes notes_from(std::string_view text) {
    WalkNotes notes;
    while (!text.empty()) {
        const std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(line.size() + 1, text.size()));
        const auto after = [&](std::string_view word) { return line.starts_with(word) ? line.substr(word.size()) : std::string_view(); };
        if (const auto percent = number<int>(after("percent "))) notes.percent = std::clamp(*percent, 0, 99);
        if (const auto rate = number<uint32_t>(after("in an hour "))) notes.perHour = *rate;
        if (const auto id = number<int>(after("chosen "))) {
            if (!notes.chosen) notes.chosen.emplace();
            notes.chosen->insert(*id);
        }
        const auto [console, games] = split(after("without "), ' ');
        if (const auto id = number<int>(console), count = number<int>(games.value_or("")); id && count && *count > 0)
            notes.without[*id] = static_cast<size_t>(*count);
    }
    return notes;
}

bool load_notes(Files& files, const std::string& path, WalkNotes& notes) {
    uint64_t size = 0;
    const FileResult result = files.size(path, size);
    if (result == FileResult::Failed) return false;
    notes = {};
    if (result == FileResult::Missing || size > mostBytes) return true;
    std::string text(static_cast<size_t>(size), '\0');
    size_t got = 0;
    if (size > 0 && files.read(path, 0, text.data(), text.size(), got) != FileResult::Ok) return false;
    notes = notes_from(std::string_view(text).substr(0, got));
    return true;
}

}  // namespace rb
