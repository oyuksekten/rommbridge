#include "favourites.hpp"

#ifdef RB_PSP
#include "kept_file.hpp"
#include "own_games.hpp"
#include "packing.hpp"
#include "played.hpp"
#include "rb/console.hpp"
#include "text.hpp"

#include <algorithm>
#include <utility>

namespace rb {
namespace {

constexpr std::string_view kind = "RBFV1";
constexpr size_t largest = 1 << 20;
std::string path_of_favourites() { return data_folder() + "/favourites.dat"; }

std::string_view server_of(std::string_view key) { return is_own_key(key) ? key.substr(0, 4) : split(key, ':').first; }

// Its name and its console's come first: see Favourites::each.
std::string pack(const Rom& rom) {
    Writer to;
    for (const std::string* text : {&rom.name, &rom.console, &rom.platformSlug, &rom.consoleFolder, &rom.cover, &rom.fsName}) to.text(*text);
    pack_files(to, rom);
    return std::move(to.data);
}
std::optional<Rom> unpack(int id, std::string_view data) {
    Rom rom{};
    rom.id = id;
    Reader from(data);
    for (std::string* text : {&rom.name, &rom.console, &rom.platformSlug, &rom.consoleFolder, &rom.cover, &rom.fsName}) *text = from.text();
    unpack_files(from, rom);
    if (!from.done()) return {};
    return rom;
}

}  // namespace

const Favourites::One* Favourites::find(std::string_view key) const {
    const auto found = std::ranges::lower_bound(games_, key, {}, [](const One& one) { return std::string_view(one.key); });
    return found == games_.end() || found->key != key ? nullptr : &*found;
}
std::vector<Favourites::One>::iterator Favourites::place_of(std::string_view key) {
    return std::ranges::lower_bound(games_, key, {}, [](const One& one) { return std::string_view(one.key); });
}
void Favourites::set(One& one, std::string data) {
    data.shrink_to_fit();
    bytes_ = bytes_ - one.data.size() + data.size();
    one.data = std::move(data);
    changed_ = true;
}

std::string Favourites::add(const std::string& key, const Rom& rom) {
    if (has(key)) return {};
    One one{key, is_own_key(key) ? "" : pack(rom)};
    if (one.data.size() > longest) return tooLongForFavourites;
    const auto same = std::ranges::count(games_, server_of(key), [](const One& other) { return server_of(other.key); });
    if (static_cast<size_t>(same) >= most || bytes_ + bytes_of(one) > mostBytes) return noRoomForFavourites;
    const size_t bytes = bytes_of(one);
    games_.insert(place_of(key), std::move(one));
    bytes_ += bytes;
    changed_ = true;
    return {};
}
void Favourites::remove(std::string_view key) {
    const auto place = place_of(key);
    if (place == games_.end() || place->key != key) return;
    bytes_ -= bytes_of(*place);
    games_.erase(place);
    changed_ = true;
}
bool Favourites::learn(const std::string& key, const Rom& now) {
    const auto place = place_of(key);
    if (place == games_.end() || place->key != key || is_own_key(key)) return false;
    Rom rom = now;
    // The queue can know less of a game than the server's lists do, as in MyGames::put.
    if (const auto before = unpack(rom.id, place->data); before && before->platformSlug == rom.platformSlug)
        for (std::string Rom::*text : {&Rom::console, &Rom::cover, &Rom::fsName, &Rom::consoleFolder})
            if ((rom.*text).empty()) rom.*text = (*before).*text;
    std::string data = pack(rom);
    // Without room for what is new it stays as it was.
    if (data == place->data || data.size() > longest || bytes_ - place->data.size() + data.size() > mostBytes) return false;
    set(*place, std::move(data));
    return true;
}
void Favourites::join(std::string_view from, const std::string& to, const Rom& rom) {
    if (!has(from) || from == to) return;
    // Without room for the other one this stays: that one is asked for again.
    if (add(to, rom).empty()) remove(from);
}

std::vector<int> Favourites::ids(const std::string& server) const {
    std::vector<int> found;
    each(server, [&](int id, std::string_view, std::string_view) { found.push_back(id); });
    std::ranges::sort(found);
    return found;
}
std::vector<std::string> Favourites::own() const {
    std::vector<std::string> found;
    for (const One& one : games_)
        if (is_own_key(one.key)) found.push_back(one.key);
    return found;
}
std::optional<Rom> Favourites::rom(const std::string& server, int id) const {
    const One* const one = find(game_key(server, id));
    return one ? unpack(id, one->data) : std::nullopt;
}
void Favourites::each(const std::string& server, const std::function<void(int, std::string_view, std::string_view)>& use) const {
    if (server.empty()) return;
    for (const One& one : games_) {
        const auto [of, rom] = split(one.key, ':');
        const auto id = number<int>(rom.value_or(""));
        if (of != server || !id || *id <= 0) continue;
        Reader from(one.data);
        const std::string_view name = from.view();
        use(*id, from.view(), name);
    }
}

void MoreFavourites::each_shown(const std::function<void(const More&)>& use) const {
    own_.each_shown(use);
    all_.each(here_.server(), [&](int id, std::string_view console, std::string_view name) {
        if (!here_.has(id)) use({id, console, name, false, false});
    });
}

// ---- The file: each one's key and what is known of it.

void Favourites::take(std::string_view content) {
    std::vector<One> all;
    size_t bytes = 0;
    Reader from(content);
    for (uint64_t left = from.number(4); left > 0 && from.good() && bytes <= mostBytes; --left) {
        One& one = all.emplace_back();
        one.key = from.text();
        one.data = from.text();
        bytes += bytes_of(one);
    }
    // Each once, so that has and remove mean all of a game.
    const bool sorted = std::ranges::adjacent_find(all, std::greater_equal(), &One::key) == all.end();
    if (!from.done() || !sorted) {
        all.clear();
        bytes = 0;
    }
    games_ = std::move(all);
    bytes_ = bytes;
    known_ = true;
    changed_ = false;
}
std::optional<std::string> Favourites::to_write() {
    if (!known_ || !changed_) return {};
    Writer to;
    to.data.reserve(bytes_ + 16);
    to.number(games_.size(), 4);
    for (const One& one : games_) {
        to.text(one.key);
        to.text(one.data);
    }
    changed_ = false;
    return std::move(to.data);
}

std::optional<std::string> read_favourites(Files& files) {
    KeptFile file = read_kept(files, path_of_favourites(), kind, largest);
    if (!file.known) return {};
    return std::move(file.content);
}
bool write_favourites(Files& files, std::string content) { return write_kept(files, path_of_favourites(), kind, std::move(content)); }

}  // namespace rb
#endif
