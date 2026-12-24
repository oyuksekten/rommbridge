#include "rb/places.hpp"

#include "rb/console.hpp"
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
    std::string_view folder;          // for a retro platform only where its emulator needs one, see folders_for
    std::string_view ready;
    Check check;                      // RomHash: only when RomM has a hash
    std::string_view archives = {};   // only of a retro platform
};

constexpr std::string_view install = "Install it from Package Manager on the home screen.";
constexpr std::string_view licensed = "Once its package is installed, start the game from the home screen.";
#ifdef RB_PSP
constexpr std::string_view refresh = "Start it from Game > Memory Stick.";
#else
constexpr std::string_view refresh = "Refresh webMAN's games, then start it from there.";
#endif
constexpr std::string_view open = "Open it from your emulator.";
constexpr std::string_view unpackFirst = "Unpack it on a PC first, then open it from your emulator.";
constexpr char unpackOnPc[] = "A .7z file has to be unpacked on a PC first";
constexpr Row retro(std::string_view slugs, std::string_view endings, std::string_view folder = {}) {
    return {slugs, endings, folder, open, Check::RomHash, "zip 7z"};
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
    retro("gb", "gb", ps3gbaGames),
    retro("gbc", "gbc gb", ps3gbaGames),
    retro("gba", "gba", ps3gbaGames),
    {"nds", "nds", "/dev_hdd0/salsads", open, Check::RomHash, "zip"},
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
    retro("neogeoaes neogeomvs arcade", ""),  // their emulators need the zips as they are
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
    for (const Row& row : rows) {
        if (!hasLicences && row.folder == licenceFolder) continue;  // only a PS3 takes them
        if (has_word(row.slugs, slug) && (has_word(row.endings, wanted) || has_word(row.archives, wanted))) return &row;
    }
    return nullptr;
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

// Empty without one that can be used.
std::string chosen_folder(const Folders& folders, const std::string& slug) {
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
    return {};
}
// Of a retro platform. An emulator with a folder of its own reads only unpacked games there, so archives stay out of it.
struct RetroFolders {
    std::string games, archives;
};
RetroFolders folders_for(const Row& row, const Folders& folders, const std::string& slug) {
    std::string chosen = chosen_folder(folders, slug);
    if (!chosen.empty()) return {chosen, chosen};
    std::string usual = "/dev_hdd0/ROMS/" + slug;
    return {row.folder.empty() ? usual : std::string(row.folder), usual};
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
    bool unpacked() const { return row && is("zip") && !row->endings.empty(); }
};

// The names of some files. A zip that is unpacked also needs its name with every other ending.
class Names {
public:
    void add(const std::string& name, bool unpacked) {
        all_.insert(name);
        const std::string stem(stem_of(name));
        stems_.insert(stem);
        if (unpacked) zips_.insert(stem);
    }
    bool have(const std::string& name, bool unpacked) const {
        const std::string stem(stem_of(name));
        return all_.contains(name) || zips_.contains(stem) || (unpacked && stems_.contains(stem));
    }

private:
    std::set<std::string> all_, stems_, zips_;
};

// Gives each accepted file a name that no other accepted file has.
void name_files(std::vector<Candidate>& candidates) {
    Names wanted, taken;
    std::map<std::string, int> next;  // per name: the numbers below are all in use
    for (const Candidate& c : candidates)
        if (c.refusal.empty()) wanted.add(numbered(c.name, 1), c.unpacked());
    const auto give = [&](Candidate& c) {
        const bool unpacked = c.unpacked();
        std::string name = numbered(c.name, 1);
        if (taken.have(name, unpacked)) {
            int& number = next.try_emplace(name, 2).first->second;
            do name = numbered(c.name, number++);
            while (taken.have(name, unpacked) || wanted.have(name, unpacked));  // never another file's own name
        }
        taken.add(name, unpacked);
        c.name = std::move(name);
    };
    // Zips last: the names of the others can matter, such as those of a disc's tracks.
    for (const bool unpacked : {false, true})
        for (Candidate& c : candidates)
            if (c.refusal.empty() && c.unpacked() == unpacked) give(c);
}

// Such as UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP.
bool is_content_id(std::string_view text) {
    constexpr std::string_view form = "AA0000-AAAA00000_00-****************";  // *: a letter or a digit
    return std::ranges::equal(text, form, [](char c, char kind) {
        const bool letter = c >= 'A' && c <= 'Z', digit = c >= '0' && c <= '9';
        return kind == 'A' ? letter : kind == '0' ? digit : kind == '*' ? letter || digit : c == kind;
    });
}

constexpr char keepsNoNames[] = "This game's disc file names can't be kept on the " RB_DEVICE;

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
                         : renamed ? keepsNoNames
                                   : nullptr;
    if (!reason) return;
    for (Candidate* c : set)
        if (c->refusal.empty()) c->refusal = reason;
}

