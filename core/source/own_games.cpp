#include "own_games.hpp"

#ifdef RB_PSP
#include "kept_file.hpp"
#include "packing.hpp"
#include "place_names.hpp"
#include "rb/console.hpp"
#include "rb/identity.hpp"
#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr std::string_view kind = "RBOG1";
constexpr size_t largest = 2 << 20;
constexpr uint8_t isProgram = 1, isOther = 2, isUnread = 4;  // One::flags
std::string path_of_own() { return data_folder() + "/own-games.dat"; }

constexpr std::string_view coverStart = "own:/roms/own/", coverBytes = "?ts=";

std::string_view name_of(std::string_view path) { return path.substr(path.rfind('/') + 1); }
std::string_view folder_of(std::string_view path) { return path.substr(0, path.rfind('/')); }

// What an entry is found by. The first letter says which kind of thing it is.
uint64_t sum(char what, std::string_view text, std::string_view more = {}) {
    uint64_t value = 0xcbf29ce484222325;
    const auto add = [&](char c) { value = (value ^ static_cast<uint8_t>(c)) * 0x100000001b3; };
    add(what);
    for (const std::string_view part : {text, more}) {
        for (const char c : part) add(lower(c));
        add('/');
    }
    return value;
}

}  // namespace

std::string own_key(const std::string& path) { return "own:" + name_key(path); }

std::string file_of(OwnGame::Kind kind, const std::string& path) { return kind == OwnGame::Eboot ? path + "/EBOOT.PBP" : path; }

std::string own_cover(const OwnGame& game) {
    if (game.kind == OwnGame::Rom) return {};
    return std::string(coverStart) + file_of(game.kind, game.path) + std::string(coverBytes) + std::to_string(game.bytes);
}
bool is_own_cover(std::string_view cover) { return cover.starts_with(coverStart); }
std::string file_of_cover(std::string_view cover) {
    cover.remove_prefix(std::min(cover.size(), coverStart.size()));
    return std::string(cover.substr(0, cover.rfind(coverBytes)));
}

std::string bare_name(std::string_view stem) {
    std::string_view name = stem;
    const auto trim = [&] {
        while (name.ends_with(' ') || name.ends_with('_')) name.remove_suffix(1);
    };
    for (trim(); name.ends_with(')') || name.ends_with(']'); trim()) {
        const size_t start = name.rfind(name.back() == ')' ? '(' : '[');
        if (start == name.npos) break;
        name = name.substr(0, start);
    }
    return clean(name.empty() ? stem : name);
}

std::string_view OwnGames::One::part(size_t number) const {
    std::string_view rest = data;
    for (; number > 0; --number) rest = split(rest, '\0').second.value_or("");
    return rest.substr(0, rest.find('\0'));
}

void OwnGames::begin(std::string server) {
    const int next = nextId_;
    *this = OwnGames();
    nextId_ = next;
    server_ = std::move(server);
}

const OwnGames::One* OwnGames::find(int id) const {
    const auto found = std::ranges::lower_bound(games_, id, std::greater(), &One::id);
    return found == games_.end() || found->id != id ? nullptr : &*found;
}
std::optional<OwnGame> OwnGames::entry(size_t place) const {
    if (place >= games_.size()) return {};
    const One& one = games_[place];
    return OwnGame{.kind = static_cast<OwnGame::Kind>(one.kind), .path = std::string(one.part(0)), .bytes = one.bytes, .slug = consoles_[one.console].slug,
                   .title = std::string(one.part(1)), .id = std::string(one.part(2)), .program = (one.flags & isProgram) != 0,
                   .other = (one.flags & isOther) != 0, .unread = (one.flags & isUnread) != 0};
}
std::optional<Game> OwnGames::game(int id) const {
    const One* const one = find(id);
    const std::optional<OwnGame> own = one ? entry(static_cast<size_t>(one - games_.data())) : std::nullopt;
    if (!own || own->other) return {};
    Game game{.rom = {.id = id, .name = own->title, .platformSlug = own->slug, .cover = own_cover(*own), .files = {}}};
    game.rom.console = own->program ? programsText : consoles_[one->console].name;
    game.onThisPs3 = true;
    game.herePath = own->path;
    game.hereBytes = own->bytes;
    game.ownFile = file_of(own->kind, own->path);
    game.notInRomm = one->rom == 0 && listed(own->slug).value_or(false);
    return game;
}
std::string OwnGames::file(int id) const {
    const One* const one = find(id);
    return one ? file_of(static_cast<OwnGame::Kind>(one->kind), std::string(one->part(0))) : "";
}
std::string OwnGames::key(int id) const {
    const One* const one = find(id);
    return one ? own_key(std::string(one->part(0))) : "";
}
bool OwnGames::is_shown(int id) const {
    const One* const one = find(id);
    return one && one->shown;
}
void OwnGames::each_of_romm(const std::function<void(std::string_view, int)>& use) const {
    for (const One& one : games_)
        if (one.rom != 0) use(one.part(0), one.rom);
}

