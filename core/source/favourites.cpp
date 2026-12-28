#include "favourites.hpp"

#ifdef RB_PSP
#include "own_games.hpp"
#include "packing.hpp"
#include "played.hpp"
#include "rb/console.hpp"
#include "rb/url.hpp"
#include "text.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace rb {
namespace {

constexpr std::string_view kind = "RBFV1";
std::string path_of_favourites() { return data_folder() + "/favourites.dat"; }

std::string_view server_of(std::string_view key) { return is_own_key(key) ? key.substr(0, 4) : split(key, ':').first; }

bool names_a_server(const std::string& cover) {
    const std::string small = lower(cover);
    return small.starts_with("//") || small.contains("://") || small.contains("%3a%2f%2f");
}

// Its name, its console's and that one's slug come first: see Favourites::each and is.
std::string pack(const Rom& rom) {
    Writer to;
    const std::string cover = names_a_server(rom.cover) ? "" : rom.cover;
    for (const std::string* text : {&rom.name, &rom.console, &rom.platformSlug, &rom.consoleFolder, &cover, &rom.fsName}) to.text(*text);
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

// Whether this can be in the file: a key as the app makes them, with all that belongs to it. A server's address in it goes.
bool take_one(const std::string& key, std::string& data) {
    if (is_own_key(key)) return data.empty() && !path_of_key(key).empty() && key == own_key(std::string(path_of_key(key)));
    const auto [server, rom] = split(key, ':');
    const auto id = number<int>(rom.value_or(""));
    if (server.empty() || !id || *id <= 0 || key != game_key(std::string(server), *id)) return false;
    const std::optional<Rom> known = unpack(*id, data);
    if (known && names_a_server(known->cover)) data = pack(*known);
    return known.has_value();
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
    unsaved_.change();
}

bool Favourites::is(std::string_view key, std::string_view slug) const {
    const One* const one = find(key);
    if (!one || is_own_key(key)) return one;
    Reader from(one->data);
    from.view();
    from.view();
    const std::string_view before = from.view();
    return before.empty() || slug.empty() || before == slug;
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
    unsaved_.change();
    return {};
}
void Favourites::remove(std::string_view key) {
    const auto place = place_of(key);
    if (place == games_.end() || place->key != key) return;
    bytes_ -= bytes_of(*place);
    games_.erase(place);
    unsaved_.change();
}
bool Favourites::learn(const std::string& key, const Rom& now, bool newest) {
    const auto place = place_of(key);
    if (place == games_.end() || place->key != key || is_own_key(key)) return false;
    if (!is(key, now.platformSlug)) {
        if (newest) remove(key);
        return newest;
    }
    Rom rom = now;
    // The queue can know less of a game than the server's lists do, as in MyGames::put.
    if (const auto before = unpack(rom.id, place->data))
        for (std::string Rom::*text : {&Rom::console, &Rom::cover, &Rom::fsName, &Rom::consoleFolder, &Rom::platformSlug})
            if ((rom.*text).empty()) rom.*text = (*before).*text;
    std::string data = pack(rom);
    // Without room for what is new it stays as it was.
    if (data == place->data || data.size() > longest || bytes_ - place->data.size() + data.size() > mostBytes) return false;
    set(*place, std::move(data));
    return true;
}
void Favourites::join(std::string_view from, const std::string& to, const Rom& rom) {
    if (!has(from) || from == to) return;
    if (is(to, rom.platformSlug)) return remove(from);
    if (has(to)) return;  // of another game: `from` stays until the server has said that this one is gone
    One one{to, pack(rom)};
    const auto fits = [&] { return one.data.size() <= longest && bytes_ + bytes_of(one) <= mostBytes; };
    if (!fits()) {
        // Its page asks the server for the files again.
        Rom small = rom;
        small.files.clear();
        one.data = pack(small);
    }
    const auto same = std::ranges::count(games_, server_of(to), [](const One& other) { return server_of(other.key); });
    if (one.data.size() > longest || static_cast<size_t>(same) >= mostInFile || bytes_ + bytes_of(one) + 1024 > mostBytesInFile) return;
    // In one step: with the room of the other one, nothing throws.
    const size_t bytes = bytes_of(one);
    remove(from);
    games_.insert(place_of(to), std::move(one));
    bytes_ += bytes;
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
    std::map<std::string, size_t, std::less<>> counts;  // by the server
    Reader from(content);
    bool good = true;
    for (uint64_t left = from.number(4); left > 0 && from.good() && good; --left) {
        One& one = all.emplace_back();
        one.key = from.text();
        one.data = from.text();
        good = from.good() && take_one(one.key, one.data) && one.data.size() <= longest &&
               ++counts[std::string(server_of(one.key))] <= mostInFile && (bytes += bytes_of(one)) <= mostBytesInFile;
    }
    // Each once, so that has and remove mean all of a game.
    const bool sorted = std::ranges::adjacent_find(all, std::greater_equal(), &One::key) == all.end();
    if (!content.empty() && (!from.done() || !good || !sorted)) {
        all.clear();
        bytes = 0;
    }
    games_ = std::move(all);
    bytes_ = bytes;
    known_ = true;
    unsaved_ = {};
}
std::optional<std::string> Favourites::to_write() const {
    if (!known_ || !changed()) return {};
    Writer to;
    to.data.reserve(bytes_ + 16);
    to.number(games_.size(), 4);
    for (const One& one : games_) {
        to.text(one.key);
        to.text(one.data);
    }
    return std::move(to.data);
}

std::string cover_without_server(const std::string& origin, const std::string& cover) {
    if (!names_a_server(cover)) return cover;
    const std::string whole = address_on(origin, cover);
    return whole.size() <= origin.size() || names_a_server(whole.substr(origin.size())) ? "" : whole.substr(origin.size());
}

std::optional<std::string> read_favourites(Files& files) {
    KeptFile file = read_kept(files, path_of_favourites(), kind, Favourites::mostBytesInFile);
    if (!file.known) return {};
    return std::move(file.content);
}
bool write_favourites(Files& files, std::string content) { return write_kept(files, path_of_favourites(), kind, std::move(content)); }

}  // namespace rb
#endif