constexpr char noGame[] = "This zip has no game for this console.";
constexpr char manyTracks[] = "This zip has more than 99 tracks. Unpack it on a PC.";
constexpr size_t mostTracks = 99;  // of a CD
constexpr char severalGames[] = "This zip has several games. Unpack it on a PC.";

}  // namespace

bool same_file(const Place& a, const Place& b) {
    if (a.folder == b.folder && a.name == b.name) return true;
    if (!is_unpacked(a) && !is_unpacked(b)) return false;
    const auto folder = [](const Place& place) -> const std::string& {
        return is_unpacked(place) ? place.gameFolder : place.folder;
    };
    return folder(a) == folder(b) && stem_of(a.name) == stem_of(b.name);
}

std::string with_small_ending(const std::string& name) {
    const std::string_view ending = ending_of(name);
    return name.substr(0, name.size() - ending.size()) + lower(ending);
}

std::vector<std::string> game_paths(std::string_view slug, const Place& zip) {
    std::vector<std::string> paths;
    const Row* row = row_for(slug, "zip");
    std::optional<std::string_view> rest = row ? row->endings : std::string_view();
    while (rest) {
        const auto [ending, others] = split(*rest, ' ');
        if (!ending.empty()) paths.push_back(zip.gameFolder + "/" + std::string(stem_of(zip.name)) + "." + std::string(ending));
        rest = others;
    }
    return paths;
}

std::string choose_games(std::string_view slug, const Place& zip, const std::vector<std::string>& names, std::vector<Unpacked>& games) {
    games.clear();
    const Row* row = row_for(slug, "zip");
    std::optional<Unpacked> cue;
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string_view whole = names[i], name = whole.substr(whole.find_last_of("/\\") + 1);
        // What a Mac adds for each file has the same ending as the file.
        if (whole.starts_with("__MACOSX/") || name.starts_with("._")) continue;
        if (!row || !has_word(row->endings, lower(ending_of(name)))) continue;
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

bool supported(std::string_view slug, std::string& why) {
    why.clear();
    for (const Row& row : rows)
        if (has_word(row.slugs, slug)) return true;
#ifdef RB_PSP
    why = "Not supported on the PSP yet";
#else
    why = slug == "ps2" ? "PS2 discs don't start on PS3s with HEN" : "Not supported on this PS3 yet";
#endif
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
            refusal = extra(file)                                                            ? badType
                      : rom.platformSlug == "psx" && lower(ending_of(name)) == "chd"         ? ps1Chd
                      : row_for(rom.platformSlug, "zip") && lower(ending_of(name)) == "7z" ? unpackOnPc
                                                                                             : badType;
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
        Place to{std::string(row.folder), c.name, check};
        if (!row.archives.empty()) {
            RetroFolders retro = folders_for(row, folders, rom.platformSlug);
            to.folder = has_word(row.archives, lower(ending_of(c.name))) ? retro.archives : retro.games;
            if (c.unpacked()) to.gameFolder = std::move(retro.games);
        }
        result.files.emplace_back(*c.file, std::move(to));
    }
    // In table order, each message once.
    const auto say = [&](std::string_view ready) {
        if (result.whenReady.find(ready) == std::string::npos)
            result.whenReady += (result.whenReady.empty() ? "" : " ") + std::string(ready);
    };
    for (const Row& row : rows)
        for (const bool packed : {false, true})
            if (std::ranges::any_of(candidates, [&](const Candidate& c) {
                    return c.refusal.empty() && !c.file->leftOut && c.row == &row && (c.is("7z") && !row.endings.empty()) == packed;
                }))
                say(packed ? unpackFirst : row.ready);
    if (only_licences(result)) result.whenReady = licensed;
    return result;
}

}  // namespace rb
