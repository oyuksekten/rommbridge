#include "play.hpp"

#ifdef RB_PSP
#include "place_names.hpp"
#include "sfo.hpp"
#include "update_files.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace rb {
namespace {

constexpr size_t longestPath = 255;  // the firmware and ARK have room for 256 with the zero
constexpr std::string_view bootFile = "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN";

// A program that isn't RetroArch.
struct Own {
    std::string_view id, name, slugs, endings;
    StartKind kind;
    bool zips;
};
constexpr Own ownPrograms[] = {
    {"gbadhoc", "GBAdhoc", "gb gbc gba", "gb gbc gba", StartKind::GbAdhoc, false},
    {"picodrive", "PicoDrive", "genesis", "md gen smd bin", StartKind::PicoDrive, true},
};
constexpr std::string_view retro = "RetroArch", coreId = "core ";

// For cores without an info file, or whose file is damaged.
struct KnownCore {
    std::string_view core, name, endings, databases;
};
constexpr KnownCore knownCores[] = {
    {"snes9x2005", "Snes9x 2005", "sfc smc fig", ""},
    {"fceumm", "FCEUmm", "nes unf unif", ""},
    {"picodrive", "PicoDrive", "md gen smd bin", "Sega - Mega Drive - Genesis"},
};
// These have worked on a PSP, or are the likeliest to. They come first, in this order.
constexpr std::string_view firstPrograms[] = {"gbadhoc", "core snes9x2005", "core fceumm", "core picodrive"};
// These turned a PSP off, or their C++ objects are never set up there.
constexpr std::string_view riskyCores = "gambatte tgbdual gearboy doublecherrygb mgba quicknes nestopia";

// Files of many systems have these. Then a core's info has to name the console too, as here.
constexpr std::string_view sharedEndings = "bin lnx";
constexpr std::pair<std::string_view, std::string_view> databases[] = {
    {"genesis", "Sega - Mega Drive - Genesis"}, {"lynx", "Atari - Lynx"}, {"atari2600", "Atari - 2600"}, {"atari5200", "Atari - 5200"}};

// Of the consoles whose games are placed: see places_psp.cpp.
constexpr std::pair<std::string_view, std::string_view> consoleNames[] = {
    {"gb", "Game Boy"},           {"gbc", "Game Boy Color"},
    {"gba", "Game Boy Advance"},  {"nes", "NES"},
    {"famicom", "Famicom"},       {"fds", "Famicom Disk System"},
    {"snes", "Super Nintendo"},   {"sfam", "Super Famicom"},
    {"genesis", "Mega Drive"},    {"sms", "Master System"},
    {"gamegear", "Game Gear"},    {"sg1000", "SG-1000"},
    {"wonderswan", "WonderSwan"}, {"wonderswan-color", "WonderSwan Color"},
    {"lynx", "Atari Lynx"},       {"atari7800", "Atari 7800"},
    {"tg16", "PC Engine"},        {"neo-geo-pocket", "Neo Geo Pocket"},
    {"neo-geo-pocket-color", "Neo Geo Pocket Color"}};

std::string name_of(const std::string& path) { return path.substr(path.rfind('/') + 1); }
std::string folder_of(const std::string& path) { return path.substr(0, path.rfind('/')); }
bool on_go(std::string_view path) { return path.starts_with("ef0:"); }
bool is_eboot(std::string_view name) { return same_text(name, "EBOOT.PBP"); }
bool is_disc(std::string_view name) { return has_word(discEndings, lower(ending_of(name))); }

// Without a file, or with an empty one: nothing.
std::optional<uint64_t> bytes_of(Files& files, const std::string& path) {
    uint64_t bytes = 0;
    if (files.size(path, bytes) != FileResult::Ok || bytes == 0) return {};
    return bytes;
}
std::vector<std::string> names_in(Files& files, const std::string& folder) {
    std::vector<std::string> names;
    if (files.list(folder, names) != FileResult::Ok) return {};
    std::ranges::sort(names);
    return names;
}
std::string read_start(Files& files, const std::string& path, uint64_t from, size_t length) {
    std::string text(length, '\0');
    size_t got = 0;
    if (files.read(path, from, text.data(), length, got) != FileResult::Ok) got = 0;
    text.resize(got);
    return text;
}

std::string gone_text(std::string_view path) {
    return on_go(path) ? "This game isn't in System Storage any more." : "This game isn't on the memory stick any more.";
}
// How the player can start it without the app.
constexpr char fromMenu[] = "Start it from the PSP's menu.";
std::string refused_path(const std::string& path, const std::string& otherWay) {
    if (path.find('%') != path.npos) return "The PSP can't start a file with % in its path from here. " + otherWay;
    if (path.size() > longestPath) return "The path of this game is too long to start it from here. " + otherWay;
    return {};
}

// ---- The programs

// PSP/GAME and its CAT_ folders, on the game's drive first.
std::vector<std::string> program_folders(Files& files, std::string_view game) {
    std::vector<std::string> folders;
    for (const bool own : {true, false})
        for (const std::string_view drive : gameDrives) {
            if (game.starts_with(drive) != own) continue;
            const std::string root = std::string(drive) + "/PSP/GAME";
            folders.push_back(root);
            for (const std::string& name : names_in(files, root))
                if (lower(name).starts_with("cat_")) folders.push_back(root + "/" + name);
        }
    return folders;
}

// What a program takes. slugs: of an own program; a core says it with databases.
struct Takes {
    std::string_view slugs = {}, endings = {}, databases = {};
    bool zips = true;  // RetroArch 1.22.2 looks into a zip itself and takes the first file with an ending of its core
};
// A file of a console. For a zip the endings are those that the game in it can have.
struct Wanted {
    std::string_view slug;
    std::string endings;
    bool zip = false;
};

bool any_word(std::string_view words, const auto& is) {
    for (std::optional<std::string_view> rest = words; rest;) {
        const auto [word, others] = split(*rest, ' ');
        if (!word.empty() && is(word)) return true;
        rest = others;
    }
    return false;
}
bool has_database(std::string_view all, std::string_view slug) {
    const auto name = std::ranges::find(databases, slug, [](const auto& one) { return one.first; });
    for (std::optional<std::string_view> rest = all; rest && name != std::end(databases);) {
        const auto [one, others] = split(*rest, '|');
        if (one == name->second) return true;
        rest = others;
    }
    return false;
}
bool takes(const Takes& program, const Wanted& file) {
    if (file.zip && !program.zips) return false;
    if (!program.slugs.empty() && !has_word(program.slugs, file.slug)) return false;
    return any_word(file.endings, [&](std::string_view ending) {
        return has_word(program.endings, ending) &&
               (!program.slugs.empty() || !has_word(sharedEndings, ending) || has_database(program.databases, file.slug));
    });
}
Wanted any_game_of(std::string_view slug) { return {slug, std::string(zip_endings(slug))}; }
Wanted wanted_for(const Rom& rom, const std::string& path) {
    Wanted wanted = any_game_of(rom.platformSlug);
    const std::string ending = lower(ending_of(path));
    wanted.zip = ending == "zip";
    std::string named = wanted.zip ? "" : ending;
    if (wanted.zip)
        for (const RomFile& file : rom.files)
            if (const std::string one = lower(ending_of(file.name)); has_word(wanted.endings, one)) named += one + " ";
    if (!named.empty()) wanted.endings = std::move(named);
    return wanted;
}

// The core of a file in RetroArch's folder cores. RetroArch's own packages have the first name, single downloads the others.
std::string core_of(const std::string& name) {
    const std::string small = lower(name);
    for (const std::string_view end : {"_libretro.pbp", "_libretro_psp.pbp", "_libretro_psp1.pbp"})
        if (small.ends_with(end)) return name.substr(0, name.size() - end.size());
    return {};
}

// The texts belong to the tables above and to CoreInfos.
struct Installation {
    Program program;
    Takes takes;
};
struct Installs {
    std::vector<Installation> programs = {};
    bool cores = false;  // RetroArch is there with something in its folder cores
    bool has(std::string_view id) const {
        return std::ranges::any_of(programs, [&](const Installation& one) { return one.program.id == id; });
    }
};
// The programs that are installed and wanted, each one once: that on the drive of `first` before the other's.
Installs look_for_programs(Files& files, CoreInfos& infos, std::string_view first, const std::function<bool(const Takes&)>& wanted) {
    Installs found;
    const auto add = [&](Program program, const Takes& takes) {
        if (!found.has(program.id) && wanted(takes) && bytes_of(files, program.file)) found.programs.push_back({std::move(program), takes});
    };
    const auto add_cores = [&](const std::string& folder) {
        for (const std::string& name : names_in(files, folder + "/cores")) {
            found.cores = true;
            const std::string core = core_of(name), small = lower(core), id = std::string(coreId) + small;
            if (core.empty() || found.has(id)) continue;
            const CoreInfo* const info = infos.of(files, folder, core);
            const auto known = std::ranges::find(knownCores, small, &KnownCore::core);
            const bool isKnown = known != std::end(knownCores);
            if (!info && !isKnown) continue;
            Takes takes;
            if (isKnown) takes = {.endings = known->endings, .databases = known->databases};
            if (info) takes.endings = info->endings;
            if (info && !info->databases.empty()) takes.databases = info->databases;
            const std::string_view shown = info && !info->name.empty() ? info->name : isKnown ? known->name : core;
            add({id, std::string(retro) + ": " + std::string(shown), StartKind::RetroArch, folder + "/cores/" + name, folder + "/EBOOT.PBP",
                 has_word(riskyCores, small)},
                takes);
        }
    };
    for (const std::string& root : program_folders(files, first))
        for (const std::string& name : names_in(files, root)) {
            const std::string small = lower(name), folder = root + "/" + name, eboot = folder + "/EBOOT.PBP";
            if (small.starts_with(lower(retro))) add_cores(folder);
            for (const Own& own : ownPrograms)
                if (small.starts_with(own.id))
                    add({std::string(own.id), std::string(own.name), own.kind, eboot, eboot}, {own.slugs, own.endings, {}, own.zips});
        }
    const auto place = [](const Program& program) { return std::ranges::find(firstPrograms, program.id) - std::begin(firstPrograms); };
    std::ranges::sort(found.programs, {}, [&](const Installation& one) { return std::pair(place(one.program), lower(one.program.name)); });
    return found;
}

// Those that this app can start such a game with, whether or not they are installed: "GBAdhoc or RetroArch".
std::string programs_text(std::string_view slug, bool zip) {
    std::string text;
    for (const Own& own : ownPrograms)
        if (has_word(own.slugs, slug) && (own.zips || !zip)) text += std::string(own.name) + " or ";
    return text + std::string(retro);
}
std::string missing_text(std::string_view slug, const GameFile& game, bool zip, const Installs& installs) {
    // What is installed takes other files of the console.
    for (const auto& [program, takes] : installs.programs)
        if (zip && !takes.zips) return program.name + " can't open a zip. Unpack it first.";
    if (!installs.programs.empty()) return "None of the programs on this PSP takes this file.";
    const std::string needed = programs_text(slug, zip);
    const size_t two = needed.find(" or ");
    if (installs.cores)
        return "RetroArch is there, but none of its cores takes this game" + (two == needed.npos ? "." : ", and " + needed.substr(0, two) + " isn't there.");
    const std::string where = on_go(game.path) ? " in System Storage." : " on this memory stick.";
    if (two == needed.npos) return needed + " isn't" + where + " This game needs it in PSP/GAME.";
    return "Neither " + needed.substr(0, two) + " nor " + needed.substr(two + 4) + " is" + where + " This game needs one of them in PSP/GAME.";
}

std::expected<GameStart, std::string> start_in(Files& files, const Program& program, const GameFile& game) {
    if (std::string why = refused_path(program.file, fromMenu); !why.empty()) return std::unexpected(std::move(why));
    if (!bytes_of(files, program.file)) return std::unexpected(program.name + " isn't there any more.");
    // RetroArch finds its folders beside the first argument.
    const std::string launch = program.kind == StartKind::GbAdhoc ? std::string("launch") + '\0' : "";
    return GameStart{.kind = program.kind, .apitype = on_go(program.file) ? 0x152 : 0x141, .file = program.file, .key = "game",
                     .arguments = program.own + '\0' + launch + game.path};
}

// ---- A PSP's own games

// Where an installed update of this disc is. Its id is always at the same place of a plain disc; for a packed one it isn't known.
std::string update_of(Files& files, const std::string& disc) {
    if (!same_text(ending_of(disc), "iso")) return {};
    std::string id = read_start(files, disc, 0x8373, 10);
    std::erase(id, '-');
    if (const size_t end = id.find('\0'); end != id.npos) id.resize(end);
    if (!is_disc_id(id)) return {};
    for (const std::string_view drive : gameDrives)
        if (std::string path = std::string(drive) + "/PSP/GAME/" + id + "/PBOOT.PBP"; bytes_of(files, path)) return path;
    return {};
}
GameStart start_disc(Files& files, const std::string& path) {
    GameStart start{.kind = StartKind::Disc, .apitype = on_go(path) ? 0x125 : 0x123, .file = path, .key = "umdemu", .arguments = std::string(bootFile),
                    .driver = infernoDriver, .disc = path, .discType = gameDisc};
    if (std::string update = update_of(files, path); !update.empty()) {
        start.kind = StartKind::DiscUpdate;
        start.apitype = on_go(path) ? 0x126 : 0x124;
        start.arguments = std::move(update);
    }
    return start;
}
// As its PARAM.SFO says. own: it isn't RomM's, so it may be a program, but not this one.
std::expected<GameStart, std::string> start_eboot(Files& files, const std::string& path, bool own) {
    const std::unexpected<std::string> refused(std::string("This file can't be started from here. ") + fromMenu);
    const std::string folder = folder_of(path);
    if (const std::string name = name_of(folder); same_text(name, "UPDATE") || (own ? is_this_app(files, folder).value_or(true) : program_in(name, true) != name.npos)) return refused;
    const std::optional<Sfo> sfo = read_sfo(read_start(files, path, 0, pbpStartBytes));
    const std::string category = sfo ? sfo->category : "";
    const bool go = on_go(path);
    if (category == "ME") return GameStart{.kind = StartKind::PsOne, .apitype = go ? 0x155 : 0x144, .file = path, .key = "pops", .arguments = path};
    if (category == "MG") return GameStart{.kind = StartKind::Homebrew, .apitype = go ? 0x152 : 0x141, .file = path, .key = "game", .arguments = path};
    if (category != "EG") return refused;
    if (std::string update = folder + "/PBOOT.PBP"; bytes_of(files, update))
        return GameStart{.kind = StartKind::StoreUpdate, .apitype = go ? 0x126 : 0x124, .file = path, .key = "umdemu", .arguments = std::move(update)};
    return GameStart{.kind = StartKind::StoreGame, .apitype = go ? 0x125 : 0x123, .file = path, .key = "umdemu", .arguments = std::string(bootFile)};
}

// ---- The game's files

class Found {
public:
    explicit Found(Files& files) : files_(files) {}
    void add(const std::string& path, std::string name) {
        const auto same = [&](const GameFile& file) { return same_name(file.path, path); };
        if (std::ranges::any_of(all_.files, same)) return;
        if (const auto bytes = bytes_of(files_, path)) all_.files.push_back({path, *bytes, std::move(name)});
    }
    bool empty() const { return all_.files.empty(); }
    GameFiles take(std::string problem) {
        if (all_.files.empty()) all_.problem = std::move(problem);
        return std::move(all_);
    }

private:
    Files& files_;
    GameFiles all_;
};

// Every file with the name of one that would be downloaded, and an ending of the console. A zip only when there is no other.
GameFiles retro_files(Files& files, std::string_view slug, const Placement& placed) {
    Found found(files), zips(files);
    bool other = false;
    for (const auto& [file, to] : placed.files) {
        const std::string stem = key_of_name(to.name).stem;
        for (const std::string& name : names_in(files, to.folder)) {
            const std::string ending = lower(ending_of(name));
            if (!game_ending(ending) || key_of_name(name).stem != stem) continue;
            if (has_word(zip_endings(slug), ending)) found.add(to.folder + "/" + name, name);
            else if (ending == "zip") zips.add(to.folder + "/" + name, name);
            else other = true;
        }
    }
    return (found.empty() ? zips : found)
        .take(other ? "This file can't be started from here. Open it in " + programs_text(slug, false) + "."
                    : gone_text(placed.files.empty() ? "" : placed.files[0].second.folder));
}

GameFiles psp_files(Files& files, const Placement& placed, const Installed* installed) {
    Found found(files);
    const bool disc = installed && installed->kind == OnStick::Disc;
    for (const auto& [file, to] : placed.files) {
        if (is_eboot(to.name)) {
            const std::string own(stem_of(file.name));
            found.add(to.folder + "/" + to.name, own.empty() || is_eboot(file.name) ? name_of(to.folder) : own);
        } else if (is_disc(to.name)) {
            found.add(to.folder + "/" + to.name, to.name);
            if (disc) found.add(folder_of(installed->path) + "/" + to.name, to.name);
        }
    }
    if (disc) found.add(installed->path, name_of(installed->path));
    else if (installed) found.add(installed->path + "/EBOOT.PBP", name_of(installed->path));
    return found.take(gone_text(installed ? installed->path : placed.files.empty() ? "" : placed.files[0].second.folder));
}

}  // namespace

