#include "rb/places.hpp"

#include "text.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace rb {
namespace {

constexpr size_t maxNameBytes = 200;
constexpr uint64_t licenceBytes = 16;

constexpr char licenceName[] = "A licence file's name has to be the game's content ID";
constexpr char licenceSize[] = "A licence file has to be exactly 16 bytes";
constexpr char licenceAlone[] = "This game has a licence file but no package";
constexpr char licenceTwice[] = "This game has the same licence file twice";

struct Row {
    std::string_view slugs, endings;  // words with spaces between them
    std::string_view folder;          // empty for a retro platform, which also takes archives
    std::string_view ready;
    Check check;                      // RomHash: only when RomM has a hash
};

constexpr std::string_view install = "Install it from Package Manager on the home screen.";
constexpr std::string_view licensed = "Once its package is installed, start the game from the home screen.";
constexpr std::string_view refresh = "Refresh webMAN's games, then start it from there.";
constexpr std::string_view open = "Open it from your emulator.";
constexpr Row retro(std::string_view slugs, std::string_view endings) {
    return {slugs, endings, "", open, Check::RomHash};
}

constexpr Row rows[] = {
    {"ps3", "pkg", "/dev_hdd0/packages", install, Check::Package},
    {"ps3", "rap", licenceFolder, "", Check::RomHash},
    {"ps3", "iso", "/dev_hdd0/PS3ISO", refresh, Check::SizeOnly},  // RomM never hashes PS3 files
    {"psx", "bin cue iso", "/dev_hdd0/PSXISO", refresh, Check::RomHash},
    {"psp", "iso", "/dev_hdd0/PSPISO", refresh, Check::RomHash},
    retro("nes famicom", "nes unf unif"),
    retro("fds", "fds"),
    retro("snes sfam", "sfc smc"),
    retro("gb", "gb"),
    retro("gbc", "gbc gb"),
    retro("gba", "gba"),
    {"nds", "nds", "/dev_hdd0/salsads", open, Check::RomHash},  // SalsaDS reads no archives
    retro("virtualboy", "vb"),
    retro("pokemon-mini", "min"),
    retro("genesis", "md gen smd bin"),
    retro("sms", "sms"),
    retro("gamegear", "gg"),
    retro("sg1000", "sg"),
    retro("segacd turbografx-cd", "cue bin iso chd"),
    retro("tg16 supergrafx", "pce sgx"),
    retro("atari2600", "a26 bin"),
    retro("atari5200", "a52 bin"),
    retro("atari7800", "a78"),
    retro("lynx", "lnx"),
    retro("jaguar", "j64 jag"),
    retro("atari-st", "st msa stx"),
    retro("neogeoaes neogeomvs arcade", ""),
    retro("neo-geo-pocket neo-geo-pocket-color", "ngp ngc"),
    retro("wonderswan wonderswan-color", "ws wsc"),
    retro("vectrex", "vec"),
    retro("odyssey-2", "bin"),
    retro("intellivision", "int bin"),
    retro("amiga", "adf ipf lha"),
    retro("acpc", "dsk sna"),
    retro("zxs", "tap tzx z80 sna"),
};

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

const Row* row_for(std::string_view slug, std::string_view ending) {
    const std::string wanted = lower(ending);
    for (const Row& row : rows)
        if (has_word(row.slugs, slug) &&
            (has_word(row.endings, wanted) || (row.folder.empty() && has_word("zip 7z", wanted))))
            return &row;
    return nullptr;
}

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

std::string retro_folder(const Folders& folders, const std::string& slug) {
    const auto chosen = folders.retro.find(slug);
    // Only the internal drive: a USB drive can take "Game.sfc" and "game.sfc" for one file.
    constexpr std::string_view drive = "/dev_hdd0/";
    if (chosen != folders.retro.end() && chosen->second.starts_with(drive)) {
        std::string_view path = chosen->second;
        while (path.ends_with('/')) path.remove_suffix(1);
        bool dots = false;
        std::optional<std::string_view> rest = path;
        while (rest) {
            const auto [part, others] = split(*rest, '/');
            dots = dots || part == "." || part == "..";
            rest = others;
        }
        if (path.size() > drive.size() && !dots) return std::string(path);
    }
    return "/dev_hdd0/ROMS/" + slug;
}

bool in_ps3_game(std::string_view folder) {
    std::optional<std::string_view> rest = folder;
    while (rest) {
        const auto [part, others] = split(*rest, '/');
        if (lower(part) == "ps3_game") return true;
        rest = others;
    }
    return false;
}

// A category other than the game itself: DLC, a hack, a manual and so on.
bool extra(const RomFile& file) { return !file.category.empty() && file.category != "game"; }

struct Candidate {
    const RomFile* file;
    const Row* row;       // null when the type is refused
    std::string name;     // the name it is saved as
    std::string refusal;  // empty when it is accepted

