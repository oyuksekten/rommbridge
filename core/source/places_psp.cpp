// The PSP's table of where games go. The PS3's is in places.cpp.
#ifdef RB_PSP
#include "place_names.hpp"
#include "rb/identity.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr char tooLarge[] = "The " RB_STORAGE " can't hold files of 4 GB or more.";
constexpr std::string_view retroArch = "Open it in RetroArch.";
constexpr std::string_view slowSnes = "SNES games can run slowly on a PSP.";

enum class Kind { Disc, Eboot, Retro };
struct Row {
    std::string_view slugs, endings;  // words with spaces between them. A Retro row also takes zips
    Kind kind;
    std::string_view ready = {};  // of a Retro row: what the others say depends on the drive
    bool proven = true;           // false: nobody has seen it work on a PSP yet
};
constexpr Row retro(std::string_view slugs, std::string_view endings) { return {slugs, endings, Kind::Retro, retroArch}; }
constexpr Row unproven(std::string_view slugs, std::string_view endings, std::string_view ready) {
    return {slugs, endings, Kind::Retro, ready, false};
}

constexpr Row rows[] = {
    {"psp", "iso cso zso jso dax", Kind::Disc},
    {"psp psx", "pbp", Kind::Eboot},
    retro("gb", "gb"),
    retro("gbc", "gbc gb"),
    retro("gba", "gba"),
    retro("nes famicom", "nes unf unif"),
    retro("fds", "fds"),
    retro("snes sfam", "sfc smc fig"),
    retro("genesis", "md gen smd bin"),
    retro("sms", "sms"),
    retro("gamegear", "gg"),
    retro("sg1000", "sg"),
    retro("wonderswan wonderswan-color", "ws wsc"),
    retro("lynx", "lnx"),
    retro("atari7800", "a78"),
    retro("tg16", "pce"),
    retro("neo-geo-pocket neo-geo-pocket-color", "ngp ngc"),
    unproven("atari2600", "a26 bin", "Open it in PSP2600."),
    unproven("n64", "z64 n64 v64", "Open it in DaedalusX64."),
    unproven("atari5200", "a52 bin", retroArch),
    unproven("colecovision", "col", retroArch),
    unproven("c64", "d64 t64 crt", "Open it in VICE."),
    unproven("segacd", "chd", retroArch),
};
using Candidate = CandidateOf<Row>;

bool offered(const Row& row) {
#ifndef __psp__
    if (unprovenForTest) return true;
#endif
    return row.proven;
}

const Row* row_for(std::string_view slug, std::string_view ending) {
    const std::string wanted = lower(ending);
    for (const Row& row : rows)
        if (offered(row) && has_word(row.slugs, slug) &&
            (has_word(row.endings, wanted) || (row.kind == Kind::Retro && wanted == "zip")))
            return &row;
    return nullptr;
}

// Cleaned for use as one folder's name. Empty when nothing is left of it.
std::string folder_name(std::string_view text) { return clean_name(fit(clean_name(text), "")); }

// The files that an EBOOT can come with, by the names they are saved as. Empty for every other file.
std::string_view beside_eboot(std::string_view name) {
    for (const std::string_view companion : {"KEYS.BIN", "DOCUMENT.DAT"})
        if (same_text(name, companion)) return companion;
    return {};
}

// The folders of a PSP's games, with the usual ones for those that aren't chosen or can't be used.
Folders folders_of(const Folders& chosen) {
    Folders result = chosen;
    if (result.drive != "ms0:" && result.drive != "ef0:") result.drive = games_drive();
    const auto use = [](std::string& folder, const std::string& usual) {
        std::string good = folder_below("ms0:/", folder);
        if (good.empty()) good = folder_below("ef0:/", folder);
        folder = good.empty() ? usual : good;
    };
    use(result.discs, result.drive + "/ISO");
    use(result.psOne, result.drive + "/PSP/GAME");
    use(result.pspEboots, result.drive + "/PSP/GAME");
    for (auto& [slug, folder] : result.retro) use(folder, "");
    return result;
}

std::string retro_folder(const Rom& rom, const Folders& folders) {
    const auto chosen = folders.retro.find(rom.platformSlug);
    if (chosen != folders.retro.end() && !chosen->second.empty()) return chosen->second;
    std::string console = folder_name(rom.consoleFolder);
    if (console.empty()) console = folder_name(rom.platformSlug);
    return folders.drive + "/ROMs/" + console;
}