bool needs_program(std::string_view slug) { return !zip_endings(slug).empty(); }
bool can_start(std::string_view slug) { return has_word("psp psx", slug) || needs_program(slug); }

std::string play_text(std::string_view slug, bool zip) {
    return needs_program(slug) ? "Play opens it in " + programs_text(slug, zip) + "." : "";
}
std::string_view console_name(std::string_view slug) {
    const auto found = std::ranges::find(consoleNames, slug, [](const auto& one) { return one.first; });
    return found == std::end(consoleNames) ? "" : found->second;
}
std::string program_name(Files& files, CoreInfos& infos, std::string_view id) {
    for (const Own& own : ownPrograms)
        if (id == own.id) return std::string(own.name);
    const std::string core(id.substr(std::min(id.size(), coreId.size()))), before = std::string(retro) + ": ";
    // The drives don't mind that the id is in small letters.
    for (const std::string& root : program_folders(files, games_drive()))
        for (const std::string& name : names_in(files, root))
            if (lower(name).starts_with(lower(retro)))
                if (const CoreInfo* const info = infos.of(files, root + "/" + name, core); info && !info->name.empty()) return before + info->name;
    const auto known = std::ranges::find(knownCores, core, &KnownCore::core);
    return before + (known == std::end(knownCores) ? core : std::string(known->name));
}
bool is_program_id(std::string_view id) {
    if (std::ranges::contains(ownPrograms, id, &Own::id)) return true;
    return id.starts_with(coreId) && id.size() > coreId.size() && id.size() <= 100 && safe_in_header(id);
}