    bool is(std::string_view ending) const { return lower(ending_of(name)) == ending; }
};

// Gives each accepted file a name that no other accepted file has.
void name_files(std::vector<Candidate>& candidates) {
    std::set<std::string> wanted, taken;
    std::map<std::string, int> next;  // per name: the numbers below are all in use
    for (const Candidate& c : candidates)
        if (c.refusal.empty()) wanted.insert(numbered(c.name, 1));
    for (Candidate& c : candidates) {
        if (!c.refusal.empty()) continue;
        std::string name = numbered(c.name, 1);
        if (taken.contains(name)) {
            int& number = next.try_emplace(name, 2).first->second;
            do name = numbered(c.name, number++);
            while (taken.contains(name) || wanted.contains(name));  // never another file's own name
        }
        taken.insert(name);
        c.name = std::move(name);
    }
}

// Such as UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP.
bool is_content_id(std::string_view text) {
    constexpr std::string_view form = "AA0000-AAAA00000_00-****************";  // *: a letter or a digit
    return std::ranges::equal(text, form, [](char c, char kind) {
        const bool letter = c >= 'A' && c <= 'Z', digit = c >= '0' && c <= '9';
        return kind == 'A' ? letter : kind == '0' ? digit : kind == '*' ? letter || digit : c == kind;
    });
}

bool licence(const Candidate& c) { return c.row && c.row->folder == licenceFolder; }

// Gives each licence the name the PS3 looks for. A package that the player left out counts: it can be on the PS3 already.
void check_licences(std::vector<Candidate>& candidates) {
    const bool package = std::ranges::any_of(candidates, [](const Candidate& c) {
        return c.refusal.empty() && c.row->check == Check::Package;
    });
    std::set<std::string_view> taken;
    for (Candidate& c : candidates) {
        if (!c.refusal.empty() || !licence(c)) continue;
        const std::string_view name = c.file->name, id = name.substr(0, name.rfind('.'));
        // The server's own name: cleaning can turn another one into a content ID.
        if (!is_content_id(id) || lower(ending_of(name)) != "rap") c.refusal = licenceName;
        else if (c.file->size != licenceBytes) c.refusal = licenceSize;
        else if (!package) c.refusal = licenceAlone;
        else if (!taken.insert(id).second) c.refusal = licenceTwice;
        else c.name = std::string(id) + ".rap";
    }
}

// The ending as it was before cleaning spoiled it, such as "bin" for "bin_".
std::string unspoiled_ending(std::string_view name) {
    std::string ending = lower(ending_of(name));
    ending.erase(ending.find_last_not_of("_ ") + 1);
    return ending;
}
// A disc track the app doesn't save.
bool unsaved_track(std::string_view name) {
    return has_word("wav img mp3 ogg flac ape aiff bin iso", unspoiled_ending(name));
}

// A .cue lists its track files by name, so it and the game's .bin and .iso files are saved unchanged and all together,
// or not at all. Extras stay out of this.
void check_disc_set(std::string_view slug, std::vector<Candidate>& candidates) {
    std::vector<Candidate*> set;
    bool cue = false, track = false, unsaved = false, gone = false, renamed = false;
    for (Candidate& c : candidates) {
        if (extra(*c.file)) continue;
        if (!c.row) {
            unsaved = unsaved || unsaved_track(c.name);
            if (unspoiled_ending(c.name) == "cue" && row_for(slug, "cue")) {
                cue = true;
                (c.file->missing ? gone : renamed) = true;
            }
            continue;
        }
        if (!c.is("cue") && !c.is("bin") && !c.is("iso")) continue;
        set.push_back(&c);
        cue = cue || c.is("cue");
        track = track || !c.is("cue");
        gone = gone || c.file->missing;
        // U+FFFD: the RomM client has already replaced a byte of the name.
        renamed = renamed || (!c.file->missing && (c.name != c.file->name || c.name.find("\uFFFD") != c.name.npos));
    }
    if (!cue) return;
    const char* reason = unsaved   ? "This app can't save all of this disc's tracks"
                         : gone    ? "Part of this disc is missing on the server"
                         : !track  ? "This disc has no track file to download"
                         : renamed ? "This game's disc file names can't be kept on the PS3"
                                   : nullptr;
    if (!reason) return;
    for (Candidate* c : set)
        if (c->refusal.empty()) c->refusal = reason;
}

}  // namespace

