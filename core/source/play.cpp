#include "play.hpp"

#ifdef RB_PSP
#include "place_names.hpp"
#include "sfo.hpp"

#include <algorithm>
#include <optional>
#include <utility>

namespace rb {
namespace {

constexpr size_t longestPath = 255;  // the firmware and ARK have room for 256 with the zero
constexpr std::string_view bootFile = "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN";
constexpr std::string_view adhoc = "GBAdhoc", retro = "RetroArch";

// core: RetroArch's, else GBAdhoc starts it. Never gambatte, tgbdual, gearboy, mgba, quicknes or nestopia: they turn the PSP off.
struct Player {
    std::string_view slugs, endings, core = {};
    std::string_view program() const { return core.empty() ? adhoc : retro; }
    // RetroArch 1.22.2 looks into a zip itself and takes the first file with an ending of its core. GBAdhoc takes none.
    bool zips() const { return !core.empty(); }
};
constexpr Player players[] = {
    {"gb gbc gba", "gb gbc gba"},
    {"snes sfam", "sfc smc fig", "snes9x2005"},
    {"nes famicom", "nes unf unif", "fceumm"},
    {"genesis", "md gen smd bin", "picodrive"},
};
const Player* player_for(std::string_view slug) {
    const auto found = std::ranges::find_if(players, [&](const Player& player) { return has_word(player.slugs, slug); });
    return found == std::end(players) ? nullptr : &*found;
}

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
std::string other_way(const Player* player) {
    return player ? "Open it in " + std::string(player->program()) + "." : "Start it from the PSP's menu.";
}
std::string refused_path(const std::string& path, const Player* player) {
    if (path.find('%') != path.npos) return "The PSP can't start a file with % in its path from here. " + other_way(player);
    if (path.size() > longestPath) return "The path of this game is too long to start it from here. " + other_way(player);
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
// Each folder of the program, until use says that this is the one. False without one.
template <typename Use>
bool find_program(Files& files, std::string_view game, std::string_view program, const Use& use) {
    const std::string start = lower(program);
    for (const std::string& root : program_folders(files, game))
        for (const std::string& name : names_in(files, root))
            if (lower(name).starts_with(start) && use(root + "/" + name)) return true;
    return false;
}

std::expected<GameStart, std::string> start_in(Files& files, const Player& player, const GameFile& game) {
    GameStart start{.kind = player.core.empty() ? StartKind::GbAdhoc : StartKind::RetroArch, .key = "game"};
    bool seen = false;
    const bool found = find_program(files, game.path, player.program(), [&](const std::string& folder) {
        const std::string own = folder + "/EBOOT.PBP";
        if (player.core.empty()) {
            if (!bytes_of(files, own)) return false;
            start.file = own;
            start.arguments = own + '\0' + "launch" + '\0' + game.path;
            return true;
        }
        const std::string cores = folder + "/cores", wanted = std::string(player.core) + "_libretro";
        const std::vector<std::string> names = names_in(files, cores);
        seen = seen || !names.empty();
        for (const std::string& name : names) {
            // RetroArch's own packages have the first name, single downloads the others.
            const std::string small = lower(name);
            if (small != wanted + ".pbp" && small != wanted + "_psp.pbp" && small != wanted + "_psp1.pbp") continue;
            if (!bytes_of(files, cores + "/" + name)) continue;
            start.file = cores + "/" + name;
            start.arguments = own + '\0' + game.path;  // it finds its folders beside the first one
            return true;
        }
        return false;
    });
    if (!found && seen)
        return std::unexpected("RetroArch is there, but not what it needs for this game: " + std::string(player.core) + "_libretro.PBP in its folder cores.");
    if (!found)
        return std::unexpected(std::string(player.program()) + (on_go(game.path) ? " isn't in System Storage." : " isn't on this memory stick.") +
                               " This game needs it in PSP/GAME.");
    if (std::string why = refused_path(start.file, &player); !why.empty()) return std::unexpected(std::move(why));
    start.apitype = on_go(start.file) ? 0x152 : 0x141;
    return start;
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
// As its PARAM.SFO says.
std::expected<GameStart, std::string> start_eboot(Files& files, const std::string& path) {
    const std::unexpected<std::string> refused("This file can't be started from here. " + other_way(nullptr));
    const std::string folder = folder_of(path);
    if (const std::string name = name_of(folder); same_text(name, "UPDATE") || program_in(name, true) != name.npos) return refused;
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

// Every file with the name of one that would be downloaded, and an ending that the program takes. A zip only when there is no other.
GameFiles retro_files(Files& files, const Player& player, const Placement& placed) {
    Found found(files), zips(files);
    bool zip = false, other = false;
    for (const auto& [file, to] : placed.files) {
        const std::string stem = key_of_name(to.name).stem;
        for (const std::string& name : names_in(files, to.folder)) {
            const std::string ending = lower(ending_of(name));
            if (!game_ending(ending) || key_of_name(name).stem != stem) continue;
            if (has_word(player.endings, ending)) found.add(to.folder + "/" + name, name);
            else if (ending == "zip" && player.zips()) zips.add(to.folder + "/" + name, name);
            else (ending == "zip" ? zip : other) = true;
        }
    }
    return (found.empty() ? zips : found)
        .take(zip     ? "Unpack it first."
              : other ? "This file can't be started from here. " + other_way(&player)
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

bool can_start(std::string_view slug) { return has_word("psp psx", slug) || player_for(slug); }

bool starts_zips(std::string_view slug) {
    const Player* player = player_for(slug);
    return player && player->zips();
}

std::string play_text(std::string_view slug) {
    const Player* player = player_for(slug);
    return player ? "Play opens it in " + std::string(player->program()) + "." : "";
}

GameFiles find_game_files(Files& files, const Rom& rom, const Placement& placed, const Installed* found) {
    const Player* player = player_for(rom.platformSlug);
    return player ? retro_files(files, *player, placed) : psp_files(files, placed, found);
}

std::expected<GameStart, std::string> how_to_start(Files& files, const Rom& rom, const GameFile& game) {
    const Player* player = player_for(rom.platformSlug);
    if (std::string why = refused_path(game.path, player); !why.empty()) return std::unexpected(std::move(why));
    std::expected<GameStart, std::string> start = player                ? start_in(files, *player, game)
                                                  : is_disc(game.path) ? start_disc(files, game.path)
                                                                       : start_eboot(files, game.path);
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
