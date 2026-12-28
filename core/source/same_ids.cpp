#ifndef RB_PSP
#include "same_ids.hpp"

#include "place_names.hpp"
#include "sfo.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr size_t mostGames = 5000;  // then what was seen is forgotten

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_letter(char c) { return lower(c) >= 'a' && lower(c) <= 'z'; }

// Whether a name says that this isn't the game as it was sold.
bool says_changed(std::string_view name) {
    constexpr std::string_view words = "hack hacked hacks mod modded translation translated undub undubbed patch patched update dlc addon "
                                       "demo trial unlock unlocker prototype proto beta";
    const std::string text = lower(name);
    if (text.contains("[t-") || text.contains("[t+") || text.contains("add-on") || text.contains("[h]")) return true;
    for (size_t at = 0; at < text.size();) {
        const size_t start = at;
        while (at < text.size() && (is_letter(text[at]) || is_digit(text[at]))) ++at;
        if (at > start && has_word(words, std::string_view(text).substr(start, at - start))) return true;
        if (at == start) ++at;
    }
    return false;
}

std::string key_for(const Rom& rom) {
    const std::string id = plain_title_id(rom.titleId);
    return id.empty() ? id : rom.platformSlug + " " + id;
}

bool is_disc(std::string_view name) {
    const std::string text = lower(name);
    return text.ends_with(".iso") || text.ends_with(".iso.0");
}

// The id that a disc image has near its start. Nothing when it couldn't be read.
std::optional<std::string> id_of_disc(Files& files, const std::string& path, bool ofPsp) {
    constexpr size_t idBytes = 10;  // such as BLUS-00001
    char id[idBytes];
    size_t got = 0;
    if (files.read(path, ofPsp ? 0x8373 : 0x810, id, sizeof id, got) != FileResult::Ok) return {};
    return plain_title_id(std::string_view(id, got));
}

}  // namespace

std::string plain_title_id(std::string_view text) {
    if (is_content_id(text)) text = text.substr(7, 9);
    if (text.size() == 10 && text[4] == '-') return plain_title_id(std::string(text.substr(0, 4)) + std::string(text.substr(5)));
    std::string id;
    for (const char c : text) {
        if (id.size() == 9 || !(id.size() < 4 ? is_letter(c) : is_digit(c))) return {};
        id += c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
    }
    return id.size() == 9 ? id : std::string();
}

void SameIds::begin(const std::vector<Rom>& roms) {
    listed_.clear();
    if (games_.size() > mostGames) games_.clear();
    for (const Rom& rom : roms)
        if (const std::string key = key_for(rom); !key.empty()) games_[key].insert(rom.id);
}

std::optional<OtherName> SameIds::find(const Rom& rom, const Placement& placed) {
    const std::string key = key_for(rom), id = plain_title_id(rom.titleId);
    const auto seen = games_.find(key);
    if (key.empty() || says_changed(rom.fsName) || says_changed(rom.name) || (seen != games_.end() && seen->second.size() > 1)) return {};
    // Then the player wants only some of its packages, which can be just an add-on.
    if (std::ranges::any_of(rom.files, &RomFile::leftOut)) return {};
    for (const auto& [file, to] : placed.files) {
        if (says_changed(file.name)) continue;
        if (to.check == Check::Package) {
            if (is_installed(id)) return OtherName{true, {}};
            continue;
        }
        const bool ofPsp = rom.platformSlug == "psp";
        if ((!ofPsp && rom.platformSlug != "ps3") || !is_disc(to.name)) continue;
        for (const auto& [name, its] : discs_in(to.folder))
            // Read again: another file can have got this name.
            if (its == id && !says_changed(name) && id_of_disc(files_, to.folder + "/" + name, ofPsp) == id) return OtherName{false, name};
    }
    return {};
}

const SameIds::Discs& SameIds::discs_in(const std::string& folder) {
    Discs& known = discs_[folder];
    if (listed_.contains(folder)) return known;
    std::vector<std::string> names;
    if (files_.list(folder, names) != FileResult::Ok) {
        known.clear();
        return known;
    }
    Discs now;
    for (const std::string& name : names) {
        if (!is_disc(name)) continue;
        const auto before = known.find(name);
        std::optional<std::string> id = before != known.end() ? before->second : id_of_disc(files_, folder + "/" + name, folder.ends_with("/PSPISO"));
        if (id) now.emplace(name, std::move(*id));
    }
    known = std::move(now);
    listed_.insert(folder);
    return known;
}

// HG: a game on the drive. The update of a disc also has a folder with the disc's id.
bool SameIds::is_installed(const std::string& id) {
    constexpr uint64_t mostBytes = 64 << 10;
    const std::string folder = "/dev_hdd0/game/" + id, about = folder + "/PARAM.SFO";
    uint64_t bytes = 0;
    if (files_.size(about, bytes) != FileResult::Ok || bytes > mostBytes) return false;
    std::string text(static_cast<size_t>(bytes), '\0');
    size_t got = 0;
    if (files_.read(about, 0, text.data(), text.size(), got) != FileResult::Ok || got != text.size()) return false;
    const std::optional<Sfo> sfo = read_param_sfo(text);
    return sfo && sfo->discId == id && sfo->category == "HG" && files_.size(folder + "/USRDIR/EBOOT.BIN", bytes) == FileResult::Ok;
}

}  // namespace rb
#endif