bool supported(std::string_view slug, std::string& why) {
    why.clear();
    for (const Row& row : rows)
        if (has_word(row.slugs, slug)) return true;
    why = slug == "ps2" ? "PS2 discs don't start on PS3s with HEN" : "Not supported on this PS3 yet";
    return false;
}

bool is_licence(const Place& place) { return place.folder == licenceFolder && lower(ending_of(place.name)) == "rap"; }

bool only_licences(const Placement& placed) {
    return !placed.files.empty() &&
           std::ranges::all_of(placed.files, [](const auto& file) { return is_licence(file.second); });
}

Placement place(const Rom& rom, const Folders& folders) {
    Placement result;
    std::string why;
    if (supported(rom.platformSlug, why) && rom.platformSlug == "ps3" &&
        std::ranges::any_of(rom.files, [](const RomFile& file) { return in_ps3_game(file.folder); }))
        why = "PS3 folder games aren't supported yet";
    if (!why.empty()) {
        for (const RomFile& file : rom.files) result.refused.emplace_back(file, why);
        return result;
    }

    std::vector<Candidate> candidates;
    for (const RomFile& file : rom.files) {
        std::string name = clean_name(file.name);
        const Row* row = row_for(rom.platformSlug, ending_of(name));
        std::string refusal;
        if (!row)
            refusal = rom.platformSlug == "psx" && lower(ending_of(name)) == "chd" && !extra(file) ? ps1Chd : badType;
        else if (extra(file) && row->check != Check::Package && row->folder != licenceFolder)
            refusal = extraFile;
        else if (file.missing)
            refusal = "Missing on the server";
        candidates.push_back({&file, row, std::move(name), std::move(refusal)});
    }
    check_licences(candidates);
    name_files(candidates);
    check_disc_set(rom.platformSlug, candidates);
    std::ranges::stable_partition(candidates, [](const Candidate& c) { return !c.is("cue"); });
    // First, because it is tiny: a problem with it shows before gigabytes have arrived.
    std::ranges::stable_partition(candidates, [](const Candidate& c) { return c.refusal.empty() && licence(c); });

    for (const Candidate& c : candidates) {
        if (c.file->leftOut) continue;
        if (!c.refusal.empty()) {
            result.refused.emplace_back(*c.file, c.refusal);
            continue;
        }
        const Row& row = *c.row;
        Check check = row.check;
        if (c.is("zip") || c.is("7z") || c.is("chd") ||
            (check == Check::RomHash && c.file->sha1.empty() && c.file->md5.empty()))
            check = Check::SizeOnly;
        const std::string folder = row.folder.empty() ? retro_folder(folders, rom.platformSlug) : std::string(row.folder);
        result.files.emplace_back(*c.file, Place{folder, c.name, check});
    }
    // In table order, each message once.
    for (const Row& row : rows)
        if (result.whenReady.find(row.ready) == std::string::npos &&
            std::ranges::any_of(candidates, [&](const Candidate& c) {
                return c.refusal.empty() && !c.file->leftOut && c.row == &row;
            }))
            result.whenReady += (result.whenReady.empty() ? "" : " ") + std::string(row.ready);
    if (only_licences(result)) result.whenReady = licensed;
    return result;
}

}  // namespace rb