uint16_t OwnGames::console_of(const std::string& slug) {
    const auto found = std::ranges::find(consoles_, slug, &Console::slug);
    const auto place = static_cast<uint16_t>(found - consoles_.begin());
    if (found == consoles_.end()) consoles_.push_back({slug, slug, ""});
    return place;
}
void OwnGames::set_console(const Console& console) {
    Console& known = consoles_[console_of(console.slug)];
    if (known == console) return;
    known = console;
    changed_ = true;
}
void OwnGames::set_listed(const std::string& slug, bool all) {
    if (listed(slug) == all) return;
    listed_[slug] = all;
    changed_ = true;
}
std::optional<bool> OwnGames::listed(std::string_view slug) const {
    const auto found = listed_.find(slug);
    return found == listed_.end() ? std::nullopt : std::optional(found->second);
}

bool OwnGames::has_room_for(const OwnGame& game) const {
    return games_.size() < most && inFile_ + game.path.size() + game.title.size() + game.id.size() + 2 + bytesBeside <= mostBytes;
}
void OwnGames::put(const OwnGame& game, int rom) {
    if (!has_room_for(game)) return;
    One one{.id = nextId_, .rom = rom, .bytes = game.bytes, .console = console_of(game.slug), .kind = static_cast<uint8_t>(game.kind),
            .flags = static_cast<uint8_t>((game.program ? isProgram : 0) | (game.other ? isOther : 0) | (game.unread ? isUnread : 0))};
    one.data.reserve(game.path.size() + game.title.size() + game.id.size() + 2);
    one.data.append(game.path).append(1, '\0').append(game.title).append(1, '\0').append(game.id);
    const size_t bytes = inFile_ + bytes_in_file(one);
    games_.push_back(std::move(one));
    inFile_ = bytes;
    --nextId_;
    changed_ = true;
}
void OwnGames::drop(const std::vector<std::string>& paths) {
    // First what can throw.
    std::vector<int> ids;
    for (const One& one : games_)
        if (std::ranges::binary_search(paths, name_key(std::string(one.part(0))))) ids.push_back(one.id);
    std::erase_if(games_, [&](const One& one) {
        if (!std::ranges::binary_search(ids, one.id, std::greater())) return false;
        inFile_ -= bytes_in_file(one);
        return true;
    });
    changed_ = changed_ || !ids.empty();
}
std::vector<std::pair<int, int>> OwnGames::files_of(RommFiles& romms) const {
    std::vector<std::pair<int, int>> found;
    for (size_t place = 0; place < games_.size(); ++place)
        if (const int rom = romms.find(*entry(place)); rom != 0 && games_[place].rom != rom) found.emplace_back(games_[place].id, rom);
    return found;
}
void OwnGames::claim(const std::vector<std::pair<int, int>>& ownAndRom) {
    for (const auto& [id, rom] : ownAndRom) {
        const auto one = std::ranges::lower_bound(games_, id, std::greater(), &One::id);
        if (one == games_.end() || one->id != id) continue;
        one->rom = rom;
        changed_ = true;
    }
}
int OwnGames::rom_of(int id) const {
    const auto found = std::ranges::find(games_, id, &One::id);
    return found == games_.end() ? 0 : found->rom;
}
bool OwnGames::drop_rom(int rom) {
    const size_t gone = std::erase_if(games_, [&](const One& one) {
        if (one.rom != rom) return false;
        inFile_ -= bytes_in_file(one);
        return true;
    });
    changed_ = changed_ || gone > 0;
    return gone > 0;
}
void OwnGames::settle(const MyGames& romms) {
    shown_ = 0;
    for (One& one : games_) {
        one.shown = !(one.flags & isOther) && (one.rom == 0 || !romms.has(one.rom));
        shown_ += one.shown;
    }
}

void OwnGames::each_shown(const std::function<void(const More&)>& use) const {
    for (const One& one : games_) {
        if (!one.shown) continue;
        const Console& console = consoles_[one.console];
        const bool program = one.flags & isProgram;
        use({one.id, program ? std::string_view(programsText) : std::string_view(console.name), one.part(1), program,
             one.rom == 0 && listed(console.slug).value_or(false)});
    }
}

size_t OwnGames::bytes() const {
    size_t all = games_.capacity() * sizeof(One);
    for (const One& one : games_) all += one.data.capacity();
    return all;
}

// ---- Which entries are a game of the server

