// The PSP's table of where games go. The PS3's is in places.cpp.
#ifdef RB_PSP
#include "place_names.hpp"
#include "rb/identity.hpp"

#include <algorithm>
#include <tuple>

namespace rb {
namespace {

constexpr char tooLarge[] = "The " RB_STORAGE " can't hold files of 4 GB or more.";
constexpr std::string_view retroArch = "Open it in RetroArch.";
constexpr std::string_view adhoc = "Open it in GBAdhoc.";  // RetroArch's Game Boy cores turn the PSP off
constexpr std::string_view slowSnes = "SNES games can run slowly on a PSP.";

enum class Kind { Disc, Eboot, Retro };
struct Row {
    std::string_view slugs, endings;  // words with spaces between them. A Retro row also takes zips
    Kind kind;
    std::string_view ready = {};  // of a Retro row: what the others say depends on the drive
    bool proven = true;           // false: nobody has seen it work on a PSP yet
};
constexpr Row retro(std::string_view slugs, std::string_view endings, std::string_view ready = retroArch) { return {slugs, endings, Kind::Retro, ready}; }
constexpr Row unproven(std::string_view slugs, std::string_view endings, std::string_view ready) {
    return {slugs, endings, Kind::Retro, ready, false};
}

constexpr Row rows[] = {
    {"psp", discEndings, Kind::Disc},
    {"psp psx", "pbp", Kind::Eboot},
    retro("gb", "gb", adhoc),
    retro("gbc", "gbc gb", adhoc),
    retro("gba", "gba", adhoc),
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

// Folders in PSP/GAME that aren't a game's, so no game's name may be theirs.
bool reserved_folder(std::string_view name) {
    const std::string small = lower(name);
    return program_in(name, true) != name.npos || small.starts_with("cat_") || has_word("update retroarch", small);
}

// The name with the number after it. A program's word that is still in it, also one that only the cut made, gets a "_"
// after its first letter, so that the scan lists the folder: "Alpha A_RK (2)".
std::string numbered_folder(std::string name, int number) {
    const std::string tail = " (" + std::to_string(number) + ")";
    std::string own = fit(name, tail);
    for (size_t at; (at = program_in(own, true)) != own.npos; own = fit(name, tail)) name.insert(at + 1, "_");
    return own;
}

// The folder of each accepted EBOOT and of the files beside it, by their place in candidates; empty for the others.
// A file beside goes only with the one EBOOT of its own folder on the server; else it is refused.
std::vector<std::string> eboot_folders(const Rom& rom, const Folders& folders, std::vector<Candidate>& candidates) {
    std::vector<std::string> result(candidates.size());
    const auto of_eboots = [](const Candidate& c) { return c.row && c.row->kind == Kind::Eboot; };
    std::vector<size_t> eboots, besides;  // the refused EBOOTs too
    for (size_t i = 0; i < candidates.size(); ++i)
        if (of_eboots(candidates[i])) (beside_eboot(candidates[i].name).empty() ? eboots : besides).push_back(i);
    // By where they are on the server, so that the order of the files doesn't change who gets which number.
    std::ranges::sort(eboots, {}, [&](size_t at) {
        const RomFile& file = *candidates[at].file;
        return std::tie(file.folder, file.name, file.id);
    });

    const std::string& root = rom.platformSlug == "psx" ? folders.psOne : folders.pspEboots;
    std::set<std::string> taken;
    for (const size_t at : eboots) {
        const Candidate& c = candidates[at];
        if (!c.refusal.empty()) continue;
        std::string name = c.file->discId;
        if (!is_disc_id(name)) {
            name = folder_name(rom.name);
            if (name.empty()) name = folder_name(stem_of(c.file->name));
            if (name.empty()) name = "game";
            if (reserved_folder(name)) taken.insert(name_key(name));
        }
        std::string own = name;
        for (int number = 2; !taken.insert(name_key(own)).second; ++number)
            own = numbered_folder(name, number);
        result[at] = root + "/" + own;
    }

    std::map<std::string, int> wanted;  // accepted files beside, by where they would go
    std::vector<std::pair<size_t, std::string>> paired;
    for (const size_t at : besides) {
        Candidate& c = candidates[at];
        if (!c.refusal.empty()) continue;
        const auto here = [&](size_t eboot) { return candidates[eboot].file->folder == c.file->folder; };
        const auto own = std::ranges::find_if(eboots, here);
        if (std::ranges::count_if(eboots, here) != 1 || !candidates[*own].refusal.empty() || candidates[*own].file->leftOut) {
            c.refusal = badType;
            continue;
        }
        result[at] = result[*own];
        const std::string target = result[at] + "/" + c.name;
        if (!c.file->leftOut) ++wanted[target];
        paired.emplace_back(at, target);
    }
    for (const auto& [at, target] : paired)
        if (wanted[target] > 1) candidates[at].refusal = extraFile;
    return result;
}

}  // namespace

Folders with_usual_folders(const Folders& chosen) {
    Folders result = chosen;
    if (!std::ranges::contains(gameDrives, result.drive)) result.drive = games_drive();
    const auto use = [](std::string& folder, const std::string& usual) {
        std::string good;
        for (const std::string_view drive : gameDrives)
            if (good.empty()) good = folder_below(std::string(drive) + "/", folder);
        folder = good.empty() ? usual : good;
    };
    use(result.discs, result.drive + "/ISO");
    use(result.psOne, result.drive + "/PSP/GAME");
    use(result.pspEboots, result.drive + "/PSP/GAME");
    for (auto& [slug, folder] : result.retro) use(folder, "");
    return result;
}

std::string console_folder(const std::string& slug, const std::string& folder, const Folders& folders) {
    const auto chosen = folders.retro.find(slug);
    if (chosen != folders.retro.end() && !chosen->second.empty()) return chosen->second;
    std::string console = folder_name(folder);
    if (console.empty()) console = folder_name(slug);
    return folders.drive + "/ROMs/" + console;
}

size_t program_in(std::string_view name, bool folder) {
    const std::string small = lower(name);
    for (const std::string_view app : {"savebridge", "rommbridge"})
        if (const size_t at = small.find(app); at != small.npos) return at;
    if (has_word("cat_apps cat_utilities cat_emulators", small)) return 0;
    if (!folder) return name.npos;
    // ARK as a word of its own, so not "Parkour", or FasterARK.
    const auto letter = [&](size_t at) { return at < small.size() && small[at] >= 'a' && small[at] <= 'z'; };
    for (size_t at = small.find("ark"); at != small.npos; at = small.find("ark", at + 1))
        if ((at == 0 || !letter(at - 1)) && !letter(at + 3)) return at;
    return small.find("fasterark");
}

bool game_ending(std::string_view ending) {
    // Archives and disc files too: the same game can be such a file on the server or on the stick.
    return has_word("zip 7z rar gz bin cue img ccd mdf mds m3u chd", ending) ||
           std::ranges::any_of(rows, [&](const Row& row) { return has_word(row.endings, ending); });
}

bool retro_ending(std::string_view ending) {
    return ending == "zip" || std::ranges::any_of(rows, [&](const Row& row) { return row.kind == Kind::Retro && has_word(row.endings, ending); });
}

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
    const Folders folders = with_usual_folders(chosen);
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
            refusal = about_drive(tooLarge, folders.drive);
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
            to.folder = console_folder(rom.platformSlug, rom.consoleFolder, folders);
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