GameFiles find_game_files(Files& files, const Rom& rom, const Placement& placed, const Installed* found) {
    return needs_program(rom.platformSlug) ? retro_files(files, rom.platformSlug, placed) : psp_files(files, placed, found);
}

GameFiles find_own_file(Files& files, const std::string& path) {
    Found found(files);
    found.add(path, name_of(path));
    return found.take(gone_text(path));
}
std::vector<std::string> retro_slugs() {
    std::vector<std::string> slugs;
    for (const auto& [slug, name] : consoleNames) slugs.emplace_back(slug);
    return slugs;
}

Programs find_programs(Files& files, CoreInfos& infos, const Rom& rom, const GameFile& game, std::string_view set) {
    const std::string& slug = rom.platformSlug;
    const Wanted file = wanted_for(rom, game.path), any = any_game_of(slug);
    Programs found;
    found.problem = refused_path(game.path, "Open it in " + programs_text(slug, file.zip) + ".");
    if (!found.problem.empty()) return found;
    const Installs all = look_for_programs(files, infos, game.path, [&](const Takes& program) { return takes(program, any); });
    for (const Installation& one : all.programs)
        (takes(one.takes, file) ? found.programs : found.others).push_back(one.program);
    if (found.programs.empty()) found.problem = missing_text(slug, game, file.zip, all);
    if (!set.empty() && !all.has(set)) found.gone = program_name(files, infos, set);
    return found;
}