void RommFiles::add(const Game& game, const Folders& folders) {
    const Rom& rom = game.rom;
    const auto known_by = [&](uint64_t value) {
        places_.emplace_back(value, rom.id);
        sorted_ = false;
    };
    if (!game.herePath.empty()) known_by(sum('p', game.herePath));
    const bool retro = !zip_endings(rom.platformSlug).empty();
    for (const auto& [file, to] : place(rom, folders).files) {
        const std::string& folder = is_unpacked(to) ? to.gameFolder : to.folder;
        if (retro) known_by(sum('r', folder, key_of_name(to.name).stem));
        else known_by(sum('p', same_text(to.name, "EBOOT.PBP") ? folder : folder + "/" + to.name));
    }
    if (retro) return;
    // The ids in its files say more than its name.
    const GameKey key = key_of(rom);
    bool inFiles = false;
    for (const RomFile& file : rom.files) {
        if (!is_disc_id(file.discId)) continue;
        inFiles = true;
        known_by(sum('i', file.discId));
    }
    if (!inFiles && !key.id.empty()) known_by(sum('i', key.id));
    if (key.stem.empty()) return;
    known_by(sum('s', key.stem));
    if (!inFiles && key.id.empty()) known_by(sum('S', key.stem));  // also of a file that has an id
}
int RommFiles::find(const OwnGame& game) {
    if (places_.empty() || game.other) return 0;
    if (!std::exchange(sorted_, true)) std::ranges::sort(places_);
    const auto look = [&](uint64_t value) {
        const auto at = std::ranges::lower_bound(places_, value, {}, &std::pair<uint64_t, int>::first);
        return at != places_.end() && at->first == value ? at->second : 0;
    };
    if (const int rom = look(sum('p', game.path))) return rom;
    const std::string stem = key_of_name(name_of(game.path)).stem;
    if (game.kind == OwnGame::Rom) return look(sum('r', folder_of(game.path), stem));
    if (!game.id.empty())
        if (const int rom = look(sum('i', game.id))) return rom;
    return stem.empty() ? 0 : look(sum(game.id.empty() ? 's' : 'S', stem));
}

// ---- The file: whose games the entries were compared with, the consoles, and the entries.

std::string OwnGames::to_write() const {
    Writer to;
    to.data.reserve(inFile_ + 2048);
    to.text(server_);
    to.number(listed_.size(), 2);
    for (const auto& [slug, all] : listed_) {
        to.text(slug);
        to.number(all, 1);
    }
    to.number(consoles_.size(), 2);
    for (const Console& console : consoles_)
        for (const std::string* text : {&console.slug, &console.name, &console.folder}) to.text(*text);
    to.number(games_.size(), 4);
    for (const One& one : games_) {
        to.number(static_cast<uint32_t>(one.rom), 4);
        to.number(one.bytes, 8);
        to.number(one.console, 2);
        to.number(one.kind, 1);
        to.number(one.flags, 1);
        to.text(one.data);
    }
    return std::move(to.data);
}
void OwnGames::take(std::string_view content) {
    begin(std::move(server_));
    known_ = true;
    Reader from(content);
    const bool same = from.view() == server_;
    for (uint64_t left = from.number(2); left > 0 && from.good(); --left) {
        std::string slug = from.text();
        const bool all = from.number(1) != 0;
        if (same) listed_[std::move(slug)] = all;
    }
    for (uint64_t left = from.number(2); left > 0 && from.good(); --left) {
        Console& console = consoles_.emplace_back();
        for (std::string* text : {&console.slug, &console.name, &console.folder}) *text = from.text();
    }
    const uint64_t count = from.number(4);
    bool good = count <= most;
    if (good) games_.reserve(static_cast<size_t>(count));
    for (uint64_t left = count; left > 0 && good && from.good(); --left) {
        One& one = games_.emplace_back();
        one.id = nextId_--;
        one.rom = from.whole();
        if (!same) one.rom = 0;
        one.bytes = from.number(8);
        one.console = static_cast<uint16_t>(from.number(2));
        one.kind = static_cast<uint8_t>(from.number(1));
        one.flags = static_cast<uint8_t>(from.number(1));
        one.data = from.view();
        inFile_ += bytes_in_file(one);
        good = one.console < consoles_.size() && one.kind <= OwnGame::Rom && std::ranges::count(one.data, '\0') == 2;
    }
    if (good && from.done()) return;
    begin(std::move(server_));
    known_ = true;
}

std::optional<std::string> read_own_games(Files& files) {
    KeptFile file = read_kept(files, path_of_own(), kind, largest);
    if (!file.known) return {};
    return std::move(file.content);
}
bool write_own_games(Files& files, std::string content) {
    return content.size() <= largest && write_kept(files, path_of_own(), kind, std::move(content));
}

}  // namespace rb
#endif
