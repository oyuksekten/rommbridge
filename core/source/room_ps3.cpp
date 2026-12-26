// Which files on a PS3 may be deleted to make room for downloads. All rules are here, for the list, for the plan and for the
// look right before deleting. What isn't certainly a file that may go is left out: that costs nothing.
#ifndef RB_PSP
#include "making_room.hpp"

#include "place_names.hpp"
#include "sfo.hpp"

#include <algorithm>
#include <set>

namespace rb {
namespace {

constexpr std::string_view packageFolder = "/dev_hdd0/packages", installedGames = "/dev_hdd0/game/";
struct DiscFolder {
    std::string_view folder, console;
};
constexpr DiscFolder discFolders[] = {{"/dev_hdd0/PS3ISO", "ps3"}, {"/dev_hdd0/PSXISO", "psx"}, {"/dev_hdd0/PSPISO", "psp"}};

std::string_view name_of(std::string_view path) { return path.substr(path.rfind('/') + 1); }
std::string_view folder_of(std::string_view path) { return path.substr(0, std::min(path.rfind('/'), path.size())); }

// ---- By the names alone

// What emulators need besides the games, by the names they look for. Without it all games of a console can stop working.
bool of_an_emulator(std::string_view stem) {
    constexpr std::string_view names =
        // FinalBurn Neo and MAME
        "neogeo neocdz pgm qsound qsound_hle decocass nmk004 skns isgsm midssio ym2608 cchip bubsys coleco msx spectrum fdsbios "
        "ngp channelf snes_bios namcoc69 namcoc70 namcoc75 "
        // PC Engine, Intellivision, Odyssey 2, Atari, Famicom Disk System
        "syscard1 syscard2 syscard3 gexpress gecard exec grom ecs ivoice o2rom c52 g7400 jopac 5200 disksys lynxboot";
    return has_word(names, stem) || stem.contains("bios") || stem.contains("firmware");
}
// One of several discs, disks or tapes: without it the others are of no use.
bool one_of_several(std::string_view stem) {
    constexpr std::string_view words[] = {"(dis", "[dis", "(cd", "(side", "(tape", "(part", "(track"};
    return std::ranges::any_of(words, [&](std::string_view word) { return stem.contains(word); });
}

struct Spot {
    OnStick kind;
    std::vector<std::string> consoles;
};
// What can be at this path. Nothing when no file may be deleted there. The folder has to be spelled exactly so, which keeps out
// every "..", "//" and other way to write a path.
std::optional<Spot> spot_of(std::string_view path) {
    const std::string_view folder = folder_of(path), name = name_of(path);
    const std::string ending = lower(ending_of(name)), stem = lower(stem_of(name));
    // The player has to see exactly which file it is.
    if (name.starts_with('.') || clean(name) != name || one_of_several(stem)) return {};
    if (folder == packageFolder) {
        if (ending != "pkg") return {};
        return Spot{OnStick::Package, {"ps3"}};
    }
    for (const DiscFolder& discs : discFolders) {
        if (folder != discs.folder) continue;
        if (ending != "iso") return {};
        return Spot{OnStick::Disc, {std::string(discs.console)}};
    }
    std::vector<std::string> consoles = retro_consoles(folder, ending);
    // Emulators also save the player's own game in these: a state of the machine, or on the game's floppy disk itself.
    if (has_word("sna z80 adf dsk st msa", ending)) return {};
    if (consoles.empty() || of_an_emulator(stem)) return {};
    return Spot{OnStick::Retro, std::move(consoles)};
}

// The names in a folder, in small letters.
class Neighbours {
public:
    explicit Neighbours(const std::vector<Listed>& found) {
        for (const Listed& one : found) names_.insert(lower(one.name));
    }
    // Whether the file has more parts beside it, such as a .cue or .iso.1.
    bool has_parts_of(std::string_view file) const {
        const std::string name = lower(file), stem(stem_of(name));
        for (const std::string_view ending : {"cue", "bin", "ccd", "img", "sub", "mds", "mdf", "gdi", "toc", "m3u"})
            if (const std::string other = stem + "." + std::string(ending); other != name && names_.contains(other)) return true;
        // A split archive: Game.zip with Game.z01.
        for (auto at = names_.lower_bound(stem + ".z"); at != names_.end() && at->starts_with(stem + ".z"); ++at)
            if (number<int>(std::string_view(*at).substr(stem.size() + 2))) return true;
        for (auto at = names_.lower_bound(name + "."); at != names_.end() && at->starts_with(name + "."); ++at)
            if (!has_word("png jpg jpeg", ending_of(*at))) return true;
        return false;
    }

private:
    std::set<std::string> names_;
};

// ---- What a file says about itself

// All of a file that has at most this many bytes. Nothing when it is longer, isn't there or couldn't be read; whole: false only
// for the last of these.
std::optional<std::string> small_file(Files& files, const std::string& path, uint64_t most, bool& whole) {
    uint64_t bytes = 0;
    const FileResult found = files.size(path, bytes);
    if (found == FileResult::Failed) whole = false;
    if (found != FileResult::Ok || bytes > most) return {};
    std::string text(static_cast<size_t>(bytes), '\0');
    size_t got = 0;
    if (files.read(path, 0, text.data(), text.size(), got) != FileResult::Ok || got != text.size()) {
        whole = false;
        return {};
    }
    return text;
}

// The sector with a disc's name, with 2048 bytes for each sector or with the 2352 of a CD.
bool has_disc_header(Files& files, const std::string& path, bool& whole) {
    constexpr std::string_view mark = "CD001";
    for (const uint64_t at : {0x8001, 0x9311, 0x9319}) {
        char found[mark.size()];
        size_t got = 0;
        if (files.read(path, at, found, sizeof found, got) != FileResult::Ok) {
            whole = false;
            return false;
        }
        if (std::string_view(found, got) == mark) return true;
    }
    return false;
}

// Big-endian. The caller makes sure that the bytes are there.
uint64_t big(std::string_view data, size_t at, size_t bytes) {
    uint64_t value = 0;
    for (size_t i = 0; i < bytes; ++i) value = value << 8 | static_cast<uint8_t>(data[at + i]);
    return value;
}

// Whether a package with this title id can be a game: one from a disc or from the store, by Sony or another publisher. All others
// are left out, such as programs, emulators, and the store's video apps (NPUP...). Homebrew also uses ids that look like a game's:
// those from BLES80000 on, such as multiMAN's and webMAN's, and the few that are named here.
bool id_of_a_game(std::string_view id) {
    constexpr std::string_view others = "NPEA00374 NPEA00013 NPUB72381";  // multiMAN's second one, PlayStation Home, qDNSm
    constexpr std::string_view regions = "AEHJKU";
    const bool disc = id[0] == 'B' && (id[1] == 'L' || id[1] == 'C') && regions.contains(id[2]) && (id[3] == 'S' || id[3] == 'M');
    const bool store = id.starts_with("NP") && regions.contains(id[2]) && (id[3] == 'A' || id[3] == 'B');
    return (disc || store) && !id.starts_with("BLES8") && !has_word(others, id);
}

struct Package {
    std::string contentId;
    bool wholeGame;  // no update, no add-on, and nothing that isn't known
    std::string title_id() const { return contentId.substr(7, 9); }
};
constexpr size_t packageHeader = 128, contentIdBytes = 36;

// The entries after the header aren't encrypted: a number, a size and a value each.
bool says_whole_game(std::string_view start, std::string_view titleId) {
    constexpr uint64_t gameType = 5;
    constexpr uint64_t program = 0x02, usual = program | 0x04 | 0x08 | 0x40;  // 0x10 is an update, 0x800 belongs to a disc
    constexpr uint64_t mostEntries = 64;
    const uint64_t count = big(start, 12, 4);
    uint64_t at = big(start, 8, 4);
    if (at < packageHeader || count > mostEntries) return false;
    std::optional<uint64_t> type, flags;
    for (uint64_t i = 0; i < count; ++i) {
        if (at > start.size() || start.size() - at < 8) return false;
        const uint64_t what = big(start, static_cast<size_t>(at), 4), size = big(start, static_cast<size_t>(at) + 4, 4);
        at += 8;
        if (size > start.size() - at) return false;
        const std::string_view value = start.substr(static_cast<size_t>(at), static_cast<size_t>(size));
        at += size;
        const auto is_title_id = [&](std::string_view text) { return text.substr(0, text.find('\0')) == titleId; };
        if (what == 2 || what == 3) {
            std::optional<uint64_t>& number = what == 2 ? type : flags;
            if (size != 4 || number) return false;
            number = big(value, 0, 4);
        } else if (what == 6 && !is_title_id(value)) {
            return false;
        } else if (what == 10 && (size <= 8 || !is_title_id(value.substr(8)))) {  // the folder that it is installed in
            return false;
        }
    }
    return type == gameType && flags && (*flags & program) && (*flags & ~usual) == 0;
}

// Nothing when it isn't a whole and undamaged PS3 package of a game.
std::optional<Package> read_package(Files& files, const std::string& path, uint64_t bytes, bool& whole) {
    std::string start(4096, '\0');
    size_t got = 0;
    if (files.read(path, 0, start.data(), start.size(), got) != FileResult::Ok) {
        whole = false;
        return {};
    }
    start.resize(got);
    if (got < packageHeader || got != std::min<uint64_t>(bytes, 4096)) return {};
    const std::string_view text = start;
    const uint64_t dataAt = big(text, 32, 8), dataBytes = big(text, 40, 8);
    if (!text.starts_with("\x7fPKG") || big(text, 6, 2) != 1 || big(text, 24, 8) != bytes) return {};
    if (dataAt < packageHeader || dataAt > bytes || dataBytes > bytes - dataAt) return {};
    const std::string_view id = text.substr(48, 48);
    if (!is_content_id(id.substr(0, contentIdBytes)) || id.find_first_not_of('\0', contentIdBytes) != id.npos) return {};
    Package package{std::string(id.substr(0, contentIdBytes)), false};
    if (!id_of_a_game(package.title_id())) return {};
    package.wholeGame = says_whole_game(text, package.title_id());
    return package;
}

// The title of the installed game, or nothing when it isn't certain that it is there. HG: a game on the drive. A disc's update
// has a folder with the disc's id too. This also has to catch old updates of discs whose package has the type and flags of a
// whole game, without the bit of an update.
std::optional<std::string> installed_title(Files& files, const std::string& titleId, bool& whole) {
    const std::string folder = std::string(installedGames) + titleId;
    const std::optional<std::string> text = small_file(files, folder + "/PARAM.SFO", 64 << 10, whole);
    const std::optional<Sfo> sfo = text ? read_param_sfo(*text) : std::nullopt;
    if (!sfo || sfo->discId != titleId || sfo->category != "HG") return {};
    uint64_t bytes = 0;
    const FileResult program = files.size(folder + "/USRDIR/EBOOT.BIN", bytes);
    if (program == FileResult::Failed) whole = false;
    if (program != FileResult::Ok) return {};
    return sfo->title;
}

// ---- Looking

// What is directly in the folder. Nothing when it isn't there, or when it or one above it is a link.
std::optional<std::vector<Listed>> look_into(Files& files, std::string_view folder, bool& whole) {
    std::vector<Listed> found;
    for (size_t at = folder.find('/', 1); at != folder.npos;) {
        const size_t end = folder.find('/', at + 1);
        const std::string_view name = folder.substr(at + 1, std::min(end, folder.size()) - at - 1);
        const FileResult result = files.list_kinds(std::string(folder.substr(0, at)), found);
        if (result == FileResult::Failed) whole = false;
        if (result != FileResult::Ok) return {};
        const auto here = std::ranges::find(found, name, &Listed::name);
        if (here == found.end() || here->kind != FileKind::Folder) return {};
        at = end;
    }
    const FileResult result = files.list_kinds(std::string(folder), found);
    if (result == FileResult::Failed) whole = false;
    if (result != FileResult::Ok) return {};
    return found;
}

// Takes out those that a list of tracks or discs in their folder names.
void leave_out_named(Files& files, const std::string& folder, const std::vector<Listed>& all, std::vector<Installed>& games,
                     bool& whole) {
    for (const Listed& one : all) {
        if (games.empty()) return;
        if (one.kind == FileKind::Folder || !has_word("cue m3u gdi toc", lower(ending_of(one.name)))) continue;
        const std::optional<std::string> read = small_file(files, folder + "/" + one.name, 64 << 10, whole);
        // Without it, any of them can be a track.
        if (!read) return games.clear();
        const std::string text = lower(*read);
        std::erase_if(games, [&](const Installed& game) { return text.contains(lower(name_of(game.path))); });
    }
}

// Adds what may be deleted directly in this folder. only: when it isn't empty, just the file with this name.
// whole: set to false when stopped or when something couldn't be read.
void look_at(Files& files, const std::string& folder, std::string_view only, const std::atomic<bool>& stop,
             std::vector<Installed>& found, bool& whole) {
    const std::optional<std::vector<Listed>> all = look_into(files, folder, whole);
    if (!all) return;
    const Neighbours neighbours(*all);
    std::vector<Installed> games;
    for (const Listed& one : *all) {
        if (one.kind != FileKind::File || (!only.empty() && one.name != only)) continue;
        std::string path = folder + "/" + one.name;
        std::optional<Spot> spot = spot_of(path);
        if (!spot || neighbours.has_parts_of(one.name)) continue;
        games.push_back({spot->kind, std::move(path), 0, key_of_name(one.name), std::string(stem_of(one.name)),
                         std::move(spot->consoles)});
    }
    leave_out_named(files, folder, *all, games, whole);
    for (Installed& game : games) {
        if (stop) {
            whole = false;
            return;
        }
        const FileResult size = files.size(game.path, game.bytes);
        if (size == FileResult::Failed) whole = false;
        if (size != FileResult::Ok || game.bytes == 0) continue;
        if (game.kind == OnStick::Disc && !has_disc_header(files, game.path, whole)) continue;
        if (game.kind == OnStick::Package) {
            const std::optional<Package> package = read_package(files, game.path, game.bytes, whole);
            if (!package) continue;
            game.key.id = package->contentId;
            if (package->wholeGame) {
                const std::optional<std::string> title = installed_title(files, package->title_id(), whole);
                game.installed = title.has_value();
                if (title && !title->empty()) game.title = *title;
            }
        }
        found.push_back(std::move(game));
    }
}

}  // namespace

bool scan_removable(Files& files, const Folders& folders, const std::atomic<bool>& stop, std::vector<Installed>& found) {
    found.clear();
    std::vector<std::string> all = {std::string(packageFolder)};
    for (const DiscFolder& discs : discFolders) all.emplace_back(discs.folder);
    for (std::string& folder : retro_folders(folders)) all.push_back(std::move(folder));
    std::vector<Installed> games;
    bool whole = true;
    for (const std::string& folder : all) {
        if (stop) break;
        look_at(files, folder, {}, stop, games, whole);
    }
    std::ranges::sort(games, [](const Installed& a, const Installed& b) {
        return a.bytes != b.bytes ? a.bytes > b.bytes : a.path < b.path;
    });
    found = std::move(games);
    return whole && !stop;
}

bool may_be_deleted(OnStick kind, std::string_view path) {
    const std::optional<Spot> spot = spot_of(path);
    return spot && spot->kind == kind;
}

bool may_go(const Installed& game, bool served) { return game.kind != OnStick::Package || game.installed || served; }

std::optional<Installed> find_game(Files& files, const std::string& path, bool& whole) {
    whole = true;
    if (!spot_of(path)) return {};
    const std::atomic<bool> never = false;
    std::vector<Installed> found;
    look_at(files, std::string(folder_of(path)), name_of(path), never, found, whole);
    if (found.size() != 1 || found[0].path != path) return {};
    return std::move(found[0]);
}

Look look_again(Files& files, const Deletion& ticked, std::vector<std::string>& found) {
    found.clear();
    if (!may_be_deleted(ticked.kind, ticked.path)) return Look::Other;
    bool whole = true;
    const std::optional<Installed> game = find_game(files, ticked.path, whole);
    if (!whole) return Look::Unread;
    if (!game || !same_as_ticked(*game, ticked) || !may_go(*game, ticked.served)) return Look::Other;
    found.push_back(game->path);
    return Look::Same;
}

bool still_whole(const Deletion&, const std::vector<std::string>&) { return true; }  // each is a single file

bool in_download(const Item& item, std::string_view path, const GameKey& key) {
    if (std::ranges::any_of(item.place.files, [&](const auto& file) { return touches(file.second, path); })) return true;
    const std::optional<Spot> spot = spot_of(path);
    if (!spot) return true;
    if (!std::ranges::contains(spot->consoles, item.rom.platformSlug)) return false;
    if (!known_by_names(item)) return true;
    const std::string stem = lower(stem_of(name_of(path)));
    const std::string id = spot->kind == OnStick::Package && key.id.size() == contentIdBytes ? key.id.substr(7, 9) : key.id;
    const auto same = [&](std::string_view name) {
        const GameKey other = key_of_name(name);
        return other.stem == stem || (!id.empty() && other.id == id);
    };
    return same(item.rom.fsName) ||
           std::ranges::any_of(item.place.files, [&](const auto& file) { return same(file.first.name) || same(file.second.name); });
}

void ServerGames::add(const std::vector<Rom>& roms) {
    for (const Rom& rom : roms)
        for (const RomFile& file : rom.files)
            if (!file.missing && game_ending(lower(ending_of(file.name))))
                games_.push_back({file.name, rom.platformSlug, file.size});
}

OnServer ServerGames::look(const Installed& game) const {
    if (!complete_ || unread_) return OnServer::Unknown;
    const std::string_view name = name_of(game.path);
    const bool there = std::ranges::any_of(games_, [&](const Game& one) {
        return one.bytes == game.bytes && one.name == name && std::ranges::contains(game.consoles, one.console);
    });
    return there ? OnServer::Yes : OnServer::No;
}

}  // namespace rb
#endif