std::map<std::string, std::vector<Program>> programs_of(Files& files, CoreInfos& infos, const std::vector<std::string>& slugs) {
    std::map<std::string, std::vector<Program>> found;
    const auto takes_one_of = [](const Takes& program, const std::string& slug) { return takes(program, any_game_of(slug)); };
    const Installs all = look_for_programs(files, infos, games_drive(), [&](const Takes& program) {
        return std::ranges::any_of(slugs, [&](const std::string& slug) { return takes_one_of(program, slug); });
    });
    for (const std::string& slug : slugs)
        for (const Installation& one : all.programs)
            if (takes_one_of(one.takes, slug)) found[slug].push_back(one.program);
    return found;
}

std::expected<GameStart, std::string> how_to_start(Files& files, const Rom& rom, const GameFile& game, const Program* program) {
    if (std::string why = refused_path(game.path, program ? "Open it in " + program->name + "." : fromMenu); !why.empty())
        return std::unexpected(std::move(why));
    std::expected<GameStart, std::string> start = program               ? start_in(files, *program, game)
                                                  : is_disc(game.path) ? start_disc(files, game.path)
                                                                       : start_eboot(files, game.path, rom.id < 0);
    if (start) {
        start->game = rom.name;
        start->from = game;
    }
    return start;
}

std::string changed_text(Files& files, const GameFile& game) {
    const std::optional<uint64_t> bytes = bytes_of(files, game.path);
    if (!bytes) return gone_text(game.path);
    if (*bytes == game.bytes) return {};
    return std::string("This game's file has changed ") + (on_go(game.path) ? "in System Storage" : "on the memory stick") + ". Try again.";
}

}  // namespace rb
#endif