// The folder of each accepted EBOOT and of the files beside it, by their place in candidates; empty for the others.
// A file with no EBOOT to go with is refused.
std::vector<std::string> eboot_folders(const Rom& rom, const Folders& folders, std::vector<Candidate>& candidates) {
    std::vector<std::string> result(candidates.size());
    std::vector<size_t> eboots;
    std::set<std::string> taken;
    const std::string& root = rom.platformSlug == "psx" ? folders.psOne : folders.pspEboots;
    const auto eboot = [](const Candidate& c) { return c.row && c.row->kind == Kind::Eboot; };
    for (size_t i = 0; i < candidates.size(); ++i) {
        const Candidate& c = candidates[i];
        if (!c.refusal.empty() || !eboot(c) || !beside_eboot(c.name).empty()) continue;
        std::string name = is_disc_id(c.file->discId) ? c.file->discId : folder_name(rom.name);
        if (name.empty()) name = folder_name(stem_of(c.file->name));
        if (name.empty()) name = "game";
        std::string own = name;
        for (int number = 2; !taken.insert(name_key(own)).second; ++number)
            own = fit(name, " (" + std::to_string(number) + ")");
        result[i] = root + "/" + own;
        eboots.push_back(i);
    }
    std::set<std::string> there;  // the files beside, each once in a folder
    for (size_t i = 0; i < candidates.size(); ++i) {
        Candidate& c = candidates[i];
        if (!c.refusal.empty() || !eboot(c) || beside_eboot(c.name).empty()) continue;
        auto own = std::ranges::find_if(eboots, [&](size_t at) { return candidates[at].file->folder == c.file->folder; });
        if (own == eboots.end() && eboots.size() == 1) own = eboots.begin();
        if (own == eboots.end()) c.refusal = badType;
        else if (!there.insert(result[*own] + "/" + c.name).second) c.refusal = extraFile;
        else result[i] = result[*own];
    }
    return result;
}

}  // namespace

std::string_view zip_endings(std::string_view slug) {
    const Row* row = row_for(slug, "zip");
    return row ? row->endings : std::string_view();
}

bool supported(std::string_view slug, std::string& why) {
    why.clear();
    for (const Row& row : rows)
        if (offered(row) && has_word(row.slugs, slug)) return true;
    why = "Not supported on the PSP yet";
    return false;
}

Placement place(const Rom& rom, const Folders& chosen) {
    Placement result;
    std::string why;
    if (!supported(rom.platformSlug, why)) {
        for (const RomFile& file : rom.files) result.refused.emplace_back(file, why);
        return result;
    }
    const Folders folders = folders_of(chosen);
    const Row* eboot = row_for(rom.platformSlug, "pbp");

    std::vector<Candidate> candidates;
    for (const RomFile& file : rom.files) {
        std::string name = clean_name(file.name);
        const std::string ending = lower(ending_of(name));  // of the file, also when its name changes below
        const Row* row = row_for(rom.platformSlug, ending);
        std::string refusal;
        if (const std::string_view companion = beside_eboot(name); eboot && !companion.empty()) {
            row = eboot;
            name = companion;
        } else if (row && row->kind == Kind::Eboot) {
            name = "EBOOT.PBP";
        }
        const bool fixed = row && row->kind == Kind::Eboot;
        if (!row)
            refusal = extra(file) ? badType
                      : rom.platformSlug == "psx" && has_word("chd bin cue iso img", ending) ? ps1Chd
                      : ending == "7z" && !zip_endings(rom.platformSlug).empty()             ? unpackOnPc
                                                                                             : badType;
        else if (extra(file))
            refusal = extraFile;
        else if (file.missing)
            refusal = missingFile;
        else if (file.size > largestFile)
            refusal = tooLarge;
        candidates.push_back({&file, row, std::move(name), std::move(refusal), fixed});
    }
    name_files(candidates);
    const std::vector<std::string> own = eboot_folders(rom, folders, candidates);

    for (size_t i = 0; i < candidates.size(); ++i) {
        const Candidate& c = candidates[i];
        if (c.file->leftOut) continue;
        if (!c.refusal.empty()) {
            result.refused.emplace_back(*c.file, c.refusal);
            continue;
        }
        const Row& row = *c.row;
        Place to{own[i], c.name, check_of(c, Check::RomHash)};
        if (row.kind == Kind::Disc) to.folder = folders.discs;
        if (row.kind == Kind::Retro) {
            to.folder = retro_folder(rom, folders);
            if (c.unpacked()) to.gameFolder = to.folder;
        }
        const std::string_view game = to.folder.starts_with("ef0:") ? "Start it from Game > System Storage."
                                                                    : "Start it from Game > Memory Stick.";
        add_ready(result.whenReady, row.kind == Kind::Retro ? row.ready : game);
        if (has_word(row.slugs, "snes")) add_ready(result.whenReady, slowSnes);
        result.files.emplace_back(*c.file, std::move(to));
    }
    return result;
}

}  // namespace rb
#endif
