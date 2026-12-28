#include "my_games.hpp"

#ifdef RB_PSP
#include "kept_file.hpp"
#include "packing.hpp"
#include "rb/app.hpp"
#include "rb/console.hpp"
#include "rb/url.hpp"
#include "text.hpp"

#include <algorithm>
#include <set>
#include <tuple>
#include <utility>

namespace rb {
namespace {

constexpr std::string_view kind = "RBMG2";
constexpr size_t largest = 4 << 20;
constexpr uint8_t whole = 1, asZip = 2, elsewhere = 4, zipDiffers = 8;  // One::flags
std::string path_of(const std::string& server) { return data_folder() + "/my-games-" + server + ".dat"; }

std::string_view name_in(std::string_view data) { return Reader(data).view(); }

bool holds_words(const std::string& name, std::string_view words) {
    for (std::optional<std::string_view> rest = words; rest;) {
        const auto [word, others] = split(*rest, ' ');
        if (!name.contains(word)) return false;
        rest = others;
    }
    return true;
}
char letter_of(std::string_view name) {
    const char first = name.empty() ? '#' : lower(name[0]);
    return first >= 'a' && first <= 'z' ? static_cast<char>(first - 'a' + 'A') : '#';
}

bool names_a_server(std::string_view text) {
    std::string plain = lower(text);
    for (const auto& [code, letter] : {std::pair{"%3a", ':'}, {"%2f", '/'}})
        for (size_t at = 0; (at = plain.find(code, at)) != plain.npos;) plain.replace(at, 3, 1, letter);
    return plain.starts_with("//") || plain.contains("://");
}

}  // namespace

bool is_kept_cover(std::string_view cover) {
    const auto [path, query] = split(cover, '?');
    return !path.starts_with("//") && path.find_first_of(":%#\\") == path.npos &&
           (!query || (query->starts_with("ts=") && query->find_first_of("&#/%") == query->npos));
}
std::string cover_without_server(const std::string& origin, const std::string& cover) {
    if (is_kept_cover(cover)) return cover;
    std::string whole = cover.substr(0, cover.find('#'));
    if (names_a_server(split(whole, '?').first)) {
        whole = address_on(origin, whole);
        if (whole.size() <= origin.size()) return "";
        whole.erase(0, origin.size());
    }
    const auto [path, query] = split(whole, '?');
    if (path.empty() || names_a_server(path)) return "";
    std::string kept(path);
    for (std::optional<std::string_view> rest = query; rest;) {
        const auto [one, others] = split(*rest, '&');
        if (one.starts_with("ts=") && !names_a_server(one)) return kept.append("?").append(one);
        rest = others;
    }
    return kept;
}

std::string my_sort_text(MySort sort) {
    switch (sort) {
        case MySort::Played: return "Last played";
        case MySort::Name: return "Name A-Z";
        case MySort::Console: return "Console";
    }
    return "";
}

std::string filter_text(const MyFilter& filter, const std::string& console) {
    std::string text = console;
    if (filter.favourites) text += text.empty() ? "Favourites" : ", favourites";
    if (filter.notInRomm) text += text.empty() ? notInRommText : ", not in RomM";
    return text;
}

void MyGames::begin(std::string server) {
    *this = MyGames();
    server_ = std::move(server);
}

// ---- One game: its name, the bytes and the path that it has here, its cover, its name on the server, and its files.

void pack_files(Writer& to, const Rom& rom) {
    to.number(rom.files.size(), 2);
    for (const RomFile& file : rom.files) {
        const bool same = file.name == rom.fsName;  // most games are one file
        to.number(static_cast<uint32_t>(file.id), 4);
        to.number(file.size, 8);
        to.number((file.missing ? 1u : 0u) | (same ? 2u : 0u), 1);
        if (!same) to.text(file.name);
        for (const std::string* text : {&file.folder, &file.category, &file.discId}) to.text(*text);
    }
}
void unpack_files(Reader& from, Rom& rom) {
    const uint64_t files = from.number(2);
    for (uint64_t i = 0; i < files && from.good(); ++i) {
        RomFile& file = rom.files.emplace_back();
        file.id = from.whole();
        file.size = from.number(8);
        const uint64_t flags = from.number(1);
        file.missing = flags & 1;
        file.name = flags & 2 ? rom.fsName : from.text();
        for (std::string* text : {&file.folder, &file.category, &file.discId}) *text = from.text();
    }
}

std::string MyGames::pack(const Game& game) const {
    const Rom& rom = game.rom;
    Writer to;
    to.text(rom.name);
    to.number(game.hereBytes, 8);
    const std::string cover = cover_without_server("", rom.cover);
    for (const std::string* text : {&game.herePath, &cover, &rom.fsName}) to.text(*text);
    pack_files(to, rom);
    return std::move(to.data);
}
std::optional<Game> MyGames::unpack(const One& one) const {
    const Console& console = consoles_[one.console];
    Game game;
    Rom& rom = game.rom;
    Reader from(one.data);
    rom.id = one.id;
    rom.platformSlug = console.slug;
    rom.console = console.name;
    rom.consoleFolder = console.folder;
    rom.name = from.text();
    game.hereBytes = from.number(8);
    for (std::string* text : {&game.herePath, &rom.cover, &rom.fsName}) *text = from.text();
    unpack_files(from, rom);
    if (!from.done()) return {};
    game.onThisPs3 = one.flags & whole;
    game.hereAsZip = one.flags & asZip;
    game.hereElsewhere = one.flags & elsewhere;
    game.zipDiffers = one.flags & zipDiffers;
    return game;
}

const MyGames::One* MyGames::find(int id) const {
    const auto found = std::ranges::lower_bound(games_, id, {}, &One::id);
    return found == games_.end() || found->id != id ? nullptr : &*found;
}
std::string_view MyGames::slug_of(int id) const {
    const One* const found = find(id);
    return found ? std::string_view(consoles_[found->console].slug) : std::string_view();
}
std::optional<Game> MyGames::game(int id) const {
    const One* const found = find(id);
    return found ? unpack(*found) : std::nullopt;
}

bool MyGames::put(const Game& found, const std::string& name) {
    Game game = found;
    const std::optional<Game> before = this->game(found.rom.id);
    Rom& rom = game.rom;
    // After a restart the queue knows less of a game than the server's lists do.
    if (before && before->rom.platformSlug == rom.platformSlug)
        for (std::string Rom::*text : {&Rom::cover, &Rom::fsName, &Rom::consoleFolder})
            if ((rom.*text).empty()) rom.*text = before->rom.*text;
    Console console{name, rom.platformSlug, rom.consoleFolder};
    std::string data = pack(game);
    if (data.size() > longest || rom.files.size() > 0xFFFF) return drop(rom.id);
    data.shrink_to_fit();
    const auto flags = static_cast<uint8_t>((game.onThisPs3 ? whole : 0) | (game.hereAsZip ? asZip : 0) | (game.hereElsewhere ? elsewhere : 0) |
                                            (game.zipDiffers ? zipDiffers : 0));
    const auto place = static_cast<uint16_t>(std::ranges::find(consoles_, console) - consoles_.begin());
    const auto at = std::ranges::lower_bound(games_, rom.id, {}, &One::id);
    const bool here = at != games_.end() && at->id == rom.id;
    if (here && at->console == place && at->flags == flags && at->data == data) return false;
    if (!here && (games_.size() >= most || consoles_.size() >= 0xFFFF)) return false;
    const size_t bytes = inFile_ - (here ? bytes_in_file(at->data.size()) : 0) + bytes_in_file(data.size());
    if (bytes > mostBytes) return drop(rom.id);
    inFile_ = bytes;
    if (place == consoles_.size()) consoles_.push_back(std::move(console));
    One one{rom.id, place, flags, here && at->looked, std::move(data)};
    if (here) *at = std::move(one);
    else games_.insert(at, std::move(one));
    return changed_ = true;
}
int MyGames::id_after(int id) const {
    const auto next = std::ranges::upper_bound(games_, id, {}, &One::id);
    return next == games_.end() ? 0 : next->id;
}
bool MyGames::drop(int id) {
    const One* const found = find(id);
    if (!found) return false;
    std::erase_if(marks_, [&](const auto& mark) { return mark.second.slug == consoles_[found->console].slug; });
    inFile_ -= bytes_in_file(found->data.size());
    games_.erase(games_.begin() + (found - games_.data()));
    return changed_ = true;
}

std::vector<std::string> MyGames::consoles(const MoreGames* more, const std::function<bool(int)>& wanted) const {
    std::set<uint16_t> used;
    for (const One& one : games_)
        if (!wanted || wanted(one.id)) used.insert(one.console);
    std::vector<std::string> names, last;
    for (const uint16_t place : used) names.push_back(consoles_[place].name);
    if (more)
        more->each_shown([&](const MoreGames::More& one) {
            if (wanted && !wanted(one.id)) return;
            std::vector<std::string>& to = one.last ? last : names;
            if (!std::ranges::contains(to, one.console)) to.emplace_back(one.console);
        });
    std::ranges::sort(names, {}, [](const std::string& name) { return lower(name); });
    names.erase(std::unique(names.begin(), names.end()), names.end());
    names.insert(names.end(), last.begin(), last.end());
    return names;
}

RomOrder MyGames::order(MySort sort, const MyFilter& filter, std::string_view search, const std::function<uint32_t(int)>& turn_of,
                        const MoreGames* more, const std::function<bool(int)>& wanted) const {
    struct Key {
        uint32_t turn;        // largest first
        std::string console;
        std::string name;
        int id;
    };
    const std::string words = lower(search);
    std::vector<Key> keys;
    const auto add = [&](int id, std::string_view console, std::string_view shown, bool last) {
        if (wanted && !wanted(id)) return;
        if (!filter.console.empty() && console != filter.console) return;
        std::string name = lower(shown);
        if (!holds_words(name, words)) return;
        std::string group = sort == MySort::Console ? (last ? "\xff" : "") + lower(console) : "";
        keys.push_back({sort == MySort::Played ? turn_of(id) : 0, std::move(group), std::move(name), id});
    };
    if (!filter.notInRomm)
        for (const One& one : games_) add(one.id, consoles_[one.console].name, name_in(one.data), false);
    if (more)
        more->each_shown([&](const MoreGames::More& one) {
            if (one.notInRomm || !filter.notInRomm) add(one.id, one.console, one.name, one.last);
        });
    std::vector<const Key*> sorted;
    sorted.reserve(keys.size());
    for (const Key& key : keys) sorted.push_back(&key);
    std::ranges::sort(sorted, [](const Key* a, const Key* b) { return std::tie(b->turn, a->console, a->name, a->id) < std::tie(a->turn, b->console, b->name, b->id); });
    RomOrder result;
    for (const Key* const place : sorted) {
        const Key& key = *place;
        if (sort == MySort::Name) {
            const char letter = letter_of(key.name);
            // A name such as "É..." stands behind Z.
            if (result.letters.empty() || (letter != '#' && letter > result.letters.back().name))
                result.letters.push_back({letter, static_cast<int>(result.ids.size())});
        }
        result.ids.push_back(key.id);
    }
    return result;
}

void MyGames::look_again() {
    for (One& one : games_) one.looked = false;
}
std::vector<int> MyGames::to_look_at(size_t count) const {
    std::vector<int> ids;
    const auto first = std::ranges::find(games_, false, &One::looked);
    for (auto one = first; one != games_.end() && ids.size() < count; ++one)
        if (!one->looked && one->console == first->console) ids.push_back(one->id);
    return ids;
}
void MyGames::looked_at(const std::vector<int>& ids) {
    for (const int id : ids)
        if (const auto at = std::ranges::lower_bound(games_, id, {}, &One::id); at != games_.end() && at->id == id) at->looked = true;
}

void MyGames::forget_marks() {
    if (marks_.empty()) return;
    marks_.clear();
    changed_ = true;
}
void MyGames::forget_mark(const std::string& slug) {
    if (std::erase_if(marks_, [&](const auto& mark) { return mark.second.slug == slug; }) > 0) changed_ = true;
}
uint32_t MyGames::mark_of(int console) const {
    const auto found = marks_.find(console);
    return found == marks_.end() ? 0 : found->second.mark;
}
void MyGames::set_mark(int console, const std::string& slug, uint32_t mark) {
    if (mark_of(console) == mark) return;
    marks_[console] = {slug, mark};
    changed_ = true;
}

size_t MyGames::bytes() const {
    size_t all = games_.capacity() * sizeof(One);
    for (const One& one : games_) all += one.data.capacity();
    return all;
}

// ---- The file: the consoles, the marks and the games.

std::string MyGames::to_write() const {
    Writer to;
    size_t bytes = 1024;
    for (const One& one : games_) bytes += one.data.size() + 16;
    to.data.reserve(bytes);
    to.number(consoles_.size(), 2);
    for (const Console& console : consoles_)
        for (const std::string* text : {&console.name, &console.slug, &console.folder}) to.text(*text);
    to.number(marks_.size(), 2);
    for (const auto& [console, mark] : marks_) {
        to.number(static_cast<uint32_t>(console), 4);
        to.text(mark.slug);
        to.number(mark.mark, 4);
    }
    to.number(games_.size(), 4);
    for (const One& one : games_) {
        to.number(static_cast<uint32_t>(one.id), 4);
        to.number(one.console, 2);
        to.number(one.flags, 1);
        to.text(one.data);
    }
    return std::move(to.data);
}
void MyGames::take(std::string_view content) {
    MyGames read;
    read.server_ = server_;
    read.known_ = true;
    Reader from(content);
    for (uint64_t left = from.number(2); left > 0 && from.good(); --left) {
        Console& console = read.consoles_.emplace_back();
        for (std::string* text : {&console.name, &console.slug, &console.folder}) *text = from.text();
    }
    for (uint64_t left = from.number(2); left > 0 && from.good(); --left) {
        const int console = from.whole();
        std::string slug = from.text();
        read.marks_[console] = {std::move(slug), static_cast<uint32_t>(from.number(4))};
    }
    const uint64_t count = from.number(4);
    bool good = count <= most;
    if (good) read.games_.reserve(static_cast<size_t>(count));
    for (uint64_t left = count; left > 0 && good && from.good(); --left) {
        One one{from.whole(), static_cast<uint16_t>(from.number(2)), static_cast<uint8_t>(from.number(1)), false, {}};
        one.data = from.view();
        read.inFile_ += bytes_in_file(one.data.size());
        good = one.console < read.consoles_.size() && (read.games_.empty() || read.games_.back().id < one.id);
        read.games_.push_back(std::move(one));
    }
    // From a version that kept them as the server gave them.
    const bool taken = good && from.done();
    for (One& one : read.games_) {
        if (!taken) break;
        Reader game(one.data);
        game.view();
        game.number(8);
        game.view();
        if (is_kept_cover(game.view())) continue;
        const std::optional<Game> known = read.unpack(one);
        if (!known) continue;
        std::string data = read.pack(*known);
        if (data == one.data) continue;
        read.inFile_ = read.inFile_ - bytes_in_file(one.data.size()) + bytes_in_file(data.size());
        one.data = std::move(data);
        read.changed_ = true;
    }
    if (!taken) {
        read.consoles_.clear();
        read.marks_.clear();
        read.inFile_ = 0;
        read.games_.clear();
    }
    *this = std::move(read);
}

std::optional<std::string> read_my_games(Files& files, const std::string& server) {
    KeptFile file = read_kept(files, path_of(server), kind, largest);
    if (!file.known) return {};
    return std::move(file.content);
}
bool write_my_games(Files& files, const std::string& server, std::string content) {
    return content.size() <= largest && write_kept(files, path_of(server), kind, std::move(content));
}

}  // namespace rb
#endif
