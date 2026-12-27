// Which games can make room for downloads, and whether one is still what the player ticked. For the PS3, room_ps3.cpp has the
// rest.
#include "making_room.hpp"

#include "place_names.hpp"
#include "rb/batch.hpp"

#include <algorithm>
#include <limits>

namespace rb {
namespace {

#ifdef RB_PSP
// All that a game's folder can hold, in the order to delete it. Without the first one it isn't a game any more.
constexpr std::string_view gameFiles[] = {"EBOOT.PBP", "KEYS.BIN", "DOCUMENT.DAT"};

#endif

std::string_view name_of(std::string_view path) { return path.substr(path.rfind('/') + 1); }
std::string_view folder_of(std::string_view path) { return path.substr(0, std::min(path.rfind('/'), path.size())); }

#ifdef RB_PSP
// The files in a game's folder, in the order to delete them.
Look files_in(Files& files, const std::string& folder, std::vector<std::string>& found) {
    std::vector<std::string> names, inside;
    uint64_t bytes = 0;
    const FileResult listed = files.list(folder, names);
    if (listed == FileResult::Missing) return Look::Other;
    // A file can't be listed.
    if (listed == FileResult::Failed) return files.size(folder, bytes) == FileResult::Ok ? Look::Other : Look::Unread;
    for (const std::string& name : names) {
        if (std::ranges::none_of(gameFiles, [&](std::string_view one) { return same_name(one, name); })) return Look::Other;
        const std::string path = folder + "/" + name;
        if (files.size(path, bytes) != FileResult::Ok)
            return files.list(path, inside) == FileResult::Ok ? Look::Other : Look::Unread;
    }
    for (const std::string_view one : gameFiles)
        for (const std::string& name : names)
            if (same_name(one, name)) found.push_back(folder + "/" + name);
    return Look::Same;
}
#endif

}  // namespace

bool same_as_ticked(const Installed& game, const Deletion& ticked) {
    return game.kind == ticked.kind && same_name(game.path, ticked.path) && game.bytes == ticked.bytes &&
           game.key.id == ticked.key.id && (game.kind != OnStick::Eboot || game.title == ticked.title);
}

// ---- What the player chooses from

uint64_t RoomPlan::chosen() const {
    uint64_t bytes = 0;
    for (const RoomRow& row : rows)
        if (row.ticked) bytes += row.game.bytes;
    return bytes;
}
void RoomPlan::tick(size_t row, bool on) {
    if (rows[row].ticked == on) return;
    if (on) order.push_back(row);
    else std::erase(order, row);
    rows[row].ticked = on;
}
std::vector<Deletion> RoomPlan::deletions() const {
    std::vector<Deletion> result;
    for (const size_t row : order) {
        const auto& [game, server, ticked] = rows[row];
        result.push_back(deletion_of(game));
        result.back().served = game.kind == OnStick::Package && !game.installed && server == OnServer::Yes;
    }
    return result;
}
bool RoomPlan::enough() const { return free + chosen() >= needed; }

RoomPlan plan_room(const std::vector<Installed>& games, const ServerGames& server, const std::vector<Item>& downloads,
                   const std::vector<Deletion>& ticked, uint64_t free) {
    RoomPlan plan{spareBytes, free, {}};
    for (const Item& item : downloads) {
        if (item.state == State::Ready || item.state == State::NeedsAttention) continue;
        const uint64_t bytes = bytes_needed(item);
        plan.needed = plan.needed > std::numeric_limits<uint64_t>::max() - bytes ? std::numeric_limits<uint64_t>::max() : plan.needed + bytes;
    }
    for (const Installed& game : games) {
        const bool queued = std::ranges::any_of(
            downloads, [&](const Item& item) { return item.state != State::Ready && in_download(item, game.path, game.key); });
        if (queued) continue;
        const OnServer there = server.look(game);
        if (may_go(game, there == OnServer::Yes)) plan.rows.push_back({game, there, false});
    }
    for (const Deletion& one : ticked) {
        const auto row = std::ranges::find_if(plan.rows, [&](const RoomRow& other) { return same_as_ticked(other.game, one); });
        if (row != plan.rows.end()) plan.tick(static_cast<size_t>(row - plan.rows.begin()), true);
    }
    return plan;
}

#ifdef RB_PSP
bool may_go(const Installed&, bool) { return true; }

bool has_name(const Installed& game, const std::string& stem) {
    if (game.kind == OnStick::Eboot && !game.key.id.empty() && same_text(name_of(game.path), game.key.id)) return true;
    return !stem.empty() && game.key.stem == stem;
}

void ServerGames::add(const std::vector<Rom>& roms) {
    for (const Rom& rom : roms) {
        const auto there = [](const RomFile& file) { return !file.missing && !extra(file); };
        if (!of_psp(rom.platformSlug) || std::ranges::none_of(rom.files, there)) continue;
        const Placement placed = place(rom, {});
        const bool psp = rom.platformSlug == "psp";
        GameKey key = key_of(rom);
        const auto names_of = [&](const RomFile& file) {
            std::vector<std::string> names;
            const auto name = [&](std::string_view one) {
                std::string stem = key_of_name(one).stem;
                if (stem != key.stem && !std::ranges::contains(names, stem)) names.push_back(std::move(stem));
            };
            name(file.name);
            for (const auto& [placedFile, to] : placed.files)
                if (placedFile.id == file.id) name(same_name(to.name, gameFiles[0]) ? name_of(to.folder) : std::string_view(to.name));
            return names;
        };
        bool known = false;
        // The ids in its files say more than its name, and each of its discs has its own.
        for (const RomFile& file : rom.files) {
            if (!there(file) || !is_disc_id(file.discId)) continue;
            known = true;
            key.id = file.discId;
            games_.push_back({rom.id, key, names_of(file), std::ranges::any_of(placed.files, [&](const auto& one) { return one.first.id == file.id; }), psp});
        }
        if (known) continue;
        std::vector<std::string> names;
        for (const RomFile& file : rom.files)
            if (there(file)) std::ranges::move(names_of(file), std::back_inserter(names));
        games_.push_back({rom.id, std::move(key), std::move(names), !placed.files.empty(), psp});
    }
}

OnServer ServerGames::look(const Installed& game) const {
    if (!complete_) return OnServer::Unknown;
    OnServer found = unread_ ? OnServer::Unknown : OnServer::No;
    for (const Game& one : games_) {
        // A disc is always a PSP's, also when a PS1 game has the same name.
        if ((game.kind == OnStick::Disc && !one.psp) || !same_game(one.key, game.key)) continue;
        const bool named = has_name(game, one.key.stem) || std::ranges::contains(one.names, game.key.stem);
        if (!named && !(placed_ && placed_(one.rom, game))) continue;
        if (one.usable) return OnServer::Yes;
        found = OnServer::OtherFormat;
    }
    return found;
}

#endif

Deletion deletion_of(const Installed& game) { return {game.kind, game.path, game.bytes, false, game.key, game.title}; }

// ---- What the queue deletes

#ifdef RB_PSP
Look look_again(Files& files, const Deletion& ticked, std::vector<std::string>& found) {
    found.clear();
    if (!may_be_deleted(ticked.kind, ticked.path)) return Look::Other;
    if (ticked.kind == OnStick::Retro) {
        uint64_t bytes = 0;
        const FileResult size = files.size(ticked.path, bytes);
        std::vector<std::string> inside;
        if (size == FileResult::Failed) return files.list(ticked.path, inside) == FileResult::Ok ? Look::Other : Look::Unread;
        if (size == FileResult::Missing || bytes != ticked.bytes) return Look::Other;
        found.push_back(ticked.path);
        return Look::Same;
    }
    const bool eboot = ticked.kind == OnStick::Eboot;
    if (eboot) {
        const Look look = files_in(files, ticked.path, found);
        if (look != Look::Same) return look;
        // Its EBOOT.PBP goes first. Without it only the rest of a started deletion can be there.
        if (!still_whole(ticked, found)) return ticked.started ? Look::Same : Look::Other;
    }
    bool whole = true;
    const std::optional<Installed> game = find_game(files, ticked.path, whole);
    if (!whole) return Look::Unread;
    if (!game || !same_as_ticked(*game, ticked)) return Look::Other;
    if (!eboot) found.push_back(game->path);
    return Look::Same;
}

bool still_whole(const Deletion& ticked, const std::vector<std::string>& files) {
    return ticked.kind != OnStick::Eboot || (!files.empty() && same_name(name_of(files.front()), gameFiles[0]));
}
#endif

// In any case of the letters, also on a PS3: there it only leaves out more.
bool touches(const Place& place, std::string_view path) {
    const auto inside = [&](std::string_view folder) {
        return folder.size() >= path.size() && same_text(folder.substr(0, path.size()), path) &&
               (folder.size() == path.size() || folder[path.size()] == '/');
    };
    if (inside(place.folder) || inside(place.gameFolder)) return true;
    const std::string_view folder = folder_of(path), name = name_of(path);
    return (same_text(place.folder, folder) && same_text(place.name, name)) ||
           (is_unpacked(place) && same_text(place.gameFolder, folder) && same_text(stem_of(place.name), stem_of(name)));
}

#ifdef RB_PSP
bool in_download(const Item& item, std::string_view path, const GameKey& key) {
    if (std::ranges::any_of(item.place.files, [&](const auto& file) { return touches(file.second, path); })) return true;
    if (!of_psp(item.rom.platformSlug)) return false;
    // Its names were lost, so it can be any game of its console. A folder doesn't say which of the two consoles its game is of.
    if (item.rom.fsName.empty())
        return may_be_deleted(OnStick::Eboot, path) || (item.rom.platformSlug == "psp" && may_be_deleted(OnStick::Disc, path));
    if (same_game(key_of_name(item.rom.fsName), key)) return true;
    return std::ranges::any_of(item.place.files, [&](const auto& one) {
        const auto& [file, place] = one;
        const bool eboot = same_name(place.name, gameFiles[0]);
        if (!eboot && std::ranges::any_of(gameFiles, [&](std::string_view other) { return same_name(place.name, other); })) return false;
        // The name that an EBOOT has on the stick is its folder's, which can be its id.
        return same_game(key_of_name(eboot ? name_of(place.folder) : std::string_view(place.name)), key) ||
               same_game(key_of_name(file.name), key) || (is_disc_id(file.discId) && file.discId == key.id);
    });
}
#endif

}  // namespace rb
